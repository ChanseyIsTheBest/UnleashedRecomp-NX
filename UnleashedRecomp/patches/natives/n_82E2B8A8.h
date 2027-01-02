// GUEST_NATIVE(82E2B8A8, "the light field asked for one object", " r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13 ")
// 1. Eight colours (ambient light from eight directions, xyz and a shadow value) at a position inside the stage's light field. r3 = the field: +0 its data, +8 colour mode,
//    +12 saturation, +16 gain, +20 eight default colours, +148 off, +152 eight amounts towards white, +280 the value from which the shadow is 1. Data: +4 loaded, +24 the whole
//    box (min, max by axis), +52 a tree of halves (axis or 3, child), +64 records of 25 bytes, +76 record numbers. r4 = out, r5 = position, f1 and f2 = factors, r7 = mode or 2,
//    r9 = 0 or where the cell's box goes. The leaf under the position, and the six points just outside its faces: each is the mean of the neighbour's cell and of this cell at
//    that point; then between each pair of faces, and the three axes together. A cell's value: its eight corner records, (byte / 256)^2, blended by z, y, x.
// 2. Every object whose light is made anew, some ten a frame and more; position inside; neighbours mostly exist.
// 3. Here, in the cell (82E2B780, twelve times), the blend (82E2B4A8) and the tree walk: decoding 96 records, 48 mode switches, memory one chain after the other.
// 4. Different: the seven leaves are found first (a neighbour's walk starts where it leaves the middle one's path) and their records asked for together; the middle cell is decoded
//    once and not six times and its blends shared; six colours' blends stay in registers; the 25th values of all twelve cells go side by side; two mode switches in all.
// 5. The twelve cells are independent; nothing is written before the end.
// 6. Counted: about 4,000 cycles against 13,000 (the waiting not counted).
// 7. Refuses nothing. 8. The 24 colour lanes are blended with denormals flushed and fused, the last value and everything after it in double rounded to single, without the flush.
//    Registers left otherwise: no caller reads any but r3 (82E1DB40, 8258D378, 82B85218 through 82E2BD60: read to their next calls and returns).
namespace n_82E2B8A8
{
    using namespace guest_native;

    constexpr float EDGE = 0x1.47ae14p-7f;   // 82009F28 (0.01): how far outside a face its point lies
    constexpr float HALF = 0.5f;             // 820CA998
    constexpr float THIRD = 0x1.555556p-2f;  // 8200E45C
    constexpr float BYTE = 0x1.010102p-8f;   // 82009EB8 (1 / 255)
    constexpr float LUMA[3] = { 0x1.3212d8p-2f, 0x1.2c56d6p-1f, 0x1.d49518p-4f }; // 8211D0C0
    constexpr u32 LEVELS = 24;               // of the middle walk that are remembered; deeper ones are walked again

    struct alignas(16) Box { float low[4], high[4]; }; // [3]: nothing
    struct Work
    {
        Box box[7];                          // 0: the leaf under the position, 1 to 6: the faces' neighbours (x low, x high, y, z)
        alignas(16) float point[7][4];
        alignas(16) float weight[7][4];      // where in its own cell each point lies, x y z
        alignas(16) float middle[4][4];      // [axis]: the faces' two points in the middle cell, on that axis only ([low], [high])
        const u8* record[7][8];
        u32 own[7];                          // the cell a face's point is taken from: its own number, or 0 when there is no neighbour
        alignas(16) float corner[8][24];     // the middle cell's records
        alignas(16) float face[7][24];       // the neighbours' values
        alignas(16) float colour[24];
        float last;
    };

    // What is in memory before is there after, and the other way round: nothing is moved over a switch of the rounding mode's flush bit.
    inline void Fence(void* p) { __asm__ __volatile__("" : : "r"(p) : "memory"); }

    struct Level { Box box; u32 at; i32 axis; float middle; bool less; };

    // Down from `at` to a leaf: which half the point lies in, by axis. `path` (or null) remembers the way.
    template<class M> inline u32 Walk(M m, u32 nodes, u32 at, Box& box, const float* point, Level* path, u32& count)
    {
        for (;;)
        {
            const i32 axis = i32(m.U32(at));
            if (u32(axis) >= 3)
                return at;
            const float middle = (box.low[axis] + box.high[axis]) * HALF;
            const bool less = point[axis] < middle;
            if (path && count < LEVELS)
            {
                Level& l = path[count++];
                l.box = box;
                l.at = at, l.axis = axis, l.middle = middle, l.less = less;
            }
            const u32 child = m.U32(at + 4);
            (less ? box.high : box.low)[axis] = middle;
            at = nodes + (child + !less) * 8;
        }
    }

    [[gnu::always_inline]] inline void Decode(const u8* p, float32x4_t (&v)[6])
    {
        const uint8x16_t a = vld1q_u8(p);
        const uint16x8_t h[3] = { vmovl_u8(vget_low_u8(a)), vmovl_high_u8(a), vmovl_u8(vld1_u8(p + 16)) };
#pragma GCC unroll 3
        for (u32 i = 0; i < 3; i++)
        {
            const float32x4_t x = vcvtq_n_f32_u32(vmovl_u16(vget_low_u16(h[i])), 8), y = vcvtq_n_f32_u32(vmovl_high_u16(h[i]), 8);
            v[i * 2] = vmulq_f32(x, x), v[i * 2 + 1] = vmulq_f32(y, y);
        }
    }

    template<int Lane> [[gnu::always_inline]] inline float32x4_t Mix(float32x4_t a, float32x4_t b, float32x4_t weight)
    {
        return vfmaq_laneq_f32(a, vsubq_f32(b, a), weight, Lane);
    }

    template<int Lane> [[gnu::always_inline]] inline void Mix6(float32x4_t (&a)[6], const float32x4_t (&b)[6], float32x4_t weight)
    {
#pragma GCC unroll 6
        for (u32 j = 0; j < 6; j++)
            a[j] = Mix<Lane>(a[j], b[j], weight);
    }

    // Two records blended by z.
    [[gnu::always_inline]] inline void Pair(const u8* const* record, float32x4_t t, float32x4_t (&v)[6])
    {
        float32x4_t b[6];
        Decode(record[0], v);
        Decode(record[1], b);
        Mix6<2>(v, b, t);
    }

    // The colour lanes, denormals flushed.
    [[gnu::noinline]] inline void Colours(Work& w)
    {
        for (u32 k = 1; k < 7; k++)
        {
            if (!w.own[k])
                continue;
            // Two records at a time: all of it stays in registers.
            const float32x4_t t = vld1q_f32(w.weight[k]);
            float32x4_t a[6], b[6], c[6];
            Pair(w.record[k], t, a);
            Pair(w.record[k] + 2, t, b);
            Mix6<1>(a, b, t);
            Pair(w.record[k] + 4, t, c);
            Pair(w.record[k] + 6, t, b);
            Mix6<1>(c, b, t);
            Mix6<0>(a, c, t);
#pragma GCC unroll 6
            for (u32 j = 0; j < 6; j++)
                vst1q_f32(w.face[k] + j * 4, a[j]);
        }

        for (u32 c = 0; c < 8; c++)
        {
            float32x4_t v[6];
            Decode(w.record[0][c], v);
#pragma GCC unroll 6
            for (u32 j = 0; j < 6; j++)
                vst1q_f32(w.corner[c] + j * 4, v[j]);
        }
        const float32x4_t at = vld1q_f32(w.weight[0]);
        const float32x4_t mx = vld1q_f32(w.middle[0]), my = vld1q_f32(w.middle[1]), mz = vld1q_f32(w.middle[2]);
        const float32x4_t constants = { HALF, THIRD, 0.0f, 0.0f };
        for (u32 j = 0; j < 24; j += 4)
        {
            const float32x4_t c0 = vld1q_f32(w.corner[0] + j), c1 = vld1q_f32(w.corner[1] + j), c2 = vld1q_f32(w.corner[2] + j), c3 = vld1q_f32(w.corner[3] + j);
            const float32x4_t c4 = vld1q_f32(w.corner[4] + j), c5 = vld1q_f32(w.corner[5] + j), c6 = vld1q_f32(w.corner[6] + j), c7 = vld1q_f32(w.corner[7] + j);
            // The middle cell at the six points: two share the blends by z and y, two those by z.
            const float32x4_t a = Mix<2>(c0, c1, at), b = Mix<2>(c2, c3, at), c = Mix<2>(c4, c5, at), d = Mix<2>(c6, c7, at);
            const float32x4_t ab = Mix<1>(a, b, at), cd = Mix<1>(c, d, at);
            const float32x4_t x0 = Mix<0>(ab, cd, mx), x1 = Mix<1>(ab, cd, mx);
            const float32x4_t y0 = Mix<0>(Mix<0>(a, b, my), Mix<0>(c, d, my), at), y1 = Mix<0>(Mix<1>(a, b, my), Mix<1>(c, d, my), at);
            const float32x4_t z0 = Mix<0>(Mix<1>(Mix<0>(c0, c1, mz), Mix<0>(c2, c3, mz), at), Mix<1>(Mix<0>(c4, c5, mz), Mix<0>(c6, c7, mz), at), at);
            const float32x4_t z1 = Mix<0>(Mix<1>(Mix<1>(c0, c1, mz), Mix<1>(c2, c3, mz), at), Mix<1>(Mix<1>(c4, c5, mz), Mix<1>(c6, c7, mz), at), at);
            // (Without a neighbour both halves of the mean are the middle cell.)
            const auto mean = [&](u32 k, float32x4_t v) { return Mix<0>(w.own[k] ? vld1q_f32(w.face[k] + j) : v, v, constants); };
            const float32x4_t x = Mix<0>(mean(1, x0), mean(2, x1), at), y = Mix<1>(mean(3, y0), mean(4, y1), at), z = Mix<2>(mean(5, z0), mean(6, z1), at);
            vst1q_f32(w.colour + j, Mix<1>(x, Mix<0>(z, y, constants), constants));
        }
    }

    // (1 - t) * a + t * b: the product and the difference to single, the sum fused in double and then to single.
    [[gnu::always_inline]] inline float32x4_t MixLast(float32x4_t a, float32x4_t b, float32x4_t t)
    {
        const float32x4_t bt = vmulq_f32(b, t), rest = vsubq_f32(vdupq_n_f32(1.0f), t);
        const float64x2_t low = vfmaq_f64(vcvt_f64_f32(vget_low_f32(bt)), vcvt_f64_f32(vget_low_f32(rest)), vcvt_f64_f32(vget_low_f32(a)));
        return vcvt_high_f32_f64(vcvt_f32_f64(low), vfmaq_f64(vcvt_high_f64_f32(bt), vcvt_high_f64_f32(rest), vcvt_high_f64_f32(a)));
    }

    // a * b + c as the game's fmadds.
    [[gnu::always_inline]] inline float32x4_t MulAdd(float32x4_t a, float32x4_t b, float32x4_t c)
    {
        const float64x2_t low = vfmaq_f64(vcvt_f64_f32(vget_low_f32(c)), vcvt_f64_f32(vget_low_f32(a)), vcvt_f64_f32(vget_low_f32(b)));
        return vcvt_high_f32_f64(vcvt_f32_f64(low), vfmaq_f64(vcvt_high_f64_f32(c), vcvt_high_f64_f32(a), vcvt_high_f64_f32(b)));
    }

    // The record's 25th value, twelve cells side by side: lanes 0 to 5 the faces' neighbours, 6 to 11 the middle cell at the same points.
    inline float Last(const Work& w)
    {
        alignas(16) float t[3][12];
        alignas(16) u8 byte[8][16];
        for (u32 k = 0; k < 6; k++)
        {
            const u32 axis = k >> 1, cell = w.own[k + 1];
            for (u32 a = 0; a < 3; a++)
            {
                const float middle = a == axis ? w.middle[a][k & 1] : w.weight[0][a];
                t[a][k + 6] = middle;
                t[a][k] = cell ? w.weight[cell][a] : middle;
            }
            for (u32 c = 0; c < 8; c++)
                byte[c][k] = w.record[cell][c][24];
        }
        for (u32 c = 0; c < 8; c++)
            memset(byte[c] + 6, w.record[0][c][24], 6);

        alignas(16) float e[12];
        for (u32 i = 0; i < 12; i += 4)
        {
            const float32x4_t x = vld1q_f32(t[0] + i), y = vld1q_f32(t[1] + i), z = vld1q_f32(t[2] + i);
            float32x4_t v[8];
            for (u32 c = 0; c < 8; c++)
                v[c] = vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vld1_u8(byte[c] + i))))), BYTE);
            const float32x4_t ab = MixLast(MixLast(v[0], v[1], z), MixLast(v[2], v[3], z), y);
            const float32x4_t cd = MixLast(MixLast(v[4], v[5], z), MixLast(v[6], v[7], z), y);
            vst1q_f32(e + i, MixLast(ab, cd, x));
        }
        const float32x4_t half = vdupq_n_f32(HALF);
        const float32x4_t f03 = MixLast(vld1q_f32(e), vld1q_f32(e + 6), half);
        const float32x2_t f45 = vget_low_f32(MixLast(vcombine_f32(vld1_f32(e + 4), vdup_n_f32(0.0f)), vcombine_f32(vld1_f32(e + 10), vdup_n_f32(0.0f)), half));
        const float32x4_t f4 = vcombine_f32(f45, f45);
        // x, y, z: between the two faces of each axis.
        const float32x4_t axis = MixLast(vuzp1q_f32(f03, f4), vuzp2q_f32(f03, f4), vld1q_f32(w.weight[0]));
        const float32x4_t zy = MixLast(vdupq_laneq_f32(axis, 2), vdupq_laneq_f32(axis, 1), half);
        return vgetq_lane_f32(MixLast(axis, zy, vdupq_n_f32(THIRD)), 0);
    }

    // To 0..1; a NaN and -0 stay as they are.
    [[gnu::always_inline]] inline float32x4_t Limit(float32x4_t v)
    {
        const float32x4_t one = vdupq_n_f32(1.0f);
        const uint32x4_t over = vcgtq_f32(v, one), under = vcltzq_f32(v);
        return vreinterpretq_f32_u32(vbicq_u32(vreinterpretq_u32_f32(vbslq_f32(over, one, v)), under));
    }

    template<class M> [[gnu::noinline]] inline bool Default(M m, PPCContext& ctx, u32 field, u32 out)
    {
        for (u32 i = 0; i < 128; i += 16)
            m.PutRaw128(out + i, m.Raw128(field + 20 + i));
        ctx.r3.u64 = 0;
        return true;
    }
}

template<class M> inline bool Native_82E2B8A8(M m, PPCContext& ctx)
{
    using namespace n_82E2B8A8;
    const u32 field = ctx.r3.u32, out = ctx.r4.u32, position = ctx.r5.u32, wanted = ctx.r7.u32, boxOut = ctx.r9.u32;
    const double factor1 = ctx.f1.f64, factor2 = ctx.f2.f64;
    const u32 data = m.U32(field);
    if (data == 0)
        return Default(m, ctx, field, out);
    if (!(m.U8(data + 4) & 2)) [[unlikely]]
    {
        GN_PATH("light field not known to be loaded");
        const u64 r1 = ctx.r1.u64;
        ctx.r1.u32 -= 1664 + 96;
        ctx.r3.u64 = data;
        GN_CALL(m, 82E06C40, ctx);
        ctx.r1.u64 = r1;
        if (ctx.r3.u8 == 0)
            return Default(m, ctx, field, out);
    }

    ctx.fpscr.disableFlushMode();
    Work w;
    Fence(&w);
    const float32x4_t p = m.V4(position);
    vst1q_f32(w.point[0], p);
    float (&point)[7][4] = w.point;
    const float edge[3][2] = { { m.F32(data + 24), m.F32(data + 28) }, { m.F32(data + 32), m.F32(data + 36) }, { m.F32(data + 40), m.F32(data + 44) } };
    bool outside = m.U8(field + 148) == 1;
    for (u32 a = 0; a < 3; a++)
        outside |= (edge[a][0] > point[0][a]) | (point[0][a] > edge[a][1]);
    if (outside)
        return Default(m, ctx, field, out);

    // The seven leaves. What a leaf leads to is asked for as soon as it is known.
    const u32 nodes = m.U32(data + 52), records = m.U32(data + 64), numbers = m.U32(data + 76);
    Level path[LEVELS];
    u32 depth = 0, none = 0;
    u32 first[7];
    const auto found = [&](u32 k, u32 leaf)
    {
        first[k] = numbers + m.U32(leaf + 4) * 4;
        m.Ahead(first[k]);
        m.Ahead(first[k] + 28);
    };
    Box& box = w.box[0];
    for (u32 a = 0; a < 3; a++)
        box.low[a] = edge[a][0], box.high[a] = edge[a][1];
    box.low[3] = 0.0f, box.high[3] = 1.0f;
    found(0, Walk(m, nodes, nodes, box, point[0], path, depth));
    w.own[0] = 0;
    for (u32 k = 1; k < 7; k++)
    {
        const u32 axis = (k - 1) >> 1, side = (k - 1) & 1;
        const float at = side ? box.high[axis] + EDGE : box.low[axis] - EDGE;
        vst1q_f32(point[k], p);
        point[k][axis] = at;
        w.middle[axis][side] = at;
        if ((edge[axis][0] > at) | (at > edge[axis][1]))
        {
            w.own[k] = 0;
            continue;
        }
        // The point differs on one axis only: down the middle one's path to the first half of that axis it is not in.
        w.own[k] = k;
        u32 l = 0;
        while (l < depth && (path[l].axis != i32(axis) || (at < path[l].middle) == path[l].less))
            l++;
        Box& b = w.box[k];
        if (l < depth)
        {
            b = path[l].box;
            found(k, Walk(m, nodes, path[l].at, b, point[k], nullptr, none));
        }
        else if (depth < LEVELS)
        {
            GN_PATH("a face's point in the middle cell");
            b = box;
            first[k] = first[0];
        }
        else
        {
            GN_PATH("a tree deeper than what is remembered");
            for (u32 a = 0; a < 3; a++)
                b.low[a] = edge[a][0], b.high[a] = edge[a][1];
            b.low[3] = 0.0f, b.high[3] = 1.0f;
            found(k, Walk(m, nodes, nodes, b, point[k], nullptr, none));
        }
    }
    for (u32 k = 0; k < 7; k++)
    {
        if (k && !w.own[k])
            continue;
        for (u32 c = 0; c < 8; c++)
        {
            const u32 record = records + m.U32(first[k] + c * 4) * 25;
            w.record[k][c] = m.At(record);
            m.Ahead(record);
            m.Ahead(record + 24);
        }
    }

    // Where the points lie in their cells.
    for (u32 k = 0; k < 7; k++)
    {
        if (k && !w.own[k])
            continue;
        const float32x4_t low = vld1q_f32(w.box[k].low);
        vst1q_f32(w.weight[k], vdivq_f32(vsubq_f32(vld1q_f32(point[k]), low), vsubq_f32(vld1q_f32(w.box[k].high), low)));
    }
    for (u32 a = 0; a < 3; a++)
    {
        const float size = box.high[a] - box.low[a];
        for (u32 side = 0; side < 2; side++)
            w.middle[a][side] = (w.middle[a][side] - box.low[a]) / size;
    }

    w.last = Last(w);
    Fence(&w);
    ctx.fpscr.enableFlushMode();
    Fence(&w);
    Colours(w);
    Fence(&w);
    ctx.fpscr.disableFlushMode();
    Fence(&w);

    // Saturation and gain, if the caller or the field asks for them.
    u32 mode = wanted;
    float saturation = 1.0f, gain = 1.0f;
    if (wanted != 2)
    {
        saturation = float(double(m.F32(field + 12)) * factor1);
        gain = float(double(m.F32(field + 16)) * factor2);
    }
    else if (mode = m.U32(field + 8); mode != 2)
        saturation = m.F32(field + 12), gain = m.F32(field + 16);

    float shadow = w.last;
    if (mode <= 1)
    {
        const float32x4_t zero = vdupq_n_f32(0.0f);
        for (u32 i = 0; i < 24; i += 12)
        {
            float32x4x3_t c = vld3q_f32(w.colour + i);
            for (u32 a = 0; a < 3; a++)
                c.val[a] = Limit(vmulq_n_f32(c.val[a], gain));
            float32x4_t grey;
            if (mode == 1)
            {
                grey = vbslq_f32(vcgtq_f32(c.val[0], c.val[1]), c.val[0], c.val[1]);
                grey = vbslq_f32(vcgtq_f32(grey, c.val[2]), grey, c.val[2]);
            }
            else
                grey = MulAdd(c.val[0], vdupq_n_f32(LUMA[0]), MulAdd(c.val[1], vdupq_n_f32(LUMA[1]), vmulq_n_f32(c.val[2], LUMA[2])));
            for (u32 a = 0; a < 3; a++)
                c.val[a] = Limit(MulAdd(vsubq_f32(c.val[a], grey), vdupq_n_f32(saturation), grey));
            vst3q_f32(w.colour + i, c);
        }
        shadow = vgetq_lane_f32(Limit(vmulq_n_f32(vsetq_lane_f32(shadow, zero, 0), gain)), 0);
    }

    // The shadow from its full value on is 1; each direction goes its amount towards white.
    const float full = m.F32(field + 280);
    shadow = shadow < full ? shadow * (full == 0.0f ? 0.0f : 1.0f / full) : 1.0f;
    static constexpr u8 FROM[8] = { 0, 12, 6, 18, 3, 15, 9, 21 }; // the directions' order differs: 1 and 4, 3 and 6 change places
    const float32x4_t one = vdupq_n_f32(1.0f);
    for (u32 i = 0; i < 8; i++)
    {
        const float* const c = w.colour + FROM[i];
        const float32x4_t v = vcombine_f32(vld1_f32(c), vld1_dup_f32(c + 2));
        const float32x4_t r = MulAdd(vsubq_f32(one, v), m.V4(field + 152 + i * 16), v);
        m.PutV4(out + i * 16, vsetq_lane_f32(shadow, r, 3));
    }
    if (boxOut)
        for (u32 a = 0; a < 3; a++)
            m.PutF32(boxOut + a * 8, box.low[a]), m.PutF32(boxOut + a * 8 + 4, box.high[a]);
    ctx.r3.u64 = 1;
    return true;
}
