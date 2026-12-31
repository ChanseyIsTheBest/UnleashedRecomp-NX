#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <vector>

// SwitchLeanShadowStreams (and SwitchLeanPrepassStreams, SwitchLeanSceneStreams): a mesh as a shadow map's draw needs it. The game keeps every attribute of a vertex together (40 to 104 bytes)
// and has a vertex several times where its texture coordinates or its normal differ; a shadow map reads the position alone (12 bytes; 20
// with bones). Here: of each vertex only the words that the shader reads, each different one once, in the order the indices ask for them,
// and the index list with the new numbers. The indices stay in their order, strips and their ends too, so the GPU makes the same triangles
// out of the same corners in the same order: the same picture to the last bit. No renderer in here (tools/deko3d/lean_streams_test.cpp).
namespace lean_streams
{
    constexpr uint32_t MAX_WORDS = 12;
    constexpr uint16_t STRIP_END = 0xFFFF;

    constexpr uint16_t Swap(uint16_t value) { return __builtin_bswap16(value); }
    constexpr uint32_t Swap(uint32_t value) { return __builtin_bswap32(value); }

    // Which words of a vertex to keep, as the game's memory has them (big endian), in their new order.
    struct Layout
    {
        uint32_t words = 0;
        uint8_t source[MAX_WORDS]{};

        bool Add(uint32_t offset, uint32_t bytes, uint32_t stride)
        {
            if (((offset | bytes | stride) & 3) != 0 || bytes == 0 || offset + bytes > stride || words + bytes / 4 > MAX_WORDS)
                return false;
            for (uint32_t i = 0; i < bytes; i += 4)
                source[words++] = uint8_t((offset + i) / 4);
            return true;
        }
    };

    struct Source
    {
        const uint32_t* vertices = nullptr; // the stream from its offset on
        uint64_t vertexBytes = 0;           // that may be read there
        uint32_t stride = 0;                // in bytes
        const uint16_t* indices = nullptr;  // from the draw's first index on
        uint32_t indexCount = 0;
        int32_t baseVertex = 0;
        bool strip = false;                 // else a list
    };

    struct Mesh
    {
        std::vector<uint32_t> vertices; // `layout.words` each, as the GPU reads them
        std::vector<uint16_t> indices;
        uint32_t vertexCount = 0;
        uint32_t gameVertexCount = 0;   // that the indices name: what became the ones above
    };

    // Kept between two calls, so that nothing is allocated for most meshes.
    struct Scratch
    {
        std::vector<uint32_t> numbers; // the new number + 1 of an old one
        std::vector<uint32_t> table;   // the new number + 1 of a vertex with this hash
    };

    // False: the mesh is not taken (an index outside the stream, a strip's end in a list, a layout or a stride that cannot be).
    inline bool Build(const Source& source, const Layout& layout, Mesh& mesh, Scratch& scratch)
    {
        mesh.vertices.clear();
        mesh.indices.clear();
        mesh.vertexCount = 0;
        mesh.gameVertexCount = 0;

        const uint32_t words = layout.words;
        if (source.vertices == nullptr || source.indices == nullptr || source.indexCount < 3 || words == 0 || words > MAX_WORDS ||
            source.stride == 0 || (source.stride & 3) != 0)
        {
            return false;
        }

        uint32_t lowest = STRIP_END, highest = 0;
        for (uint32_t i = 0; i < source.indexCount; i++)
        {
            const uint16_t index = Swap(source.indices[i]);
            if (index == STRIP_END)
            {
                if (!source.strip)
                    return false;
                continue;
            }
            lowest = std::min<uint32_t>(lowest, index);
            highest = std::max<uint32_t>(highest, index);
        }
        if (lowest > highest || int64_t(source.baseVertex) + lowest < 0 ||
            uint64_t(int64_t(source.baseVertex) + highest + 1) * source.stride > source.vertexBytes)
        {
            return false;
        }
        for (uint32_t w = 0; w < words; w++)
        {
            if ((uint32_t(layout.source[w]) + 1) * 4 > source.stride)
                return false;
        }

        const uint32_t range = highest - lowest + 1;
        const uint32_t tableSize = std::bit_ceil(std::max(16u, std::min(range, source.indexCount) * 2));
        scratch.numbers.assign(range, 0);
        scratch.table.assign(tableSize, 0);
        mesh.indices.resize(source.indexCount);
        mesh.vertices.reserve(size_t(std::min(range, source.indexCount)) * words);

        const uint32_t* const first = source.vertices + (int64_t(source.baseVertex) + lowest) * (source.stride / 4);
        for (uint32_t i = 0; i < source.indexCount; i++)
        {
            const uint16_t index = Swap(source.indices[i]);
            if (index == STRIP_END)
            {
                mesh.indices[i] = STRIP_END;
                continue;
            }

            uint32_t& number = scratch.numbers[index - lowest];
            if (number == 0)
            {
                const uint32_t* const vertex = first + size_t(index - lowest) * (source.stride / 4);
                uint32_t value[MAX_WORDS];
                uint64_t hash = 0;
                for (uint32_t w = 0; w < words; w++)
                {
                    value[w] = Swap(vertex[layout.source[w]]);
                    hash = (std::rotl(hash, 23) ^ value[w]) * 0x9E3779B97F4A7C15ull;
                }

                uint32_t slot = uint32_t(hash >> 32) & (tableSize - 1);
                while (scratch.table[slot] != 0 &&
                    memcmp(mesh.vertices.data() + size_t(scratch.table[slot] - 1) * words, value, words * sizeof(uint32_t)) != 0)
                {
                    slot = (slot + 1) & (tableSize - 1);
                }
                if (scratch.table[slot] == 0)
                {
                    mesh.vertices.insert(mesh.vertices.end(), value, value + words);
                    scratch.table[slot] = ++mesh.vertexCount;
                }
                number = scratch.table[slot];
                mesh.gameVertexCount++;
            }
            mesh.indices[i] = uint16_t(number - 1);
        }
        return true;
    }
}
