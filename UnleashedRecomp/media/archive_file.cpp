#include "archive_file.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include <fmt/format.h>
#include <lz4.h>
#include <rex/string.h>

#include "common.h"

namespace media
{
    std::atomic<bool> g_anyArchive{ false };
    bool (*g_unpackLzx)(const uint8_t*, uint32_t, uint32_t, uint8_t*, uint32_t&) = nullptr;

    namespace
    {
        using rex::filesystem::FileAccess;
        using rex::filesystem::FileHandle;

        constexpr char kMagic[8] = { 'U', 'R', 'L', 'Z', 'X', 'L', '0', '1' };
        constexpr size_t kHeaderBytes = 128, kPieceBytes = 40, kBlockBytes = 8;
        constexpr uint32_t kTagBytes = 32;
        constexpr uint8_t kTag[16] = { 0xFF, 0x00, 0x00, 0xA7, 0x5C, 0x4C, 0x5A, 0x34, 0x61, 0xE3, 0x19, 0xD2, 0x7B, 0x80, 0x2F, 0xC6 };
        constexpr size_t kOneRead = 1u << 20;    // a piece up to this is one read of the file, even when not all of it fits in its place
        constexpr size_t kMostSpill = 24u << 20; // what did not fit, of all the pieces the game has not unpacked yet

        struct Archive
        {
            struct Piece
            {
                uint64_t offset;
                uint32_t length, unpacked;
                uint64_t at;
                uint32_t packed, firstBlock, keep, keptBefore; // (kept bytes before this piece's own)

                uint32_t Room() const { return length - kTagBytes; }
                uint32_t Spill() const { return packed > Room() ? packed - Room() : 0; }
            };
            struct Block
            {
                uint32_t stored, crc;
            };

            uint32_t id = 0;
            std::string name;
            std::filesystem::path path, original;
            uint64_t size = 0;
            uint32_t blockSize = 0;
            std::vector<Piece> pieces;
            std::vector<Block> blocks;
            std::vector<uint8_t> kept;
        };

        // The end of a piece's LZ4 data, from the read of the rest of it until it is unpacked.
        struct Spill
        {
            uint64_t key;
            uint32_t length;
            Buffer bytes;
        };

        std::mutex g_mutex;
        std::map<std::string, std::shared_ptr<Archive>> g_archives; // for as long as the game runs: what was read of them stays right
        std::vector<std::shared_ptr<Archive>> g_byId;
        std::vector<Spill> g_spills; // the oldest first
        size_t g_spillBytes = 0;

        bool ReadExactly(FileHandle& file, uint64_t offset, void* to, size_t length)
        {
            size_t got = 0;
            return file.Read(size_t(offset), to, length, &got) && got == length;
        }

        uint64_t Key(const Archive& archive, uint32_t piece) { return (uint64_t(archive.id) << 32) | piece; }

        void KeepSpill(const Archive& archive, uint32_t piece, const uint8_t* bytes, uint32_t length)
        {
            Spill spill{ Key(archive, piece), length, {} };
            memcpy(spill.bytes.Need(length), bytes, length);
            std::lock_guard lock(g_mutex);
            for (Spill& old : g_spills)
            {
                if (old.key == spill.key)
                    return;
            }
            g_spillBytes += length;
            g_spills.push_back(std::move(spill));
            size_t drop = 0;
            while (g_spillBytes > kMostSpill && drop + 1 < g_spills.size())
                g_spillBytes -= g_spills[drop++].length;
            g_spills.erase(g_spills.begin(), g_spills.begin() + ptrdiff_t(drop));
        }

        bool TakeSpill(const Archive& archive, uint32_t piece, uint32_t length, Buffer& bytes)
        {
            std::lock_guard lock(g_mutex);
            for (size_t i = 0; i < g_spills.size(); ++i)
            {
                if (g_spills[i].key == Key(archive, piece))
                {
                    const bool good = g_spills[i].length == length;
                    bytes = std::move(g_spills[i].bytes);
                    g_spillBytes -= g_spills[i].length;
                    g_spills.erase(g_spills.begin() + ptrdiff_t(i));
                    return good;
                }
            }
            return false;
        }

        void MakeTag(const Archive& archive, uint32_t piece, uint8_t* tag)
        {
            memcpy(tag, kTag, sizeof(kTag));
            const auto put = [&](size_t at, uint32_t value)
                {
                    for (int i = 0; i < 4; ++i)
                        tag[at + i] = uint8_t(value >> (8 * i));
                };
            put(16, archive.id);
            put(20, piece);
            put(24, Crc32(tag, 24));
            put(28, 0);
        }

        class ArchiveView final : public FileHandle
        {
        public:
            ArchiveView(std::unique_ptr<FileHandle> file, std::shared_ptr<Archive> archive)
                : FileHandle(file->path()), file_(std::move(file)), archive_(std::move(archive)) {}

            // Any number of threads at once.
            bool Read(size_t fileOffset, void* buffer, size_t length, size_t* outRead) override
            {
                *outRead = 0;
                const Archive& a = *archive_;
                if (fileOffset >= a.size)
                    return true;
                uint64_t at = fileOffset;
                const uint64_t end = at + std::min<uint64_t>(length, a.size - at);
                auto* out = static_cast<uint8_t*>(buffer);

                size_t i = size_t(std::upper_bound(a.pieces.begin(), a.pieces.end(), at, [](uint64_t value, const Archive::Piece& p)
                    { return value < p.offset + p.length; }) - a.pieces.begin());
                while (at < end)
                {
                    const bool last = i == a.pieces.size();
                    const uint64_t start = last ? a.size : a.pieces[i].offset;
                    if (at < start)
                    {
                        // Zeros, then the kept bytes before the piece.
                        const uint64_t keptAt = last ? a.pieces.back().keptBefore + a.pieces.back().keep : a.pieces[i].keptBefore;
                        const uint64_t keep = last ? a.kept.size() - keptAt : a.pieces[i].keep;
                        const uint64_t stop = std::min(end, start);
                        const uint64_t zeros = std::min(stop, std::max(at, start - keep));
                        memset(out, 0, size_t(zeros - at));
                        out += zeros - at;
                        at = zeros;
                        memcpy(out, a.kept.data() + keptAt + (at - (start - keep)), size_t(stop - at));
                        out += stop - at;
                        at = stop;
                        continue;
                    }
                    const Archive::Piece& p = a.pieces[i];
                    const uint32_t from = uint32_t(at - start), to = uint32_t(std::min<uint64_t>(end - start, p.length));
                    if (!ReadPiece(uint32_t(i), from, to, out))
                        return false;
                    out += to - from;
                    at = start + to;
                    ++i;
                }
                *outRead = size_t(end - fileOffset);
                return true;
            }

            bool Write(size_t, const void*, size_t, size_t* outWritten) override
            {
                *outWritten = 0;
                return false;
            }
            bool SetLength(size_t) override { return false; }
            void Flush() override {}
            uint64_t Size() override { return archive_->size; }

        private:
            // The bytes [from, to) of a piece's place: the tag, the LZ4 data as far as it goes, zeros.
            bool ReadPiece(uint32_t index, uint32_t from, uint32_t to, uint8_t* out)
            {
                const Archive& a = *archive_;
                const Archive::Piece& p = a.pieces[index];
                if (from < kTagBytes)
                {
                    uint8_t tag[kTagBytes];
                    MakeTag(a, index, tag);
                    const uint32_t take = std::min(to, kTagBytes) - from;
                    memcpy(out, tag + from, take);
                    out += take;
                    from += take;
                }
                if (from >= to)
                    return true;

                const uint32_t here = std::min(p.packed, p.Room()); // of the LZ4 data in its place
                const uint32_t first = std::min(from - kTagBytes, here), last = std::min(to - kTagBytes, here);
                const uint32_t spill = to == p.length ? p.Spill() : 0; // with the end of the place comes what did not fit there
                if (spill != 0 && last - first + spill <= kOneRead)
                {
                    Buffer all;
                    uint8_t* const bytes = all.Need(last - first + spill);
                    if (!ReadExactly(*file_, p.at + first, bytes, last - first + spill))
                        return false;
                    memcpy(out, bytes, last - first);
                    KeepSpill(a, index, bytes + (last - first), spill);
                }
                else if (last > first && !ReadExactly(*file_, p.at + first, out, last - first))
                {
                    return false;
                }
                else if (spill != 0)
                {
                    Buffer rest;
                    if (ReadExactly(*file_, p.at + here, rest.Need(spill), spill))
                        KeepSpill(a, index, rest.data(), spill);
                }
                const uint32_t written = last - first;
                memset(out + written, 0, (to - from) - written);
                return true;
            }

            const std::unique_ptr<FileHandle> file_;
            const std::shared_ptr<Archive> archive_;
        };

        // The blocks of a piece out of [here][spill].
        bool Unpack(const Archive& a, const Archive::Piece& p, const uint8_t* here, uint32_t hereLength, const uint8_t* spill, uint8_t* destination)
        {
            Buffer joined; // for the block that lies in both
            uint32_t at = 0;
            const uint32_t count = (p.unpacked + a.blockSize - 1) / a.blockSize;
            for (uint32_t i = 0; i < count; ++i)
            {
                const Archive::Block& block = a.blocks[p.firstBlock + i];
                const uint32_t length = std::min(a.blockSize, p.unpacked - i * a.blockSize);
                const uint8_t* data;
                if (at + block.stored <= hereLength)
                {
                    data = here + at;
                }
                else if (at >= hereLength)
                {
                    data = spill + (at - hereLength);
                }
                else
                {
                    uint8_t* const whole = joined.Need(block.stored);
                    memcpy(whole, here + at, hereLength - at);
                    memcpy(whole + (hereLength - at), spill, block.stored - (hereLength - at));
                    data = whole;
                }
                if (Crc32(data, block.stored) != block.crc)
                    return false;
                uint8_t* const to = destination + size_t(i) * a.blockSize;
                if (block.stored == length)
                    memcpy(to, data, length);
                else if (LZ4_decompress_safe(reinterpret_cast<const char*>(data), reinterpret_cast<char*>(to), int(block.stored), int(length)) != int(length))
                    return false;
                at += block.stored;
            }
            return true;
        }
    }

    std::unique_ptr<FileHandle> OpenArchive(const std::filesystem::path& path, const std::filesystem::path& original, std::string& why)
    {
        auto file = FileHandle::OpenExisting(path, FileAccess::kFileReadData);
        if (!file)
        {
            why = "it could not be opened";
            return nullptr;
        }
        const std::string key = rex::path_to_utf8(path);
        {
            std::lock_guard lock(g_mutex);
            const auto it = g_archives.find(key);
            if (it != g_archives.end())
                return std::make_unique<ArchiveView>(std::move(file), it->second);
        }

        uint8_t h[kHeaderBytes];
        const uint64_t fileSize = file->Size();
        if (fileSize < kHeaderBytes || !ReadExactly(*file, 0, h, sizeof(h)) || memcmp(h, kMagic, 8) != 0 || Le32(h + 8) != 1)
        {
            why = "it is not an archive of this port's kind";
            return nullptr;
        }
        if (Crc32(h, kHeaderBytes - 4) != Le32(h + kHeaderBytes - 4))
        {
            why = "its header is damaged";
            return nullptr;
        }
        if (Le64(h + 24) != fileSize)
        {
            why = fmt::format("it is cut short: {} of {} bytes", fileSize, Le64(h + 24));
            return nullptr;
        }
        auto made = std::make_shared<Archive>();
        Archive& a = *made;
        const uint32_t pieces = Le32(h + 12), blocks = Le32(h + 36), keptPacked = Le32(h + 40), kept = Le32(h + 44), tables = Le32(h + 48);
        a.size = Le64(h + 16);
        a.blockSize = Le32(h + 32);
        if (pieces == 0 || a.blockSize < 4096 || a.blockSize > (4u << 20) || uint64_t(pieces) * kPieceBytes + uint64_t(blocks) * kBlockBytes + keptPacked != tables ||
            keptPacked > kept || kHeaderBytes + uint64_t(tables) > fileSize || kept > a.size)
        {
            why = "its header makes no sense";
            return nullptr;
        }
        Buffer buffer;
        const uint8_t* const t = buffer.Need(tables);
        if (!ReadExactly(*file, kHeaderBytes, buffer.data(), tables) || Crc32(t, tables) != Le32(h + 52))
        {
            why = "its tables are damaged";
            return nullptr;
        }
        const uint8_t* const b = t + size_t(pieces) * kPieceBytes;
        a.blocks.resize(blocks);
        for (uint32_t i = 0; i < blocks; ++i)
            a.blocks[i] = { Le32(b + size_t(i) * kBlockBytes), Le32(b + size_t(i) * kBlockBytes + 4) };
        a.pieces.resize(pieces);
        uint64_t at = 0, next = kHeaderBytes + uint64_t(tables), keptAt = 0;
        uint32_t nextBlock = 0;
        bool good = true;
        for (uint32_t i = 0; i < pieces && good; ++i)
        {
            const uint8_t* const p = t + size_t(i) * kPieceBytes;
            Archive::Piece& piece = a.pieces[i];
            piece = { Le64(p), Le32(p + 8), Le32(p + 12), Le64(p + 16), Le32(p + 24), Le32(p + 28), Le32(p + 32), uint32_t(keptAt) };
            const uint32_t count = uint32_t((uint64_t(piece.unpacked) + a.blockSize - 1) / a.blockSize);
            good = piece.offset >= at && piece.length > kTagBytes && piece.offset + piece.length <= a.size && piece.unpacked != 0 && piece.at == next &&
                piece.firstBlock == nextBlock && count <= blocks - nextBlock && piece.keep <= piece.offset - at;
            uint64_t stored = 0;
            for (uint32_t k = 0; k < count && good; ++k)
            {
                stored += a.blocks[nextBlock + k].stored;
                good = a.blocks[nextBlock + k].stored <= std::min(a.blockSize, piece.unpacked - k * a.blockSize);
            }
            good = good && stored == piece.packed;
            at = piece.offset + piece.length;
            next += piece.packed;
            keptAt += piece.keep;
            nextBlock += count;
        }
        if (!good || nextBlock != blocks || next != fileSize || keptAt + (a.size - at) != kept)
        {
            why = "its tables make no sense";
            return nullptr;
        }
        a.kept.resize(kept);
        const uint8_t* const k = b + size_t(blocks) * kBlockBytes;
        if (keptPacked == kept)
            memcpy(a.kept.data(), k, kept);
        else if (LZ4_decompress_safe(reinterpret_cast<const char*>(k), reinterpret_cast<char*>(a.kept.data()), int(keptPacked), int(kept)) != int(kept))
        {
            why = "its kept bytes do not unpack";
            return nullptr;
        }
        a.name = rex::path_to_utf8(original.filename());
        a.path = path;
        a.original = original;

        std::lock_guard lock(g_mutex);
        const auto [it, fresh] = g_archives.try_emplace(key, made);
        if (fresh)
        {
            a.id = uint32_t(g_byId.size());
            g_byId.push_back(made);
        }
        g_anyArchive = true;
        return std::make_unique<ArchiveView>(std::move(file), it->second);
    }

    bool ReadArchiveSize(const std::filesystem::path& path, uint64_t* size)
    {
        uint8_t h[kHeaderBytes];
        const auto file = FileHandle::OpenExisting(path, FileAccess::kFileReadData);
        if (!file || !ReadExactly(*file, 0, h, sizeof(h)) || memcmp(h, kMagic, 8) != 0 || Le32(h + 8) != 1 || Crc32(h, kHeaderBytes - 4) != Le32(h + kHeaderBytes - 4) ||
            Le64(h + 24) != file->Size())
            return false;
        *size = Le64(h + 16);
        return true;
    }

    Unpacked UnpackArchive(const uint8_t* source, uint32_t sourceSize, uint8_t* destination, uint32_t room, uint32_t& size)
    {
        if (sourceSize < kTagBytes || memcmp(source, kTag, sizeof(kTag)) != 0 || Le32(source + 24) != Crc32(source, 24))
            return Unpacked::NotOurs;
        const uint32_t id = Le32(source + 16), index = Le32(source + 20);
        std::shared_ptr<Archive> archive;
        {
            std::lock_guard lock(g_mutex);
            if (id < g_byId.size())
                archive = g_byId[id];
        }
        if (!archive || index >= archive->pieces.size() || archive->pieces[index].length != sourceSize || archive->pieces[index].unpacked > room)
            return Unpacked::NotOurs;
        const Archive& a = *archive;
        const Archive::Piece& p = a.pieces[index];
        size = p.unpacked;

        const bool count = g_countCost.load(std::memory_order_relaxed);
        const int64_t start = count ? NowNs() : 0;
        Buffer spill;
        const bool good = (p.Spill() == 0 || TakeSpill(a, index, p.Spill(), spill)) &&
            Unpack(a, p, source + kTagBytes, std::min(p.packed, p.Room()), spill.data(), destination);
        if (count)
        {
            Cost& cost = ThreadCost();
            cost.unpackNs += NowNs() - start;
            cost.unpackedBytes += p.unpacked;
        }
        if (good)
            return Unpacked::Done;

        // What did not fit was let go meanwhile, or something is damaged: all of it from the file again.
        Buffer bytes;
        const auto file = FileHandle::OpenExisting(a.path, FileAccess::kFileReadData);
        if (file && ReadExactly(*file, p.at, bytes.Need(p.packed), p.packed) && Unpack(a, p, bytes.data(), p.packed, nullptr, destination))
            return Unpacked::Done;

        // The game's own LZX data. (its window: in the header before the first piece of an XCompress file, 128 KB in every file of this game)
        uint32_t got = 0;
        const auto original = FileHandle::OpenExisting(a.original, FileAccess::kFileReadData);
        if (g_unpackLzx && original && original->Size() == a.size && ReadExactly(*original, p.offset, bytes.Need(p.length), p.length) &&
            g_unpackLzx(bytes.data(), p.length, 0x20000, destination, got) && got == p.unpacked)
        {
            LogLine(fmt::format("[archive] {}: its LZ4 file is damaged (piece {} at byte {}): the game's own is used for it", a.name, index, p.at));
            return Unpacked::Done;
        }
        memset(destination, 0, p.unpacked);
        LogLine(fmt::format("[archive] {}: its LZ4 file is damaged (piece {} at byte {}), and the game's own file is not there: ZEROS", a.name, index, p.at));
        return Unpacked::Zeros;
    }
}
