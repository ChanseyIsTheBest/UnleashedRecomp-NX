// The sizes and constants of CMAA2's passes (deko3d_cmaa2.cpp; shader/deko3d/cmaa2_common.glsli). From the renut ultimate
// base (render/cmaa2_rules.h), without its rooms for a changing resolution: here a new size makes new textures.
#pragma once

#include <cstdint>

namespace deko3d_port::cmaa2
{
    constexpr uint32_t HEAD_WORDS = 8; // The two indirect draws of what was found (vertices, instances, first of each).
    constexpr uint32_t LINE_WORDS = 2; // A Z of edges.
    constexpr uint32_t CORNER_WORDS = 3; // A pixel with a corner of edges: its place and its colour.
    constexpr uint32_t COLOUR_THREADS = 8192; // They share the pixels with a corner (cmaa2_colours_cs).
    constexpr uint32_t Z_THREADS = 2048; // They share the middles of Zs (cmaa2_zs_cs).
    constexpr uint32_t LARGEST = 4096; // Of the picture, across or down.

    struct Constants
    {
        float pic[4]; // A block of four pixels in the picture's uv; a pixel in it.
        float edg[4]; // 1 / the size of the picture of edges; the step an edge needs; the part of the steps beside it taken off.
        float end[4]; // The last column and row of blocks where the picture ends within one (else past all).
        uint32_t most[4]; // Room for corners and lines; where the lines begin, in words after the head, and the middles of Zs.
        uint32_t rest[4]; // The edges that are in the picture in such a column, such a row; the cells across and down.
    };
    static_assert(sizeof(Constants) == 80);

    struct Sizes
    {
        uint32_t width = 0, height = 0;
        uint32_t blocksAcross = 0, blocksDown = 0; // Of 4 x 4 pixels, the last ones cut off by the picture's end.

        uint32_t EdgesWidth() const { return blocksAcross + 2; } // With an empty block all round.
        uint32_t EdgesHeight() const { return blocksDown + 2; }
        uint32_t CellsAcross() const { return blocksAcross + 1; } // The shapes' cells lie between the blocks.
        uint32_t CellsDown() const { return blocksDown + 1; }
        uint32_t Cells() const { return CellsAcross() * CellsDown(); }
        uint32_t Lines() const { return Cells() * 2; } // Those past the room are left out, which also bounds the cost.
        uint32_t Corners() const { return Cells() * 4; } // A quarter of the pixels, as in Intel's lists.
        uint32_t BufferBytes() const { return (HEAD_WORDS + Corners() * CORNER_WORDS + Lines() * LINE_WORDS + 1 + Lines()) * 4; }
    };

    inline bool SizesOf(uint32_t width, uint32_t height, Sizes& out)
    {
        if (width < 16 || height < 16 || width > LARGEST || height > LARGEST)
            return false;

        out = { width, height, (width + 3) / 4, (height + 3) / 4 };
        return true;
    }

    // Intel's "high" quality: an edge is a step over 0.07, less a tenth of the greatest step beside it.
    constexpr float STEP = 0.07f, BESIDE = 0.10f;

    inline Constants ConstantsOf(const Sizes& s)
    {
        Constants k{};
        const float w = float(s.width), h = float(s.height);
        k.pic[0] = 4.0f / w, k.pic[1] = 4.0f / h, k.pic[2] = 1.0f / w, k.pic[3] = 1.0f / h;
        k.edg[0] = 1.0f / float(s.EdgesWidth()), k.edg[1] = 1.0f / float(s.EdgesHeight()), k.edg[2] = STEP, k.edg[3] = BESIDE;

        // A pass's first block is at 1: the last one's middle is at blocks + 0.5.
        const uint32_t x = s.width & 3, y = s.height & 3;
        constexpr float NONE = 1.0e9f;
        k.end[0] = x ? float(s.blocksAcross) : NONE, k.end[1] = y ? float(s.blocksDown) : NONE;
        k.most[0] = s.Corners(), k.most[1] = s.Lines(), k.most[2] = s.Corners() * CORNER_WORDS;
        k.most[3] = k.most[2] + s.Lines() * LINE_WORDS;

        // Bits 0 to 15: the edges at the right of a block's pixels, row by row; 16 to 31: those below them. Past the
        // picture's end nothing may be marked.
        k.rest[0] = x ? 0x0000FFFFu | 0x11110000u * ((1u << x) - 1u) : ~0u;
        k.rest[1] = y ? 0xFFFF0000u | ((1u << (4 * y)) - 1u) : ~0u;
        k.rest[2] = s.CellsAcross(), k.rest[3] = s.CellsDown();
        return k;
    }
}
