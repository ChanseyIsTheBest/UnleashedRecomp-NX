#include "sound_file.h"

#include <algorithm>
#include <cstring>
#include <map>

#include <fmt/format.h>
#include <rex/filesystem/lz4_blocks.h>
#include <rex/string.h>

namespace media
{
    std::atomic<bool> g_anySound{ false };
    void (*g_soundComing)(uint32_t id) = nullptr;

    namespace
    {
        using rex::filesystem::FileAccess;
        using rex::filesystem::FileHandle;

        constexpr char kMagic[8] = { 'U', 'R', 'A', 'D', 'X', 'O', '0', '1' };
        constexpr size_t kHeaderBytes = 128;
        constexpr size_t kSoundBytes = 64;
        constexpr uint8_t kTagMagic[3] = { 0x7A, 0xD5, 0xC3 };
        constexpr uint32_t kMostIds = 1u << 21; // the tag's

        struct Registry
        {
            std::mutex mutex;
            uint32_t nextId = 1;
            std::map<std::string, std::shared_ptr<SoundFile>> byPath;
            std::map<uint32_t, std::shared_ptr<SoundFile>> byFirstId;
        };
        Registry& GetRegistry()
        {
            static Registry registry;
            return registry;
        }

        // Under its lock: numbers for the file's sounds. False: there are too many.
        bool Number(Registry& registry, const std::shared_ptr<SoundFile>& file)
        {
            const uint32_t count = uint32_t(file->sounds.size());
            if (registry.nextId + count >= kMostIds)
                return false;
            file->firstId = registry.nextId;
            registry.nextId += count;
            registry.byFirstId[file->firstId] = file;
            return true;
        }

        bool ReadExactly(FileHandle& file, uint64_t offset, void* to, size_t length)
        {
            size_t got = 0;
            return file.Read(size_t(offset), to, length, &got) && got == length;
        }
    }

    void MakeSoundTag(uint32_t id, uint32_t block, uint32_t channel, uint8_t* out)
    {
        memcpy(out, kTagMagic, 3);
        uint32_t sum = 0;
        for (int i = 0; i < 6; ++i)
        {
            const uint32_t value = i < 3 ? id : block;
            out[3 + i] = uint8_t(0x80 | ((value >> (14 - 7 * (i % 3))) & 0x7F));
            sum += out[3 + i];
        }
        out[9] = uint8_t(0x80 | channel);
        sum += out[9];
        out[10] = uint8_t(0x80 | (sum & 0x7F));
        memset(out + 11, 0, kAdxBlockBytes - 11);
    }

    bool ParseSoundTag(const uint8_t* p, uint32_t* id, uint32_t* block, uint32_t* channel)
    {
        if (memcmp(p, kTagMagic, 3) != 0)
            return false;
        uint32_t sum = 0;
        for (int i = 3; i < 10; ++i)
        {
            if ((p[i] & 0x80) == 0)
                return false;
            sum += p[i];
        }
        if (p[10] != (0x80 | (sum & 0x7F)))
            return false;
        for (uint32_t i = 11; i < kAdxBlockBytes; ++i)
        {
            if (p[i] != 0)
                return false;
        }
        *id = (uint32_t(p[3] & 0x7F) << 14) | (uint32_t(p[4] & 0x7F) << 7) | (p[5] & 0x7F);
        *block = (uint32_t(p[6] & 0x7F) << 14) | (uint32_t(p[7] & 0x7F) << 7) | (p[8] & 0x7F);
        *channel = p[9] & 0x7F;
        return true;
    }

    std::shared_ptr<FileHandle> SoundFile::OpenOwn() const
    {
        auto file = FileHandle::OpenExisting(path, FileAccess::kFileReadData);
        return file && rex::filesystem::HasLz4BlocksSuffix(rex::path_to_utf8(path)) ? rex::filesystem::OpenLz4Blocks(std::move(file)) : std::move(file);
    }

    bool SoundFile::Read(uint64_t offset, void* to, size_t length)
    {
        std::shared_ptr<FileHandle> file;
        {
            std::lock_guard lock(mutex_);
            if (!file_)
                file_ = OpenOwn();
            file = file_;
        }
        return file && ReadExactly(*file, offset, to, length);
    }

    bool SoundFile::ReadOriginal(uint64_t offset, void* to, size_t length)
    {
        std::shared_ptr<FileHandle> file;
        {
            std::lock_guard lock(mutex_);
            if (!original_)
            {
                original_ = FileHandle::OpenExisting(original, FileAccess::kFileReadData);
                if (original_ && original_->Size() != size_)
                    original_.reset();
            }
            file = original_;
        }
        return file && ReadExactly(*file, offset, to, length);
    }

    void SoundFile::Close()
    {
        std::lock_guard lock(mutex_);
        file_.reset();
        original_.reset();
    }

    // The file as the game sees it: made from what is in memory, so any thread at any time.
    class SoundView final : public FileHandle
    {
    public:
        SoundView(std::shared_ptr<SoundFile> file) : FileHandle(file->path), file_(std::move(file)) {}

        bool Read(size_t fileOffset, void* buffer, size_t length, size_t* outRead) override
        {
            *outRead = 0;
            const SoundFile& f = *file_;
            if (fileOffset >= f.size_)
                return true;
            uint64_t at = fileOffset;
            const uint64_t end = at + std::min<uint64_t>(length, f.size_ - at);
            auto* out = static_cast<uint8_t*>(buffer);

            // The first sound whose blocks end after `at`.
            size_t i = size_t(std::upper_bound(f.sounds.begin(), f.sounds.end(), at, [](uint64_t value, const SoundFile::Sound& s)
                { return value < s.start + s.Bytes(); }) - f.sounds.begin());
            while (at < end)
            {
                const uint64_t start = i < f.sounds.size() ? f.sounds[i].start : f.size_;
                if (at < start)
                {
                    // Between the sounds: the stored bytes before this one end where it starts.
                    const uint64_t storedEnd = i < f.sounds.size() ? f.storedBefore_[i] : f.stored_.size();
                    const size_t take = size_t(std::min(end, start) - at);
                    memcpy(out, f.stored_.data() + (storedEnd - (start - at)), take);
                    out += take;
                    at += take;
                    continue;
                }
                const SoundFile::Sound& s = f.sounds[i];
                if (at == start && g_soundComing)
                    g_soundComing(f.firstId + uint32_t(i));
                const uint64_t soundEnd = std::min(end, start + s.Bytes());
                while (at < soundEnd)
                {
                    const uint64_t place = (at - start) / kAdxBlockBytes;
                    const uint32_t inside = uint32_t((at - start) % kAdxBlockBytes);
                    const size_t take = size_t(std::min<uint64_t>(kAdxBlockBytes - inside, soundEnd - at));
                    uint8_t tag[kAdxBlockBytes];
                    MakeSoundTag(f.firstId + uint32_t(i), uint32_t(place / s.channels), uint32_t(place % s.channels), tag);
                    memcpy(out, tag + inside, take);
                    out += take;
                    at += take;
                }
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
        uint64_t Size() override { return file_->size_; }

    private:
        const std::shared_ptr<SoundFile> file_;
    };

    std::unique_ptr<FileHandle> OpenSound(const std::filesystem::path& path, const std::filesystem::path& original, std::string& why)
    {
        Registry& registry = GetRegistry();
        const std::string key = rex::path_to_utf8(path);
        {
            std::lock_guard lock(registry.mutex);
            const auto it = registry.byPath.find(key);
            if (it != registry.byPath.end())
                return std::make_unique<SoundView>(it->second);
        }

        const auto file = FileHandle::OpenExisting(path, FileAccess::kFileReadData);
        if (!file)
        {
            why = "it could not be opened";
            return nullptr;
        }
        const uint64_t fileSize = file->Size();
        uint8_t h[kHeaderBytes];
        if (fileSize < kHeaderBytes || !ReadExactly(*file, 0, h, sizeof(h)) || memcmp(h, kMagic, 8) != 0 || Le32(h + 8) != 1)
        {
            why = "it is not a file of Opus sounds of this port's kind";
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

        auto made = std::make_shared<SoundFile>();
        SoundFile& f = *made;
        const uint32_t count = Le32(h + 12);
        f.size_ = Le64(h + 16);
        const uint64_t tableAt = Le64(h + 32), storedAt = Le64(h + 40), storedBytes = Le64(h + 48), opusAt = Le64(h + 56);
        if (count == 0 || count > 65536 || tableAt != kHeaderBytes || storedAt != tableAt + uint64_t(count) * kSoundBytes || opusAt != storedAt + storedBytes ||
            opusAt > fileSize || storedBytes > f.size_ || storedBytes > (256u << 20))
        {
            why = "its header makes no sense";
            return nullptr;
        }
        f.stored_.resize(size_t(opusAt - tableAt));
        if (!ReadExactly(*file, tableAt, f.stored_.data(), f.stored_.size()) || Crc32(f.stored_.data(), f.stored_.size()) != Le32(h + 64))
        {
            why = "its tables are damaged";
            return nullptr;
        }

        f.sounds.resize(count);
        f.storedBefore_.resize(count);
        uint64_t at = 0, before = 0, next = opusAt;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint8_t* const p = f.stored_.data() + size_t(i) * kSoundBytes;
            SoundFile::Sound& s = f.sounds[i];
            if (!ReadSoundEntry(p, s) || s.start < at || s.next > count || s.tableAt != next || s.start + s.Bytes() > f.size_)
            {
                why = "its table of sounds makes no sense";
                return nullptr;
            }
            before += s.start - at;
            f.storedBefore_[i] = before;
            at = s.start + s.Bytes();
            next += uint64_t(s.packets) * 4 + s.length;
        }
        if (before + (f.size_ - at) != storedBytes || next != fileSize)
        {
            why = "its table of sounds makes no sense";
            return nullptr;
        }
        f.stored_.erase(f.stored_.begin(), f.stored_.begin() + ptrdiff_t(storedAt - tableAt));
        f.path = path;
        f.original = original;
        f.name = rex::path_to_utf8(original.filename());

        std::lock_guard lock(registry.mutex);
        const auto [it, fresh] = registry.byPath.try_emplace(key, made);
        if (fresh)
        {
            if (!Number(registry, made))
            {
                registry.byPath.erase(it);
                why = "there are too many sounds";
                return nullptr;
            }
        }
        g_anySound = true;
        return std::make_unique<SoundView>(it->second);
    }

    bool ReadSoundEntry(const uint8_t* p, SoundFile::Sound& s)
    {
        s.start = Le64(p);
        s.blocks = Le32(p + 8);
        s.channels = uint16_t(Le16(p + 12));
        s.skip = uint16_t(Le16(p + 14));
        s.rate = Le32(p + 16);
        s.packets = Le32(p + 20);
        s.tableAt = Le64(p + 24);
        s.length = Le32(p + 32);
        s.tableCrc = Le32(p + 36);
        s.next = Le32(p + 44);
        return s.channels >= 1 && s.channels <= 2 && s.blocks != 0 && s.blocks < 1u << 21 && (s.rate == 48000 || s.rate == 32000) && s.packets != 0 &&
            s.packets <= 1u << 24 && uint64_t(s.packets) * 960 >= s.skip + uint64_t(s.blocks) * kAdxBlockSamples * 48000 / s.rate;
    }

    std::shared_ptr<SoundFile> AddSounds(std::shared_ptr<SoundFile> file)
    {
        Registry& registry = GetRegistry();
        std::lock_guard lock(registry.mutex);
        const auto [it, fresh] = registry.byPath.try_emplace(rex::path_to_utf8(file->path), file);
        if (fresh && !Number(registry, file))
        {
            registry.byPath.erase(it);
            return nullptr;
        }
        g_anySound = true;
        return it->second;
    }

    std::shared_ptr<SoundFile> FindSound(uint32_t id, uint32_t* index)
    {
        Registry& registry = GetRegistry();
        std::lock_guard lock(registry.mutex);
        auto it = registry.byFirstId.upper_bound(id);
        if (it == registry.byFirstId.begin())
            return nullptr;
        --it;
        if (id - it->first >= it->second->sounds.size())
            return nullptr;
        *index = id - it->first;
        return it->second;
    }
}
