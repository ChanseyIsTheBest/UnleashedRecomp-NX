// NAME.hevc: a movie NAME of the game (.sfd: CRI Sofdec, an MPEG-1 program stream with MPEG-1 video and ADX sound) whose pictures are H.265
// (made by tools/media/sfd_hevc.py). The game sees NAME as it was, the same size, every pack, packet header, sound packet and video header
// as it was, but each picture's slice data is zeros after a slice header and a 10-byte tag: the movie's number (given here) and the picture's
// place in display order. patches/movie_hevc_patches.cpp finds the tag where the game's MPEG decoder starts on a picture.
//
// Its sound can be Opus too (version 4, tools/media/sfd_sound.py; SwitchOpusMovieSound), a stereo one for each of the file's one or two sound
// streams (one a language). A stereo ADX stream is that. A 5.1 one (CRI AIX: three ADX layers of two channels, front, back, centre and bass) is
// folded as the port's own stereo output folds it (left + 0.75 centre + back left; no bass channel): the first layer's ADX blocks are the tags
// of sound_file.h, and the other two layers are zeros, which the game's decoder makes silence of. Only where the fold goes beyond full scale,
// which the first layer's 16 bits cannot hold, does the second layer have tags too: its samples are what is missing.
//
// From the renut ultimate base's rex/filesystem/sfd_hevc.h (rr6-nx, 21 November 2026; after Culdcept Saga's port; GPL-3.0): the tag, its place
// and the registry of the open movies are its. The container is this port's own (the magic's 02): the base describes the kept bytes with a 32-byte
// record a run, which is 19 MB in memory for this game's opening; here the whole view is LZ4 blocks of 128 KB (zeros and headers: 0.1 %, and
// the sound), and every table, block and H.265 frame has a check sum.
//
// The file, little-endian:
//   header, 128 bytes: "URSFDH02", u32 3 or 4, u32 1 (LZ4 blocks), u64 size of NAME, u64 size of this file, u32 block size, u32 blocks, u64 offset of
//                      the index, u64 offset of the blocks, u32 tags, u32 frames, u64 offset of the tags, u64 offset of the frame table, u32
//                      width, u32 height, u32 frame rate x 1000, u32 CRC-32 of the tables (from the index to the blocks), u32 sounds, u32 runs,
//                      u64 offset of the sounds' table (these three: zeros in version 3), zeros, u32 CRC-32 of the header before it
//   the index:         8 bytes a block: u32 its stored size (as it is when that is the block's own length), u32 CRC-32 of the stored bytes
//   the tags:          16 bytes a coded picture, in coded order: u64 the tag's first byte in NAME, u32 the picture's place in display order, u16
//                      how many of its bytes lie there, u16 how far from the first byte the others start (a packet header between; 0: none)
//   the frame table:   16 bytes a picture in display order: u64 offset in this file, u32 size | 0x80000000 for a keyframe (it has the parameter
//                      sets: decoding may start there), u32 CRC-32 of its bytes
//   the sounds:        (version 4) 64 bytes each: sound_file.h's, with 0 for the first block's offset, then u32 the stream (0xC0 or 0xC1) and
//                      u32 its layers (1: ADX, 3: AIX)
//   the runs:          (version 4) 16 bytes each, in NAME's order: where the tags lie. u64 offset in NAME, u32 the place of its first byte in
//                      the sound's blocks (block * 18 * channels + ...), u16 its length, u16 the sound (its place in the table), 0x8000 more
//                      for the tags in the second layer. Without those, a sound's runs are its blocks from the first byte to the last.
//   the blocks, then the H.265 frames (Annex B, no B frames: the order of decoding is the order of display), then for each sound the table of
//   its Opus packets and the packets, as in NAME.adxo
//
// The tag has no zero byte: A5 5A C3, the movie's number and the picture's place in 3 bytes each (7 bits a byte, the high bit set, the most
// significant first), 0x80 | (the sum of those 6 bytes & 0x7F).
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "base/rex/filesystem.h"

#include "common.h"
#include "sound_file.h"

namespace media
{
    inline constexpr uint32_t kMovieTagBytes = 10;

    void MakeMovieTag(uint32_t id, uint32_t picture, uint8_t* out);
    bool ParseMovieTag(const uint8_t* p, uint32_t* id, uint32_t* picture);

    class Movie
    {
    public:
        struct Frame
        {
            uint64_t offset;
            uint32_t size;
            uint32_t crc;
            bool keyframe;
        };

        uint32_t id = 0;
        std::string name; // NAME, for the log
        std::filesystem::path path, original;
        uint32_t width = 0, height = 0, fpsMilli = 0;
        std::vector<Frame> frames;
        std::vector<uint32_t> codedPlace; // by display order: the picture's place in coded order

        // Nothing else has this movie: neither NAME nor NAME.lz4b is there, nor NAME.hevc beside NAME.hevc.lz4b. Then it plays whatever happens to it.
        bool alone = false;
        // Decoding failed for good, or the file is damaged: the next time the game opens NAME it gets the next file there is (if there is one).
        std::atomic<bool> refused{ false };
        // Some of the pictures are damaged and cannot be had elsewhere: from its next read on the game gets the bytes of its own file.
        std::atomic<bool> picturesDamaged{ false };
        // Its sound as Opus; null: the file has the game's own.
        std::shared_ptr<SoundFile> sounds;

        // Frames [first, last) in one read, as they lie in the file (FrameBytes); for the reader's thread only. The ones that cannot be read are
        // zeros, false when that is all of them.
        bool ReadFrames(uint32_t first, uint32_t last, uint8_t* to);
        uint64_t FrameBytes(uint32_t first, uint32_t last) const { return frames[last - 1].offset + frames[last - 1].size - frames[first].offset; }

    private:
        friend class MovieView;
        friend std::unique_ptr<rex::filesystem::FileHandle> OpenMovie(const std::filesystem::path&, const std::filesystem::path&, std::string&);

        struct Tag
        {
            uint64_t offset;
            uint32_t picture;
            uint16_t first, second;
        };
        // Bytes of NAME that are tags of a sound's blocks, `place` the first one's among them.
        struct SoundRun
        {
            uint64_t offset;
            uint32_t place;
            uint16_t length, sound;
        };
        static constexpr uint16_t kRest = 0x8000; // in `sound`: the second layer's

        uint64_t size_ = 0;
        uint32_t blockSize_ = 0;
        std::vector<uint64_t> blocks_; // block i at blocks_[i] .. blocks_[i + 1]
        std::vector<uint32_t> blockCrcs_;
        std::vector<Tag> tags_;
        std::vector<SoundRun> soundRuns_;
        // NAME.hevc itself when `path` is a damaged NAME.hevc.lz4b and there is one.
        std::unique_ptr<rex::filesystem::FileHandle> Plain() const;

        std::unique_ptr<rex::filesystem::FileHandle> frameFile_;
        uint32_t headerCrc_ = 0;
        uint64_t fileSize_ = 0;
        std::atomic<int64_t> used_{ 0 };
    };

    // A handle that reads NAME (`original`: where it would lie, for the blocks of a damaged NAME.hevc) out of `path`, or nullptr and why not. With a
    // handle `why` is what its sound is.
    std::unique_ptr<rex::filesystem::FileHandle> OpenMovie(const std::filesystem::path& path, const std::filesystem::path& original,
        std::string& why);

    // Whether a movie that opens now is to have its sound as Opus, or why not (null: yes). When not, the sound's part of NAME is read from NAME
    // itself; a file without NAME beside it has nothing but the Opus.
    extern const char* (*g_noOpusInMovies)();

    // The movie whose tags carry `id`; null when it was never opened or was let go.
    std::shared_ptr<Movie> FindMovie(uint32_t id);
    std::shared_ptr<Movie> FindMovieByFile(const std::filesystem::path& path); // NAME.hevc

    // NAME.hevc.lz4b holds NAME.hevc in ZXC blocks. What the game reads of it is unpacked by the movies' reader thread, a piece ahead: it calls
    // UnpackForGame when g_wakeReader was called, until there is nothing left to do (false). Without that thread (g_wakeReader null or false) the
    // reading thread does it itself.
    extern bool (*g_wakeReader)();
    bool UnpackForGame();
    // What the reader's thread has unpacked so far, for the log (counted while g_countCost is on).
    struct UnpackCost
    {
        std::atomic<uint64_t> bytes{ 0 }, ns{ 0 }, longest{ 0 }; // the longest: one piece for the game
        std::atomic<uint64_t> gameWaits{ 0 }, gameWaitNs{ 0 }, gameWaitMost{ 0 }, inGame{ 0 }; // the game's thread waited, and unpacked itself
    };
    extern UnpackCost g_unpackCost;

    // Whether any NAME.hevc was opened so far.
    extern std::atomic<bool> g_anyMovie;
}
