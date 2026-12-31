#include "movie_file.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>

#include <lz4.h>
#include <fmt/format.h>
#include <rex/filesystem/lz4_blocks.h>
#include <rex/string.h>

namespace media
{
    std::atomic<bool> g_anyMovie{ false };
    bool (*g_wakeReader)() = nullptr;
    UnpackCost g_unpackCost;
    const char* (*g_noOpusInMovies)() = nullptr;

    namespace
    {
        using rex::filesystem::FileAccess;
        using rex::filesystem::FileHandle;

        constexpr char kMagic[8] = { 'U', 'R', 'S', 'F', 'D', 'H', '0', '2' };
        constexpr size_t kHeaderBytes = 128;
        constexpr uint8_t kTagMagic[3] = { 0xA5, 0x5A, 0xC3 };
        constexpr int64_t kKeepNs = 20'000'000'000; // a movie nobody holds is let go this long after its last open
        constexpr uint32_t kSector = 2048;          // Sofdec's: a pack each
        constexpr size_t kSoundBytes = 64, kSoundRunBytes = 16; // of the tables

        struct Registry
        {
            std::mutex mutex;
            // A file keeps the number of its first open: any copy of its bytes that is still around stays right.
            std::map<std::string, uint32_t> ids;
            std::map<uint32_t, std::shared_ptr<Movie>> movies;
        };
        Registry& GetRegistry()
        {
            static Registry registry;
            return registry;
        }

        bool ReadExactly(FileHandle& file, uint64_t offset, void* to, size_t length)
        {
            size_t got = 0;
            return file.Read(size_t(offset), to, length, &got) && got == length;
        }

        // ---- NAME.hevc.lz4b, as the game's threads read it: pieces that the reader's thread unpacks ----

        constexpr size_t kPieceBytes = 256 * 1024; // the converter's block
        constexpr int64_t kPieceWaitNs = 1'000'000'000;

        struct Packed
        {
            struct Piece
            {
                enum State
                {
                    Empty,
                    Asked,
                    Working,
                    Ready,
                    Bad
                } state = Empty;
                uint64_t index = 0, used = 0;
                Buffer bytes;
            };
            std::unique_ptr<FileHandle> file;
            Piece pieces[3]; // the one read last, the next, and one more
            uint64_t uses = 0;
        };
        Mutex g_packedMutex; // of all of them
        Signal g_unpacked;
        std::deque<std::pair<std::shared_ptr<Packed>, Packed::Piece*>> g_asked;

        void AddMost(std::atomic<uint64_t>& most, uint64_t value)
        {
            uint64_t before = most.load(std::memory_order_relaxed);
            while (before < value && !most.compare_exchange_weak(before, value, std::memory_order_relaxed)) {}
        }

        class PackedMovie final : public FileHandle
        {
        public:
            explicit PackedMovie(std::unique_ptr<FileHandle> file) : FileHandle(file->path()), size_(file->Size()), packed_(std::make_shared<Packed>())
            {
                packed_->file = std::move(file);
            }

            // One read at a time (MovieView's lock).
            bool Read(size_t offset, void* buffer, size_t length, size_t* outRead) override
            {
                *outRead = 0;
                if (offset >= size_)
                    return true;
                const size_t want = size_t(std::min<uint64_t>(length, size_ - offset));
                for (size_t done = 0; done < want;)
                {
                    const uint64_t at = offset + done, index = at / kPieceBytes;
                    const size_t inside = size_t(at % kPieceBytes), take = std::min(want - done, kPieceBytes - inside);
                    auto* const to = static_cast<uint8_t*>(buffer) + done;
                    if (const uint8_t* const bytes = Get(index))
                        memcpy(to, bytes + inside, take);
                    else if (failed_)
                        return false;
                    else if (!ReadExactly(*packed_->file, at, to, take))
                        return false;
                    done += take;
                }
                *outRead = want;
                return true;
            }
            bool Write(size_t, const void*, size_t, size_t* outWritten) override
            {
                *outWritten = 0;
                return false;
            }
            bool SetLength(size_t) override { return false; }
            void Flush() override {}
            uint64_t Size() override { return size_; }

        private:
            // Under the lock. A piece is only given up here, by the thread that reads.
            Packed::Piece* Ask(uint64_t index, const Packed::Piece* keep, bool& asked)
            {
                Packed::Piece* least = nullptr;
                for (Packed::Piece& piece : packed_->pieces)
                {
                    if (piece.state != Packed::Piece::Empty && piece.index == index)
                        return &piece;
                    if (piece.state != Packed::Piece::Working && piece.state != Packed::Piece::Asked && &piece != keep && (!least || piece.used < least->used))
                        least = &piece;
                }
                if (!least)
                    return nullptr;
                least->state = Packed::Piece::Asked;
                least->index = index;
                g_asked.emplace_back(packed_, least);
                asked = true;
                return least;
            }

            // The piece's bytes; nullptr: it is damaged (failed_), or this thread has to read them itself.
            const uint8_t* Get(uint64_t index)
            {
                failed_ = false;
                if (!g_wakeReader)
                    return nullptr;
                Lock lock(g_packedMutex);
                bool asked = false;
                Packed::Piece* const piece = Ask(index, nullptr, asked);
                if (piece)
                {
                    piece->used = ++packed_->uses;
                    if ((index + 1) * kPieceBytes < size_)
                        Ask(index + 1, piece, asked);
                }
                if (asked)
                {
                    lock.unlock();
                    const bool reads = g_wakeReader();
                    lock.lock();
                    if (!reads)
                    {
                        std::erase_if(g_asked, [&](const auto& a) { return a.first == packed_; });
                        for (Packed::Piece& p : packed_->pieces)
                            p.state = p.state == Packed::Piece::Asked ? Packed::Piece::Empty : p.state;
                        return nullptr;
                    }
                }
                if (!piece)
                    return nullptr;
                if (piece->state == Packed::Piece::Asked || piece->state == Packed::Piece::Working)
                {
                    const int64_t start = NowNs();
                    for (int64_t left; (piece->state == Packed::Piece::Asked || piece->state == Packed::Piece::Working) && (left = start + kPieceWaitNs - NowNs()) > 0;)
                        g_unpacked.WaitFor(lock, left);
                    const uint64_t ns = uint64_t(NowNs() - start);
                    g_unpackCost.gameWaits.fetch_add(1, std::memory_order_relaxed);
                    g_unpackCost.gameWaitNs.fetch_add(ns, std::memory_order_relaxed);
                    AddMost(g_unpackCost.gameWaitMost, ns);
                }
                if (piece->state == Packed::Piece::Ready)
                    return piece->bytes.data();
                if (piece->state == Packed::Piece::Bad)
                {
                    piece->state = Packed::Piece::Empty;
                    failed_ = true;
                    return nullptr;
                }
                if (g_unpackCost.inGame.fetch_add(1, std::memory_order_relaxed) == 0)
                    LogLine(fmt::format("[movie] {}: the reader's thread took more than a second; the game's thread reads itself", rex::path_to_utf8(path_.filename())));
                return nullptr;
            }

            const uint64_t size_;
            const std::shared_ptr<Packed> packed_; // (the reader's thread may still be at it when this is closed)
            bool failed_ = false;
        };

        std::unique_ptr<FileHandle> OpenFile(const std::filesystem::path& path, bool forGame)
        {
            auto file = FileHandle::OpenExisting(path, FileAccess::kFileReadData);
            if (!file || !rex::filesystem::HasLz4BlocksSuffix(rex::path_to_utf8(path)))
                return file;
            file = rex::filesystem::OpenLz4Blocks(std::move(file));
            if (!file || !forGame)
                return file;
            return std::make_unique<PackedMovie>(std::move(file));
        }
    }

    bool UnpackForGame()
    {
        Lock lock(g_packedMutex);
        if (g_asked.empty())
            return false;
        const auto [packed, piece] = std::move(g_asked.front());
        g_asked.pop_front();
        piece->state = Packed::Piece::Working;
        const uint64_t at = piece->index * kPieceBytes;
        lock.unlock();
        const int64_t before = ThreadCost().unpackNs;
        const uint64_t bytesBefore = ThreadCost().unpackedBytes;
        const size_t length = size_t(std::min<uint64_t>(kPieceBytes, packed->file->Size() - at));
        const bool good = ReadExactly(*packed->file, at, piece->bytes.Need(kPieceBytes), length);
        const uint64_t ns = uint64_t(ThreadCost().unpackNs - before);
        g_unpackCost.ns.fetch_add(ns, std::memory_order_relaxed);
        g_unpackCost.bytes.fetch_add(ThreadCost().unpackedBytes - bytesBefore, std::memory_order_relaxed);
        AddMost(g_unpackCost.longest, ns);
        lock.lock();
        piece->state = good ? Packed::Piece::Ready : Packed::Piece::Bad;
        g_unpacked.WakeAll();
        return true;
    }

    void MakeMovieTag(uint32_t id, uint32_t picture, uint8_t* out)
    {
        memcpy(out, kTagMagic, 3);
        uint32_t sum = 0;
        for (int i = 0; i < 6; ++i)
        {
            const uint32_t value = i < 3 ? id : picture;
            out[3 + i] = uint8_t(0x80 | ((value >> (14 - 7 * (i % 3))) & 0x7F));
            sum += out[3 + i];
        }
        out[9] = uint8_t(0x80 | (sum & 0x7F));
    }

    bool ParseMovieTag(const uint8_t* p, uint32_t* id, uint32_t* picture)
    {
        if (memcmp(p, kTagMagic, 3) != 0)
            return false;
        uint32_t sum = 0;
        for (int i = 3; i < 9; ++i)
        {
            if ((p[i] & 0x80) == 0)
                return false;
            sum += p[i];
        }
        if (p[9] != (0x80 | (sum & 0x7F)))
            return false;
        *id = (uint32_t(p[3] & 0x7F) << 14) | (uint32_t(p[4] & 0x7F) << 7) | (p[5] & 0x7F);
        *picture = (uint32_t(p[6] & 0x7F) << 14) | (uint32_t(p[7] & 0x7F) << 7) | (p[8] & 0x7F);
        return true;
    }

    bool Movie::ReadFrames(uint32_t first, uint32_t last, uint8_t* to)
    {
        if (first >= last || last > frames.size())
            return false;
        const int64_t before = ThreadCost().unpackNs;
        const uint64_t bytesBefore = ThreadCost().unpackedBytes;
        bool good = ReadExactly(*frameFile_, frames[first].offset, to, size_t(FrameBytes(first, last)));
        if (!good)
        {
            refused = true;
            if (auto plain = Plain())
            {
                LogLine(fmt::format("[movie] {}: {} is damaged at picture {} or soon after: its .hevc from here on", name, rex::path_to_utf8(path.filename()), first));
                frameFile_ = std::move(plain);
                good = ReadExactly(*frameFile_, frames[first].offset, to, size_t(FrameBytes(first, last)));
            }
        }
        if (!good)
        {
            // A damaged block costs its own pictures only, and those that build on them.
            for (uint32_t i = first; i < last; ++i)
            {
                uint8_t* const frame = to + (frames[i].offset - frames[first].offset);
                if (ReadExactly(*frameFile_, frames[i].offset, frame, frames[i].size))
                    good = true;
                else
                    memset(frame, 0, frames[i].size);
            }
        }
        if (g_countCost.load(std::memory_order_relaxed) && rex::filesystem::HasLz4BlocksSuffix(rex::path_to_utf8(path.filename())))
        {
            g_unpackCost.ns.fetch_add(uint64_t(ThreadCost().unpackNs - before), std::memory_order_relaxed);
            g_unpackCost.bytes.fetch_add(ThreadCost().unpackedBytes - bytesBefore, std::memory_order_relaxed);
        }
        return good;
    }

    std::unique_ptr<FileHandle> Movie::Plain() const
    {
        if (!rex::filesystem::HasLz4BlocksSuffix(rex::path_to_utf8(path.filename())))
            return nullptr;
        auto file = OpenFile(std::filesystem::path(path).replace_extension(), false);
        uint8_t h[kHeaderBytes];
        if (!file || file->Size() != fileSize_ || !ReadExactly(*file, 0, h, sizeof(h)) || Crc32(h, sizeof(h)) != headerCrc_)
            return nullptr;
        return file;
    }

    // The file as the game sees it.
    class MovieView final : public FileHandle
    {
    public:
        MovieView(std::unique_ptr<FileHandle> file, std::shared_ptr<Movie> movie)
            : FileHandle(file->path()), file_(std::move(file)), movie_(std::move(movie)) {}

        // The game's own sound instead of the Opus: false when NAME is not there.
        bool OwnSound()
        {
            soundFrom_ = OpenName();
            return soundFrom_ != nullptr;
        }

        bool Read(size_t fileOffset, void* buffer, size_t length, size_t* outRead) override
        {
            std::lock_guard lock(mutex_);
            *outRead = 0;
            const Movie& m = *movie_;
            if (fileOffset >= m.size_)
                return true;

            const uint64_t begin = fileOffset, end = fileOffset + std::min<uint64_t>(length, m.size_ - fileOffset);
            auto* const out = static_cast<uint8_t*>(buffer);
            if (!original_ && !told_ && m.picturesDamaged)
            {
                told_ = true;
                OpenOriginal();
                LogLine(fmt::format("[movie] {}: some of its H.265 pictures are damaged: {}", m.name,
                    original_ ? "the game's own file from here on" : "and the game's own file is not there"));
            }
            if (original_)
                return FromOriginal(begin, end, out, outRead);
            uint64_t at = begin;
            while (at < end)
            {
                const uint32_t b = uint32_t(at / m.blockSize_);
                if (b == blockHeld_)
                {
                    at += CopyHeld(b, at, end, out + (at - begin));
                    continue;
                }

                // The run of blocks still wanted, in one read (they pack to a few per cent). One by one after a damaged place that nothing else has.
                uint32_t last = zeros_ ? b + 1 : uint32_t((end - 1) / m.blockSize_) + 1;
                while (last > b + 1 && (m.blocks_[last] - m.blocks_[b] > kRunBytes || last - 1 == blockHeld_))
                    --last;
                const size_t stored = size_t(m.blocks_[last] - m.blocks_[b]);
                uint8_t* const run = packed_.Need(stored);
                if (!ReadExactly(*file_, m.blocks_[b], run, stored))
                {
                    if (auto plain = plain_ ? nullptr : m.Plain())
                    {
                        LogLine(fmt::format("[movie] {}: {} is damaged: its .hevc from here on", m.name, rex::path_to_utf8(path_.filename())));
                        movie_->refused = true;
                        file_ = std::move(plain);
                        plain_ = true;
                        continue;
                    }
                    if (Damaged(m.blocks_[b]))
                        return FromOriginal(begin, end, out, outRead);
                    if (last == b + 1)
                        at += Zeros(b, at, end, out + (at - begin));
                    continue;
                }
                for (uint32_t i = b; i < last; ++i)
                {
                    const uint64_t blockAt = uint64_t(i) * m.blockSize_;
                    const uint32_t blockLength = uint32_t(std::min<uint64_t>(m.blockSize_, m.size_ - blockAt));
                    const uint8_t* const data = run + (m.blocks_[i] - m.blocks_[b]);
                    const uint32_t dataLength = uint32_t(m.blocks_[i + 1] - m.blocks_[i]);
                    const bool whole = at == blockAt && end - at >= blockLength;
                    uint8_t* const to = whole ? out + (at - begin) : held_.Need(m.blockSize_);
                    if (!whole)
                        blockHeld_ = UINT32_MAX;
                    if (!Unpack(data, dataLength, m.blockCrcs_[i], to, blockLength))
                    {
                        if (Damaged(m.blocks_[i]))
                            return FromOriginal(begin, end, out, outRead);
                        at += Zeros(i, at, end, out + (at - begin));
                        continue;
                    }
                    if (whole)
                    {
                        at += blockLength;
                    }
                    else
                    {
                        blockHeld_ = i;
                        at += CopyHeld(i, at, end, out + (at - begin));
                    }
                }
            }

            Tags(begin, end, out);
            if (m.sounds)
            {
                if (m.sounds->damaged && !soundFrom_ && !soundTold_)
                {
                    soundTold_ = true;
                    LogLine(fmt::format("[movie] {}: some of its Opus is damaged: {}", m.name,
                        OwnSound() ? "the game's own sound from here on" : "and the game's own file is not there"));
                }
                if (!soundFrom_ || !SoundFromOriginal(begin, end, out))
                    SoundTags(begin, end, out);
            }
            *outRead = size_t(end - begin);
            return true;
        }

        bool Write(size_t, const void*, size_t, size_t* outWritten) override
        {
            *outWritten = 0;
            return false;
        }
        bool SetLength(size_t) override { return false; }
        void Flush() override {}
        uint64_t Size() override { return movie_->size_; }

    private:
        static constexpr uint64_t kRunBytes = 1u << 20;

        // A damaged block that nothing else has: zeros, which the game's player passes over to the next pack it knows (a hole of a few pictures and of
        // their sound). A read that fails would end the movie.
        size_t Zeros(uint32_t b, uint64_t at, uint64_t end, uint8_t* to)
        {
            const size_t take = size_t(std::min<uint64_t>(end, std::min<uint64_t>((uint64_t(b) + 1) * movie_->blockSize_, movie_->size_)) - at);
            memset(to, 0, take);
            return take;
        }

        size_t CopyHeld(uint32_t b, uint64_t at, uint64_t end, uint8_t* to)
        {
            const Movie& m = *movie_;
            const uint64_t blockAt = uint64_t(b) * m.blockSize_;
            const uint64_t blockEnd = std::min<uint64_t>(blockAt + m.blockSize_, m.size_);
            const size_t take = size_t(std::min(end, blockEnd) - at);
            memcpy(to, held_.data() + (at - blockAt), take);
            return take;
        }

        static bool Unpack(const uint8_t* data, uint32_t dataLength, uint32_t crc, uint8_t* to, uint32_t length)
        {
            const bool count = g_countCost.load(std::memory_order_relaxed);
            const int64_t start = count ? NowNs() : 0;
            bool good = Crc32(data, dataLength) == crc;
            if (good && dataLength == length)
                memcpy(to, data, length);
            else if (good)
                good = LZ4_decompress_safe(reinterpret_cast<const char*>(data), reinterpret_cast<char*>(to), int(dataLength), int(length)) == int(length);
            if (count)
            {
                ThreadCost().unpackNs += NowNs() - start;
                ThreadCost().unpackedBytes += length;
            }
            return good;
        }

        // A damaged place in NAME.hevc: from this read on the game gets the bytes of its own file, if NAME is still there (its decoder then
        // shows whole pictures again from the next one that stands alone, half a second on).
        std::unique_ptr<FileHandle> OpenName() const
        {
            auto file = FileHandle::OpenExisting(movie_->original, FileAccess::kFileReadData);
            return file && file->Size() == movie_->size_ ? std::move(file) : nullptr;
        }
        void OpenOriginal() { original_ = OpenName(); }
        // Whether the original is there to go on with.
        bool Damaged(uint64_t place)
        {
            OpenOriginal();
            zeros_ = !original_;
            if (!movie_->refused.exchange(true))
            {
                LogLine(fmt::format("[movie] {}: {} is damaged at byte {}: {}", movie_->name, rex::path_to_utf8(path_.filename()), place,
                    original_ ? "the game's own file from here on" : "a hole in the movie, there is no other file to take it from"));
            }
            return original_ != nullptr;
        }

        bool FromOriginal(uint64_t begin, uint64_t end, uint8_t* to, size_t* outRead)
        {
            if (!original_ || !ReadExactly(*original_, begin, to, size_t(end - begin)))
                return false;
            *outRead = size_t(end - begin);
            return true;
        }

        // The tags into what was read.
        void Tags(uint64_t begin, uint64_t end, uint8_t* out) const
        {
            const Movie& m = *movie_;
            auto it = std::lower_bound(m.tags_.begin(), m.tags_.end(), begin > 0x10010 ? begin - 0x10010 : 0,
                [](const Movie::Tag& tag, uint64_t value) { return tag.offset < value; });
            for (; it != m.tags_.end() && it->offset < end; ++it)
            {
                uint8_t bytes[kMovieTagBytes];
                bool made = false;
                for (uint32_t i = 0; i < kMovieTagBytes; ++i)
                {
                    const uint64_t place = i < it->first ? it->offset + i : it->offset + it->second + (i - it->first);
                    if (place < begin || place >= end)
                        continue;
                    if (!made)
                        MakeMovieTag(m.id, it->picture, bytes);
                    made = true;
                    out[place - begin] = bytes[i];
                }
            }
        }

        // The same for the sound's.
        void SoundTags(uint64_t begin, uint64_t end, uint8_t* out) const
        {
            const Movie& m = *movie_;
            // (the runs do not overlap)
            auto it = std::partition_point(m.soundRuns_.begin(), m.soundRuns_.end(), [&](const Movie::SoundRun& run) { return run.offset + run.length <= begin; });
            for (; it != m.soundRuns_.end() && it->offset < end; ++it)
            {
                const uint32_t sound = it->sound & ~Movie::kRest, rest = (it->sound & Movie::kRest) != 0 ? kRestChannel : 0;
                const uint32_t id = m.sounds->firstId + sound, channels = m.sounds->sounds[sound].channels;
                if (it->place == 0 && !rest && it->offset >= begin && g_soundComing)
                    g_soundComing(id);
                const uint64_t last = std::min(it->offset + it->length, end);
                for (uint64_t at = std::max(it->offset, begin); at < last;)
                {
                    const uint32_t place = it->place + uint32_t(at - it->offset), index = place / kAdxBlockBytes, inside = place % kAdxBlockBytes;
                    const size_t take = size_t(std::min<uint64_t>(kAdxBlockBytes - inside, last - at));
                    uint8_t tag[kAdxBlockBytes];
                    MakeSoundTag(id, index / channels, index % channels + rest, tag);
                    memcpy(out + (at - begin), tag + inside, take);
                    at += take;
                }
            }
        }

        // The packs of the sound streams out of NAME itself. False: it could not be read.
        bool SoundFromOriginal(uint64_t begin, uint64_t end, uint8_t* out)
        {
            const uint64_t from = begin / kSector * kSector, to = std::min<uint64_t>((end + kSector - 1) / kSector * kSector, movie_->size_);
            const uint8_t* const own = ownBytes_.Need(size_t(to - from));
            if (!ReadExactly(*soundFrom_, from, ownBytes_.data(), size_t(to - from)))
                return false;
            for (uint64_t at = from; at < to; at += kSector)
            {
                // A pack header (00 00 01 BA, 12 bytes) and a packet of the streams C0 to DF.
                const uint8_t* const p = own + (at - from);
                const uint64_t length = std::min<uint64_t>(kSector, to - at);
                if (length < 16 || p[0] != 0 || p[1] != 0 || p[2] != 1 || p[3] != 0xBA || p[12] != 0 || p[13] != 0 || p[14] != 1 || (p[15] & 0xE0) != 0xC0)
                    continue;
                const uint64_t first = std::max(at, begin), last = std::min(at + length, end);
                if (first < last)
                    memcpy(out + (first - begin), own + (first - from), size_t(last - first));
            }
            return true;
        }

        std::unique_ptr<FileHandle> file_, original_, soundFrom_;
        std::shared_ptr<Movie> movie_;
        std::mutex mutex_;
        Buffer packed_, held_, ownBytes_;
        uint32_t blockHeld_ = UINT32_MAX;
        bool plain_ = false, told_ = false, soundTold_ = false;
        bool zeros_ = false; // damaged, and nothing else has it
    };

    // The view for a game's thread, and what its sound is.
    static std::unique_ptr<FileHandle> MakeView(std::unique_ptr<FileHandle> file, std::shared_ptr<Movie> movie, std::string& why)
    {
        const auto sounds = movie->sounds;
        auto view = std::make_unique<MovieView>(std::move(file), std::move(movie));
        const char* no = !sounds ? nullptr : sounds->damaged ? "its Opus is damaged" : g_noOpusInMovies ? g_noOpusInMovies() : nullptr;
        if (!sounds)
            why = "the game's own sound";
        else if (no && view->OwnSound())
            why = fmt::format("the game's own sound ({})", no);
        else
            why = fmt::format("its sound as Opus, stereo{}", no ? fmt::format(" ({}, but the game's own file is not there)", no) : "");
        return view;
    }

    std::unique_ptr<FileHandle> OpenMovie(const std::filesystem::path& path, const std::filesystem::path& original, std::string& why)
    {
        Registry& registry = GetRegistry();
        const std::string key = rex::path_to_utf8(path);
        std::shared_ptr<Movie> movie;
        {
            std::lock_guard lock(registry.mutex);
            const auto id = registry.ids.find(key);
            if (id != registry.ids.end())
            {
                const auto it = registry.movies.find(id->second);
                if (it != registry.movies.end())
                    movie = it->second;
            }
        }
        if (movie && movie->refused && !movie->alone)
        {
            why = "it was damaged or did not decode before";
            return nullptr;
        }

        auto file = OpenFile(path, true);
        if (!file)
        {
            why = "it could not be opened, or is not whole";
            return nullptr;
        }
        if (movie)
        {
            movie->used_ = NowNs();
            return MakeView(std::move(file), std::move(movie), why);
        }

        uint8_t h[kHeaderBytes];
        if (file->Size() < kHeaderBytes || !ReadExactly(*file, 0, h, sizeof(h)) || memcmp(h, kMagic, 8) != 0 || (Le32(h + 8) != 3 && Le32(h + 8) != 4) || Le32(h + 12) != 1)
        {
            why = "it is not an H.265 movie of this port's kind";
            return nullptr;
        }
        if (Crc32(h, kHeaderBytes - 4) != Le32(h + kHeaderBytes - 4))
        {
            why = "its header is damaged";
            return nullptr;
        }
        if (Le64(h + 24) != file->Size())
        {
            why = fmt::format("it is cut short: {} of {} bytes", file->Size(), Le64(h + 24));
            return nullptr;
        }

        movie = std::make_shared<Movie>();
        Movie& m = *movie;
        m.size_ = Le64(h + 16);
        m.blockSize_ = Le32(h + 32);
        const uint32_t blockCount = Le32(h + 36), tagCount = Le32(h + 56), frameCount = Le32(h + 60);
        const uint64_t indexAt = Le64(h + 40), blocksAt = Le64(h + 48), tagsAt = Le64(h + 64), framesAt = Le64(h + 72);
        m.width = Le32(h + 80);
        m.height = Le32(h + 84);
        m.fpsMilli = Le32(h + 88);
        const uint64_t fileSize = file->Size();
        const uint32_t soundCount = Le32(h + 96), runCount = Le32(h + 100);
        const uint64_t soundsAt = framesAt + uint64_t(frameCount) * 16;
        if (m.blockSize_ < 4096 || m.blockSize_ > (4u << 20) || blockCount != (m.size_ + m.blockSize_ - 1) / m.blockSize_ || m.width == 0 || m.width > 4096 ||
            m.height == 0 || m.height > 4096 || frameCount == 0 || frameCount > 0x1FFFFF || tagCount != frameCount || indexAt != kHeaderBytes ||
            tagsAt != indexAt + uint64_t(blockCount) * 8 || framesAt != tagsAt + uint64_t(tagCount) * 16 || soundCount > 32 || runCount > (4u << 20) ||
            (soundCount != 0) != (Le32(h + 8) == 4) || (soundCount != 0 && Le64(h + 104) != soundsAt) ||
            blocksAt != soundsAt + soundCount * kSoundBytes + runCount * kSoundRunBytes || blocksAt > fileSize)
        {
            why = "its header makes no sense";
            return nullptr;
        }

        Buffer tables;
        const size_t tableBytes = size_t(blocksAt - indexAt);
        uint8_t* const t = tables.Need(tableBytes);
        if (!ReadExactly(*file, indexAt, t, tableBytes) || Crc32(t, tableBytes) != Le32(h + 92))
        {
            why = "its tables are damaged";
            return nullptr;
        }

        m.blocks_.resize(size_t(blockCount) + 1);
        m.blockCrcs_.resize(blockCount);
        m.blocks_[0] = blocksAt;
        for (uint32_t i = 0; i < blockCount; ++i)
        {
            m.blocks_[i + 1] = m.blocks_[i] + Le32(t + size_t(i) * 8);
            m.blockCrcs_[i] = Le32(t + size_t(i) * 8 + 4);
        }
        bool good = m.blocks_[blockCount] <= fileSize;

        m.tags_.resize(tagCount);
        m.codedPlace.assign(frameCount, UINT32_MAX);
        uint64_t before = 0;
        for (uint32_t i = 0; i < tagCount && good; ++i)
        {
            const uint8_t* const p = t + (tagsAt - indexAt) + size_t(i) * 16;
            Movie::Tag& tag = m.tags_[i];
            tag = { Le64(p), Le32(p + 8), uint16_t(Le16(p + 12)), uint16_t(Le16(p + 14)) };
            good = tag.picture < frameCount && tag.first >= 1 && tag.first <= kMovieTagBytes && tag.offset >= before &&
                tag.offset + tag.second + kMovieTagBytes <= m.size_ && m.codedPlace[tag.picture] == UINT32_MAX;
            before = tag.offset;
            if (good)
                m.codedPlace[tag.picture] = i;
        }

        m.frames.resize(frameCount);
        uint64_t next = m.blocks_[blockCount];
        for (uint32_t i = 0; i < frameCount && good; ++i)
        {
            const uint8_t* const p = t + (framesAt - indexAt) + size_t(i) * 16;
            Movie::Frame& frame = m.frames[i];
            frame = { Le64(p), Le32(p + 8) & 0x7FFFFFFF, Le32(p + 12), (Le32(p + 8) >> 31) != 0 };
            good = frame.offset == next && frame.size != 0 && frame.size <= fileSize - frame.offset;
            next = frame.offset + frame.size;
        }

        std::shared_ptr<SoundFile> sounds;
        if (soundCount != 0 && good)
        {
            sounds = std::make_shared<SoundFile>();
            sounds->movie = true;
            sounds->path = path;
            sounds->original = original;
            sounds->name = rex::path_to_utf8(original.filename());
            sounds->sounds.resize(soundCount);
            for (uint32_t i = 0; i < soundCount && good; ++i)
            {
                SoundFile::Sound& s = sounds->sounds[i];
                good = ReadSoundEntry(t + (soundsAt - indexAt) + i * kSoundBytes, s) && s.start == 0 && s.next == 0 && s.tableAt == next &&
                    uint64_t(s.packets) * 4 + s.length <= fileSize - next;
                next += uint64_t(s.packets) * 4 + s.length;
            }
            std::vector<uint64_t> places(soundCount);
            uint64_t end = 0;
            m.soundRuns_.resize(runCount);
            for (uint32_t i = 0; i < runCount && good; ++i)
            {
                const uint8_t* const p = t + (soundsAt - indexAt) + soundCount * kSoundBytes + size_t(i) * kSoundRunBytes;
                Movie::SoundRun& run = m.soundRuns_[i];
                run = { Le64(p), Le32(p + 8), uint16_t(Le16(p + 12)), uint16_t(Le16(p + 14)) };
                const uint32_t sound = run.sound & ~Movie::kRest;
                good = sound < soundCount && run.length != 0 && run.offset >= end && run.offset + run.length <= m.size_;
                if (!good)
                    break;
                end = run.offset + run.length;
                if ((run.sound & Movie::kRest) != 0)
                {
                    good = run.place + uint64_t(run.length) <= sounds->sounds[sound].Bytes();
                }
                else
                {
                    good = run.place == places[sound];
                    places[sound] += run.length;
                }
            }
            for (uint32_t i = 0; i < soundCount && good; ++i)
                good = places[i] == sounds->sounds[i].Bytes();
        }
        if (!good || !m.frames[0].keyframe || next != fileSize)
        {
            why = "its tables make no sense";
            return nullptr;
        }
        if (sounds)
        {
            m.sounds = AddSounds(std::move(sounds));
            if (!m.sounds)
            {
                why = "there are too many sounds";
                return nullptr;
            }
        }

        m.fileSize_ = fileSize;
        m.headerCrc_ = Crc32(h, sizeof(h));
        m.frameFile_ = OpenFile(path, false);
        if (!m.frameFile_)
        {
            why = "it could not be opened a second time";
            return nullptr;
        }
        m.path = path;
        m.original = original;
        m.name = rex::path_to_utf8(original.filename());
        {
            const auto there = [](std::filesystem::path file, const char* suffix)
                {
                    std::error_code ec;
                    return std::filesystem::exists(file += suffix, ec);
                };
            m.alone = !there(original, "") && !there(original, ".lz4b") &&
                !(rex::filesystem::HasLz4BlocksSuffix(rex::path_to_utf8(path.filename())) && there(original, ".hevc"));
        }

        {
            std::lock_guard lock(registry.mutex);
            const int64_t now = NowNs();
            for (auto it = registry.movies.begin(); it != registry.movies.end();)
            {
                // (a refused one stays: it says why the game's own file is used)
                if (it->second.use_count() == 1 && !it->second->refused && now - it->second->used_ > kKeepNs)
                    it = registry.movies.erase(it);
                else
                    ++it;
            }
            const auto id = registry.ids.try_emplace(key, uint32_t(registry.ids.size()) + 1).first;
            m.id = id->second;
            m.used_ = now;
            registry.movies[m.id] = movie;
        }
        g_anyMovie = true;
        return MakeView(std::move(file), std::move(movie), why);
    }

    std::shared_ptr<Movie> FindMovie(uint32_t id)
    {
        Registry& registry = GetRegistry();
        std::lock_guard lock(registry.mutex);
        const auto it = registry.movies.find(id);
        return it != registry.movies.end() ? it->second : nullptr;
    }

    std::shared_ptr<Movie> FindMovieByFile(const std::filesystem::path& path)
    {
        Registry& registry = GetRegistry();
        std::lock_guard lock(registry.mutex);
        const auto id = registry.ids.find(rex::path_to_utf8(path));
        const auto it = id != registry.ids.end() ? registry.movies.find(id->second) : registry.movies.end();
        return it != registry.movies.end() ? it->second : nullptr;
    }
}
