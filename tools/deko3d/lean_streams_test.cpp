// Checks UnleashedRecomp/gpu/lean_streams.h on made-up meshes: every index of the new mesh must fetch the same words as the old one did,
// strips must end at the same places, no vertex may be there twice or unused, and what cannot be taken must be refused.
//     clang++ -std=c++23 -O1 -fsanitize=undefined -fsanitize-trap=undefined -I UnleashedRecomp/gpu tools/deko3d/lean_streams_test.cpp -o t && ./t
#include "lean_streams.h"

#include <cstdio>
#include <random>
#include <set>

int main()
{
    std::mt19937 random(1);
    lean_streams::Scratch scratch;
    lean_streams::Mesh mesh;
    uint64_t wrong = 0, taken = 0, refused = 0;

    for (uint32_t round = 0; round < 20000; round++)
    {
        const uint32_t strideWords = 3 + random() % 24, count = 1 + random() % (random() % 50 ? 300 : 65535);
        const uint32_t kinds = 1 + random() % count, base = random() % 4 ? 0 : random() % 40;
        std::vector<uint32_t> vertices((base + count) * strideWords);
        for (auto& word : vertices)
            word = random() % 3 ? random() % kinds : 0x80000000u * (random() % 2); // many equal ones; 0.0 and -0.0 are two
        lean_streams::Layout layout;
        std::set<uint32_t> used;
        while (layout.words == 0 || (random() % 2 && layout.words + 4 <= lean_streams::MAX_WORDS))
        {
            const uint32_t words = 1 + random() % std::min(4u, strideWords);
            if (!layout.Add(random() % (strideWords - words + 1) * 4, words * 4, strideWords * 4))
                return 2;
        }

        const bool strip = random() % 3 != 0, badEnd = !strip && random() % 40 == 0, outside = random() % 40 == 0;
        std::vector<uint16_t> indices(3 + random() % 900);
        for (auto& index : indices)
            index = strip && random() % 6 == 0 ? 0xFFFF : random() % std::min(count, 65535u);
        if (badEnd)
            indices[random() % indices.size()] = 0xFFFF;
        if (outside)
            indices[random() % indices.size()] = uint16_t(std::min(count, 65534u));
        const bool reallyOutside = outside && count < 65535;
        bool any = false;
        for (auto& index : indices)
        {
            any |= index != 0xFFFF;
            index = lean_streams::Swap(index);
        }

        const lean_streams::Source source{ vertices.data(), vertices.size() * 4, strideWords * 4, indices.data(), uint32_t(indices.size()),
            int32_t(base), strip };
        const bool ok = lean_streams::Build(source, layout, mesh, scratch);
        if (ok != (any && !badEnd && !reallyOutside))
        {
            wrong++;
            continue;
        }
        if (!ok)
        {
            refused++;
            continue;
        }

        taken++;
        std::set<std::vector<uint32_t>> different;
        std::set<uint16_t> named;
        std::vector<bool> seen(mesh.vertexCount);
        uint32_t next = 0;
        bool good = mesh.indices.size() == indices.size() && mesh.vertices.size() == size_t(mesh.vertexCount) * layout.words;
        for (size_t i = 0; good && i < indices.size(); i++)
        {
            const uint16_t index = lean_streams::Swap(indices[i]);
            good = (index == 0xFFFF) == (mesh.indices[i] == 0xFFFF);
            if (!good || index == 0xFFFF)
                continue;
            named.insert(index);
            good = mesh.indices[i] < mesh.vertexCount && mesh.indices[i] <= next; // the order of first use
            next += good && mesh.indices[i] == next;
            for (uint32_t w = 0; good && w < layout.words; w++)
                good = mesh.vertices[size_t(mesh.indices[i]) * layout.words + w] ==
                    lean_streams::Swap(vertices[(size_t(base) + index) * strideWords + layout.source[w]]);
            if (good)
                seen[mesh.indices[i]] = true;
        }
        for (uint32_t v = 0; good && v < mesh.vertexCount; v++)
            good = seen[v] && different.insert({ mesh.vertices.begin() + v * layout.words, mesh.vertices.begin() + (v + 1) * layout.words }).second;
        wrong += !good || named.size() != mesh.gameVertexCount;
    }

    printf("%llu meshes the same, %llu refused as they must be, %llu wrong\n", (unsigned long long)taken, (unsigned long long)refused, (unsigned long long)wrong);
    return wrong != 0;
}
