// Where the LZX data lies in the game's archives, and what it unpacks to: for pack_files.cpp and reader_test.cpp.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include <media/common.h>
#include <os/switch_lzx.h>

using Bytes = std::vector<uint8_t>;

struct Piece
{
    uint64_t offset;
    uint32_t length, unpacked;
};

inline uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline uint64_t Be64(const uint8_t* p) { return uint64_t(Be32(p)) << 32 | Be32(p + 4); }
// The pieces of one XCompress file inside `data` ([at, at + size)); false when it is none, or not of the kind this game has.
inline bool LzxPieces(const Bytes& data, uint64_t at, uint64_t size, std::vector<Piece>& pieces)
{
    if (at > data.size() || size > data.size() - at || size < 0x34)
        return false;
    const uint8_t* const d = data.data() + at;
    if (Be32(d) != 0x0FF512EE || Be32(d + 16) != 0x20000)
        return false;
    const uint64_t unpacked = Be64(d + 24);
    const uint32_t most = Be32(d + 40);
    if (most == 0 || most > (256u << 20)) // (the largest of this game: 73 MB in one piece, game/Inspire/scene/evrt_m8_03.ar)
        return false;
    std::vector<Piece> found;
    uint64_t in = 0x30, done = 0;
    while (done < unpacked)
    {
        if (in + 4 > size)
            return false;
        const uint32_t length = Be32(d + in);
        if (length == 0 || length > size - in - 4)
            return false;
        const uint32_t out = uint32_t(std::min<uint64_t>(most, unpacked - done));
        found.push_back({ at + in + 4, length, out });
        in += 4 + uint64_t(length);
        done += out;
    }
    pieces.insert(pieces.end(), found.begin(), found.end());
    return true;
}

// The members of a plain archive (.pfd): u32 0, 0x10, 0x14, alignment; then u32 entry size, u32 data size, u32 data offset, ..., the name.
inline void MemberPieces(const Bytes& data, std::vector<Piece>& pieces)
{
    if (data.size() < 16 || media::Le32(data.data() + 4) != 0x10 || media::Le32(data.data() + 8) != 0x14)
        return;
    for (uint64_t at = 16; at + 20 <= data.size();)
    {
        const uint32_t entry = media::Le32(data.data() + at);
        if (entry < 20)
            break;
        LzxPieces(data, at + media::Le32(data.data() + at + 8), media::Le32(data.data() + at + 4), pieces);
        at += entry;
    }
}

// What the game's own data unpacks to; empty when the port's LZX decoder does not take it.
inline Bytes Unlzx(const Bytes& data, const Piece& piece)
{
    Bytes to(size_t(piece.unpacked) + 65536);
    uint32_t got = 0;
    if (!os::switch_lzx::Decompress(data.data() + piece.offset, piece.length, 0x20000, to.data(), got) || got != piece.unpacked)
        return {};
    to.resize(got);
    return to;
}

// The pieces of an .ar or a .pfd, in their order in the file.
inline std::vector<Piece> ArchivePieces(const Bytes& data)
{
    std::vector<Piece> pieces;
    if (!LzxPieces(data, 0, data.size(), pieces))
        MemberPieces(data, pieces);
    std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.offset < b.offset; });
    return pieces;
}
