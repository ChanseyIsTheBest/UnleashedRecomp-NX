// NAME.adxo: a file NAME of the game that holds CRI ADX sounds (.csb, .cpk) with the sounds as Opus (made by tools/media/adx_opus.py). The
// game sees NAME as it was, the same size, with every table, ADX header and end mark, but each ADX block (18 bytes: 32 samples of a channel) is a
// tag: the sound's number (given here) and the block's place in it. patches/sound_opus_patches.cpp finds the tags where the game's ADX
// decoder starts on them and takes the samples from sound_player.h.
//
// The idea and the tag are Sonic Adventure 2's port's on the renut ultimate base (its rex/filesystem/adx_opus.h, 21 November 2026; after Culdcept
// Saga's port; GPL-3.0). The container is this port's own: check sums on every table and packet, and which sound follows a sound's end.
//
// The file, little-endian:
//   header, 128 bytes: "URADXO01", u32 1, u32 sounds, u64 size of NAME, u64 size of this file, u64 offset of the sounds' table, u64 offset and
//                      u64 length of the stored bytes, u64 offset of the Opus, u32 CRC-32 of the table and the stored bytes, zeros, u32 CRC-32 of
//                      the header before it
//   the sounds:        64 bytes each, in NAME's order: u64 the first block's offset in NAME, u32 blocks of a channel, u16 channels, u16 decoded
//                      samples before the sound's first one, u32 sample rate, u32 Opus packets, u64 offset of the packets' table, u32 length
//                      of the packets, u32 CRC-32 of the packets' table, u32 kbit/s, u32 the sound that follows (its place in this table + 1;
//                      itself for a loop; 0: none), zeros
//   the stored bytes:  everything of NAME that is not a sound's blocks, in order
//   the Opus:          for each sound u16 length and u16 CRC (the low half of the CRC-32) a packet, then the packets: 20 ms each, 48 kHz
//
// The tag, 18 bytes, no block of it an end mark (the first bit is clear): 7A D5 C3, the sound's number and the block's place in 3 bytes each (7 bits
// a byte, the high bit set, the most significant first), 0x80 | the channel, 0x80 | (the sum of those 7 bytes & 0x7F), 7 zeros. A movie's sound
// (movie_file.h) has the same, with the channel + kRestChannel for the part of the samples beyond full scale.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "base/rex/filesystem.h"

#include "common.h"

namespace media
{
    inline constexpr uint32_t kAdxBlockBytes = 18;
    inline constexpr uint32_t kAdxBlockSamples = 32;

    inline constexpr uint32_t kRestChannel = 2;

    void MakeSoundTag(uint32_t id, uint32_t block, uint32_t channel, uint8_t* out);
    bool ParseSoundTag(const uint8_t* p, uint32_t* id, uint32_t* block, uint32_t* channel);

    class SoundFile
    {
    public:
        struct Sound
        {
            uint64_t start = 0; // of its blocks in NAME
            uint32_t blocks = 0, rate = 0, packets = 0;
            uint16_t channels = 0, skip = 0;
            uint64_t tableAt = 0;
            uint32_t length = 0, tableCrc = 0;
            uint32_t next = 0;

            uint64_t Bytes() const { return uint64_t(blocks) * channels * kAdxBlockBytes; }
        };

        uint32_t firstId = 0; // sound i of the file is number firstId + i
        // The sounds of a movie (movie_file.h): their blocks do not lie in one piece in NAME, and a damaged packet is 20 ms of silence, not the
        // end of the sound.
        bool movie = false;
        std::atomic<bool> damaged{ false }; // (a movie's: some packet was; the movie's file then shows the game its own sound)
        std::string name;     // NAME, for the log
        std::filesystem::path path, original;
        std::vector<Sound> sounds;

        // Bytes of this file, opened when needed. Any thread.
        bool Read(uint64_t offset, void* to, size_t length);
        // The game's own blocks, when NAME is still there.
        bool ReadOriginal(uint64_t offset, void* to, size_t length);
        // Closes both until they are needed again.
        void Close();

    private:
        friend class SoundView;
        friend std::unique_ptr<rex::filesystem::FileHandle> OpenSound(const std::filesystem::path&, const std::filesystem::path&, std::string&);
        std::shared_ptr<rex::filesystem::FileHandle> OpenOwn() const;

        uint64_t size_ = 0;
        std::vector<uint8_t> stored_;
        std::vector<uint64_t> storedBefore_; // of sound i: how many stored bytes lie before its blocks
        std::mutex mutex_;
        std::shared_ptr<rex::filesystem::FileHandle> file_, original_;
    };

    // A handle that reads NAME (`original`: where it would lie) out of `path`, or nullptr and why not.
    std::unique_ptr<rex::filesystem::FileHandle> OpenSound(const std::filesystem::path& path, const std::filesystem::path& original,
        std::string& why);

    // The sounds of a movie: `file` with everything but its numbers. Gives the ones known by its path when there are any already; nullptr:
    // there are too many sounds.
    std::shared_ptr<SoundFile> AddSounds(std::shared_ptr<SoundFile> file);
    // The table's entry of a sound (above), checked against itself only.
    bool ReadSoundEntry(const uint8_t* entry, SoundFile::Sound& sound);

    // The file with the sound of this number, and the sound's place in it. A file keeps its numbers as long as the game runs: a bank stays in
    // the game's memory long after its file is closed.
    std::shared_ptr<SoundFile> FindSound(uint32_t id, uint32_t* index);

    // Whether any NAME.adxo was opened so far.
    extern std::atomic<bool> g_anySound;

    // Told of the sounds whose first blocks the game has just read (sound_player.h).
    extern void (*g_soundComing)(uint32_t id);
}
