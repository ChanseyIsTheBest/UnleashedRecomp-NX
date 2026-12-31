#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

// SwitchSkipUnseenShadowDraws, SwitchSkipUnseenSceneDraws: whether every vertex of a draw lies outside the same plane of the view, from a box
// round the mesh and the matrices that the draw's vertex shader reads. Such a draw has no triangle left after clipping: without it the
// picture is the same to the last bit. This port's own. No renderer in here (tools/deko3d/draw_bounds_test.cpp).
//
// A vertex: q = P * (V * (W * p)), its x and y moved by a half pixel of q.w; with bones p is first the sum over its weights of bone * p
// (tools/deko3d/draw_bounds.py finds the shaders that do just that, in their compiled code). What is drawn has -w <= x <= w, -w <= y <= w,
// 0 <= z <= w at each of its points, each point is a mean of its triangle's three corners, and so is a vertex with bones of the places its
// bones would put it (weights of 0 and more that add up to 1). x + w and the like are sums of the coordinates: where they are below 0 at all
// corners of the box, for all bones, they are below 0 at every point of the mesh, w below 0 or not. A reversed depth, w - z, swaps two
// of the planes and is the same test.
//
// Credits: renut-ultimate (GPL-3.0) has the same idea for one game, without bones: pgr3_gpu_view_cull, from pgr3-nx. It is off there: the
// look at 1,700 draws a frame cost the render thread 1.6 ms, mostly for memory that was not in its cache, for 0.4 ms of the GPU. Hence the
// guess at the next box in draw_bounds.inl; and here two draws in five are outside, which the render thread then need not record.
//
// Roundings: the sum of the sizes of all products that go into a coordinate is carried along with it (S below). In single precision each
// operation is off by at most 2^-24 of what it adds up, so the shader's q (some 40 operations deep) and the sums here (some 35) are
// within 75 of these roundings of the exact value; a plane counts only when the box is outside by ROUNDINGS of them. A not-a-number or an
// infinity anywhere makes the comparison false, and the draw is drawn.
namespace draw_bounds
{
    constexpr float ROUNDINGS = 128.0f;
    constexpr float MARGIN = ROUNDINGS / 16777216.0f;

    constexpr uint32_t PALETTE = 28;       // the first bone's first register, three rows each
    constexpr uint32_t PALETTE_BONES = 76; // the shaders read registers up to 255
    constexpr uint16_t STRIP_END = 0xFFFF;
    constexpr uint32_t NONE = UINT32_MAX;

    typedef float V4 __attribute__((vector_size(16)));
    typedef int32_t I4 __attribute__((vector_size(16)));

    inline V4 Load(const float* from)
    {
        V4 v;
        memcpy(&v, from, sizeof(v));
        return v;
    }

    inline V4 Abs(V4 v) { return V4(I4(v) & 0x7FFFFFFF); }

    // Not-a-numbers stay.
    inline V4 Max(V4 a, V4 b)
    {
#if defined(__aarch64__)
        return V4(vmaxq_f32(float32x4_t(a), float32x4_t(b)));
#else
        const I4 second = I4(a <= b);
        return V4((I4(a) & ~second) | (I4(b) & second)) + 0.0f * (a + b);
#endif
    }

    // One bit for each lane that is set.
    inline uint32_t Lanes(I4 set)
    {
#if defined(__aarch64__)
        const uint32x4_t bits = { 1, 2, 4, 8 };
        return vaddvq_u32(vandq_u32(uint32x4_t(set), bits));
#else
        return uint32_t((set[0] & 1) | (set[1] & 2) | (set[2] & 4) | (set[3] & 8));
#endif
    }

    // A linear map to clip space: the image of each axis and of the origin, and the same with every term's size.
    struct Map
    {
        V4 column[4];
        V4 size[4];

        // This map after `rows` (three of four numbers; the fourth row is 0 0 0 1).
        Map AfterRows(const float* rows) const
        {
            Map map;
            const V4 row[3] = { Load(rows), Load(rows + 4), Load(rows + 8) };
            const V4 large[3] = { Abs(row[0]), Abs(row[1]), Abs(row[2]) };
            for (uint32_t i = 0; i < 4; i++)
            {
                map.column[i] = column[0] * row[0][i] + column[1] * row[1][i] + column[2] * row[2][i];
                map.size[i] = size[0] * large[0][i] + size[1] * large[1][i] + size[2] * large[2][i];
            }
            map.column[3] += column[3];
            map.size[3] += size[3];
            return map;
        }

        // This map after a matrix of four columns, as the shaders' constants have it.
        Map AfterColumns(const float* columns) const
        {
            Map map;
            for (uint32_t i = 0; i < 4; i++)
            {
                const V4 from = Load(columns + i * 4), large = Abs(from);
                map.column[i] = column[0] * from[0] + column[1] * from[1] + column[2] * from[2] + column[3] * from[3];
                map.size[i] = size[0] * large[0] + size[1] * large[1] + size[2] * large[2] + size[3] * large[3];
            }
            return map;
        }
    };

    // From the world to clip space. `constants`: the vertex shader's from c0 on.
    inline Map View(const float* constants, float halfPixelX, float halfPixelY)
    {
        Map projection;
        for (uint32_t i = 0; i < 4; i++)
        {
            V4 v = Load(constants + i * 4), s = Abs(v);
            v[0] += halfPixelX * v[3];
            v[1] += halfPixelY * v[3];
            s[0] += std::fabs(halfPixelX) * s[3];
            s[1] += std::fabs(halfPixelY) * s[3];
            projection.column[i] = v;
            projection.size[i] = s;
        }
        return projection.AfterColumns(constants + 4 * 4);
    }

    // ---- The same test for the game's thread (gpu/unseen_walk.inl), which looks at a mesh several times a frame and must do it for next to
    // nothing: the box is taken to the world once, for as long as the matrix stays, and then only meets the planes. It stays turned as the
    // mesh is. (A box along the world's axes round it, as this had at first, lets far more through where the light or the camera looks across
    // those axes: 230 to 330 draws a frame at night.) With bones it is one box round those of all bones, in the instance's own axes: it says
    // "outside" for fewer draws than the test above, never for one that is inside. The sizes of all products are carried along as there, the
    // operations are fewer (an axis: one product, three with the plane, five sums), and ROUNDINGS holds for both.
    inline V4 LoadSwapped(const void* from)
    {
#if defined(__aarch64__)
        return V4(vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(static_cast<const uint8_t*>(from)))));
#else
        uint32_t words[4];
        memcpy(words, from, sizeof(words));
        for (uint32_t& word : words)
            word = __builtin_bswap32(word);
        V4 v;
        memcpy(&v, words, sizeof(v));
        return v;
#endif
    }

    // Lanes 0 to 2.
    struct WorldBox
    {
        V4 centre, extent, size;
    };

    // The same, turned: the images of the box's three half axes.
    struct TurnedBox
    {
        V4 centre, axis[3], size;
    };

    // What moves a point: x, y and z times a row each, and the fourth row. The rows' last lanes are not looked at.
    struct Placing
    {
        V4 rows[4];

        static Placing FromGuest(const void* matrix)
        {
            const auto* const bytes = static_cast<const uint8_t*>(matrix);
            return { { LoadSwapped(bytes), LoadSwapped(bytes + 16), LoadSwapped(bytes + 32), LoadSwapped(bytes + 48) } };
        }

        // The last column is 0 0 0 1: what the shader makes of the point has a w of 1, as WorldBox takes for granted.
        bool Affine() const { return rows[0][3] == 0.0f && rows[1][3] == 0.0f && rows[2][3] == 0.0f && rows[3][3] == 1.0f; }

        WorldBox Of(V4 centre, V4 extent, V4 size) const
        {
            const V4 a = Abs(rows[0]), b = Abs(rows[1]), c = Abs(rows[2]);
            return {
                rows[0] * centre[0] + rows[1] * centre[1] + rows[2] * centre[2] + rows[3],
                a * extent[0] + b * extent[1] + c * extent[2],
                a * size[0] + b * size[1] + c * size[2] + Abs(rows[3]),
            };
        }

        WorldBox Of(const WorldBox& box) const { return Of(box.centre, box.extent, box.size); }

        WorldBox Of(const float (&centre)[3], const float (&extent)[3]) const
        {
            const V4 c = { centre[0], centre[1], centre[2], 0.0f }, e = { extent[0], extent[1], extent[2], 0.0f };
            return Of(c, e, Abs(c) + e);
        }

        TurnedBox Turned(const WorldBox& box) const
        {
            const WorldBox along = Of(box);
            TurnedBox turned{ along.centre, {}, along.size };
            Axes(box.extent, turned.axis);
            return turned;
        }

        void Axes(V4 extent, V4 (&axis)[3]) const
        {
            for (uint32_t k = 0; k < 3; k++)
                axis[k] = rows[k] * extent[k];
        }
    };

    // A box round several.
    struct BoxUnion
    {
        V4 least{}, most{}, size{}; // the first two negated and as it is: both grow
        bool any = false;

        // `moves` as in Part: else only the sizes count.
        void Add(const WorldBox& box, bool moves)
        {
            size = Max(size, box.size);
            if (!moves)
                return;
            const V4 down = box.extent - box.centre, up = box.centre + box.extent;
            least = any ? Max(least, down) : down;
            most = any ? Max(most, up) : up;
            any = true;
        }

        WorldBox Whole() const { return { (most - least) * 0.5f, (most + least) * 0.5f, size }; }
    };

    // The view's planes for boxes in the world (a Map with its sums made ready): below and above as in Reach.
    struct Planes
    {
        V4 below[4], above[4], size[4];

        explicit Planes(const Map& map)
        {
            constexpr I4 NO_Z = { -1, -1, 0, -1 };
            for (uint32_t i = 0; i < 4; i++)
            {
                const V4 v = map.column[i], w = { v[3], v[3], v[3], v[3] };
                const float s = map.size[i][3];
                below[i] = w - v;
                above[i] = V4(I4(w) & NO_Z) + v;
                size[i] = map.size[i] + V4{ s, s, s, s };
            }
        }
        Planes() = default;

        // How far a point lies to the inner side of each.
        struct Place
        {
            V4 down, up;

            // On that of all: then no box round it is outside of any. (A not-a-number says so, too: drawn.)
            bool Inside() const { return (Lanes(I4(down < 0.0f)) | Lanes(I4(up < 0.0f))) == 0; }
        };

        Place Of(V4 point) const
        {
            return { below[3] + below[0] * point[0] + below[1] * point[1] + below[2] * point[2],
                above[3] + above[0] * point[0] + above[1] * point[1] + above[2] * point[2] };
        }

        // As draw_bounds::Outside: the planes that all of the box is outside of. `place`: its centre's.
        uint32_t Outside(Place place, const V4 (&axis)[3], V4 sizeOf) const
        {
            for (uint32_t k = 0; k < 3; k++)
            {
                place.down += Abs(below[0] * axis[k][0] + below[1] * axis[k][1] + below[2] * axis[k][2]);
                place.up += Abs(above[0] * axis[k][0] + above[1] * axis[k][1] + above[2] * axis[k][2]);
            }
            const V4 margin = (size[3] + size[0] * sizeOf[0] + size[1] * sizeOf[1] + size[2] * sizeOf[2]) * -MARGIN - 1e-30f;
            return Lanes(I4(place.down < margin)) | Lanes(I4(place.up < margin)) << 4;
        }
    };

    // How far a box reaches to the inner side of eight planes at most, and the sizes of the terms of that. Below: w - x, w - y, w - z and
    // nothing; above: w + x, w + y, z and 2 w.
    struct Reach
    {
        V4 below, above, size;
    };

    struct Box
    {
        float centre[3], extent[3]; // rounded so that the box holds every vertex
    };

    inline Reach ReachOf(const Map& map, const Box& box)
    {
        constexpr I4 NO_Z = { -1, -1, 0, -1 };
        const auto below = [](V4 v) { return V4{ v[3], v[3], v[3], v[3] } - v; };
        const auto above = [&](V4 v) { return V4(I4(V4{ v[3], v[3], v[3], v[3] }) & NO_Z) + v; };

        Reach reach{ below(map.column[3]), above(map.column[3]), map.size[3] };
        for (uint32_t i = 0; i < 3; i++)
        {
            const V4 down = below(map.column[i]), up = above(map.column[i]);
            reach.below += down * box.centre[i] + Abs(down) * box.extent[i];
            reach.above += up * box.centre[i] + Abs(up) * box.extent[i];
            reach.size += map.size[i] * (std::fabs(box.centre[i]) + box.extent[i]);
        }
        reach.size += V4{ reach.size[3], reach.size[3], reach.size[3], reach.size[3] };
        return reach;
    }

    // The part of a mesh that one bone moves (the whole mesh, without bones).
    struct Part
    {
        Box box;
        uint32_t bone = 0;
        bool moves = true; // else only by what a weight of 1 - 1 can be rounded to
    };

    // The planes that every vertex is outside of: bits 0 to 3 below, 4 to 7 above (Reach). 0: the draw has to be drawn.
    constexpr uint32_t DEPTH_PLANES = 0x44;

    inline uint32_t Outside(const Map& view, const float* constants, const Part* parts, uint32_t count, bool bones)
    {
        const Map object = view.AfterColumns(constants + 8 * 4);
        Reach most{};
        bool first = true;
        for (const Part* at = parts; at != parts + count; at++)
        {
            const Part& part = *at;
            Reach reach = ReachOf(bones ? object.AfterRows(constants + (PALETTE + part.bone * 3) * 4) : object, part.box);
            if (!part.moves)
            {
                // (Such parts come last.)
                most.size = Max(most.size, reach.size);
                continue;
            }
            most.below = first ? reach.below : Max(most.below, reach.below);
            most.above = first ? reach.above : Max(most.above, reach.above);
            most.size = first ? reach.size : Max(most.size, reach.size);
            first = false;
            if ((Lanes(I4(most.below < 0.0f)) | Lanes(I4(most.above < 0.0f))) == 0)
                return 0;
        }

        const V4 margin = most.size * -MARGIN - 1e-30f; // (What a tiny number flushed to 0 can be off by.)
        return first ? 0 : Lanes(I4(most.below < margin)) | Lanes(I4(most.above < margin)) << 4;
    }

    // ---- The check: what the GPU wrote for a counter, before and after a draw (the counter goes up only).
    struct Report
    {
        uint64_t value = NOT_WRITTEN, time = NOT_WRITTEN;

        static constexpr uint64_t NOT_WRITTEN = UINT64_MAX; // put there before the draw is recorded
    };

    enum class Reading : uint8_t
    {
        COUNTED,
        MISSING, // one of the two has not been written
        EARLIER, // the later one is older than the earlier one: it is of a frame before this one
        BACK     // both are of this frame, and the counter went back between them
    };

    inline Reading ReadingOf(const Report& before, const Report& after)
    {
        if (before.value == Report::NOT_WRITTEN || after.value == Report::NOT_WRITTEN || before.time == Report::NOT_WRITTEN || after.time == Report::NOT_WRITTEN)
            return Reading::MISSING;
        if (after.time < before.time)
            return Reading::EARLIER;
        return after.value < before.value ? Reading::BACK : Reading::COUNTED;
    }

    // ---- The boxes, from the game's own copy of the buffers (big endian).
    struct Source
    {
        const uint32_t* vertices = nullptr; // the stream from its offset on
        uint64_t vertexBytes = 0;           // that may be read there
        uint32_t stride = 0;                // in bytes, as the next three
        uint32_t position = NONE;           // three floats
        uint32_t bones = NONE;              // four bytes, with `weights`
        uint32_t weights = NONE;            // four bytes, 255: 1. The fourth bone has what the first three leave.
        const uint16_t* indices = nullptr;  // from the draw's first index on
        uint32_t indexCount = 0;
        int32_t baseVertex = 0;
        bool strip = false;                 // else a list
    };

    inline uint32_t Swap(uint32_t value) { return __builtin_bswap32(value); }
    inline uint16_t Swap(uint16_t value) { return __builtin_bswap16(value); }

    // Why a mesh has no box.
    enum Refusal : uint8_t
    {
        TAKEN,    // it has one
        TYPE,     // a position, bones or weights of another type, of another stream, twice, or none where the shader reads some (the caller's)
        LAYOUT,   // no stride, one that is not in words, an element outside of it; for the caller also indices of 32 bits
        RANGE,    // the draw asks for more indices than there are (the caller's), or for none
        LIST_END, // a strip's end in a list
        OUTSIDE,  // an index outside the stream
        NUMBER,   // an infinity or a not-a-number for a position
        BONE,     // a weight on a bone that the shaders cannot read
        WEIGHT,   // first three weights of more than 1 together: the fourth is below 0
        REFUSALS
    };

    // `vertices`: from the lowest to the highest index, 0 when the indices were not looked at.
    //
    // A bone past the palette without a weight is no refusal: the game's models have 255 in each place that a vertex does not use (nearly all
    // of them have such places). The shaders clamp the register to c255 and take 0 for the row instead of it (draw_bounds.py runs their code
    // with such bones), so nothing is added, also not by a fourth weight of 1 - 1, which may be a rounding off 0.
    inline Refusal Build(const Source& source, std::vector<Part>& parts, std::vector<uint8_t>& seen, uint32_t& vertices)
    {
        parts.clear();
        vertices = 0;
        const bool skinned = source.bones != NONE;
        const auto fits = [&](uint32_t offset, uint32_t bytes) { return (offset & 3) == 0 && offset <= source.stride && bytes <= source.stride - offset; };
        if (source.vertices == nullptr || source.indices == nullptr || source.indexCount < 3)
            return RANGE;
        if (source.stride == 0 || (source.stride & 3) != 0 || !fits(source.position, 12) || (skinned && (!fits(source.bones, 4) || !fits(source.weights, 4))))
            return LAYOUT;

        uint32_t lowest = STRIP_END, highest = 0;
        for (uint32_t i = 0; i < source.indexCount; i++)
        {
            const uint16_t index = Swap(source.indices[i]);
            if (index == STRIP_END)
            {
                if (!source.strip)
                    return LIST_END;
                continue;
            }
            lowest = std::min<uint32_t>(lowest, index);
            highest = std::max<uint32_t>(highest, index);
        }
        if (lowest > highest)
            return RANGE;
        vertices = highest - lowest + 1;
        if (int64_t(source.baseVertex) + lowest < 0 || uint64_t(int64_t(source.baseVertex) + highest + 1) * source.stride > source.vertexBytes)
            return OUTSIDE;

        struct Bounds
        {
            float least[3], most[3];
            bool used;
        };
        Bounds bounds[2][PALETTE_BONES]{}; // moved by the bone, and only told so with a weight of 0
        const auto extend = [&bounds](uint32_t bone, const float (&position)[3], bool moves)
        {
            Bounds& b = bounds[moves ? 0 : 1][bone];
            for (uint32_t k = 0; k < 3; k++)
            {
                b.least[k] = b.used ? std::min(b.least[k], position[k]) : position[k];
                b.most[k] = b.used ? std::max(b.most[k], position[k]) : position[k];
            }
            b.used = true;
        };

        seen.assign(highest - lowest + 1, 0);
        const uint32_t* const first = source.vertices + (int64_t(source.baseVertex) + lowest) * (source.stride / 4);
        for (uint32_t i = 0; i < source.indexCount; i++)
        {
            const uint16_t index = Swap(source.indices[i]);
            if (index == STRIP_END || std::exchange(seen[index - lowest], uint8_t(1)) != 0)
                continue;

            const uint32_t* const vertex = first + size_t(index - lowest) * (source.stride / 4);
            float position[3];
            for (uint32_t k = 0; k < 3; k++)
            {
                const uint32_t word = Swap(vertex[source.position / 4 + k]);
                if ((word & 0x7F800000) == 0x7F800000)
                    return NUMBER;
                memcpy(&position[k], &word, sizeof(word));
            }

            if (!skinned)
            {
                extend(0, position, true);
                continue;
            }

            const uint32_t boneWord = Swap(vertex[source.bones / 4]), weightWord = Swap(vertex[source.weights / 4]);
            int32_t left = 255;
            for (uint32_t k = 0; k < 4; k++)
            {
                const uint32_t bone = boneWord >> (k * 8) & 0xFF;
                const int32_t weight = k < 3 ? int32_t(weightWord >> (k * 8) & 0xFF) : left;
                left -= weight;
                if (weight < 0)
                    return WEIGHT;
                if (bone >= PALETTE_BONES)
                {
                    if (weight != 0)
                        return BONE;
                }
                else if (weight != 0 || k == 3)
                    extend(bone, position, weight != 0);
            }
        }

        for (const bool moves : { true, false })
        {
            for (uint32_t bone = 0; bone < PALETTE_BONES; bone++)
            {
                const Bounds& b = bounds[moves ? 0 : 1][bone];
                if (!b.used)
                    continue;

                Part& part = parts.emplace_back();
                part.bone = bone;
                part.moves = moves;
                for (uint32_t k = 0; k < 3; k++)
                {
                    const double centre = (double(b.least[k]) + double(b.most[k])) * 0.5;
                    part.box.centre[k] = float(centre);
                    const double extent = std::max(double(b.most[k]) - double(part.box.centre[k]), double(part.box.centre[k]) - double(b.least[k]));
                    part.box.extent[k] = std::nextafter(float(extent), HUGE_VALF);
                }
            }
        }
        return TAKEN;
    }
}
