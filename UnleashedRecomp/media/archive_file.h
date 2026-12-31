// NAME.lz4a: an archive NAME of the game (.ar, .ar.NN, .pfd) whose contents are packed with LZ4 instead of the Xbox 360's LZX (made by
// tools/media/pack_files.cpp). A quarter to a third larger than LZX, and unpacked about eight times as fast.
//
// The game packed its archives with XCompress: a 48-byte header (0F F5 12 EE ...), then for each piece its length and the LZX data; a .pfd is a plain
// archive of such files. The game sees NAME as it was: its size, and every byte that is not LZX data. The place of the LZX data holds a
// tag and as much of the LZ4 data as fits there (the game's own read brings it into the game's own memory); what does not fit is kept here
// from the same read. The game then gives the piece to XMemDecompress as always, whose hook (misc_impl.cpp) asks UnpackArchive first.
//
// The LZ4 blocks and their use are after the renut ultimate base's lz4_blocks.h (rr6-nx, GPL-3.0); the tag after its movies' and Culdcept Saga's
// port's.
//
// The file, little-endian:
//   header, 128 bytes: "URLZXL01", u32 1, u32 pieces, u64 size of NAME, u64 size of this file, u32 block size, u32 blocks, u32 packed and u32 full
//                      length of the kept bytes, u32 length of the pieces' and blocks' tables and the kept bytes together, u32 their CRC-32,
//                      zeros, u32 CRC-32 of the header before it
//   the pieces:        40 bytes each, in NAME's order: u64 where the LZX data lay in NAME, u32 its length, u32 its unpacked length, u64 where
//                      the LZ4 data is in this file, u32 its length, u32 its first block, u32 how many bytes right before it in NAME are kept
//                      (what else is between it and the piece before: zeros), u32 0
//   the blocks:        8 bytes each: u32 stored size (the block's own length: stored as it is), u32 CRC-32 of the stored bytes
//   the kept bytes:    an LZ4 block (or as they are, when that is not smaller): those of every piece, then all that follows the last piece
//   the LZ4 data
//
// The tag, 32 bytes: 16 fixed ones, u32 the file's number (given here), u32 the piece, u32 CRC-32 of those 24, u32 0.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "base/rex/filesystem.h"

namespace media
{
    std::unique_ptr<rex::filesystem::FileHandle> OpenArchive(const std::filesystem::path& path, const std::filesystem::path& original,
        std::string& why);

    // The size of NAME from the header of its .lz4a alone; false when anything about it is not right.
    bool ReadArchiveSize(const std::filesystem::path& path, uint64_t* size);

    // Whether any NAME.lz4a was opened so far.
    extern std::atomic<bool> g_anyArchive;

    enum class Unpacked
    {
        NotOurs, // LZX as always
        Done,
        Zeros    // damaged, and NAME is not there: nothing but zeros could be given
    };
    // `source` is what the game read of a piece's place. `room`: how much it expects at most; `size`: how much it was.
    Unpacked UnpackArchive(const uint8_t* source, uint32_t sourceSize, uint8_t* destination, uint32_t room, uint32_t& size);

    // The game's own unpacking, for a damaged piece whose LZX data is still there (os/switch_lzx.h).
    extern bool (*g_unpackLzx)(const uint8_t* source, uint32_t sourceSize, uint32_t windowSize, uint8_t* destination, uint32_t& size);
}
