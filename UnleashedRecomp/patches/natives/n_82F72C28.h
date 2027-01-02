// GUEST_NATIVE(82F72C28, "a ray through Havok's sweep and prune", " r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13 ")
// 1. hkp3AxisSweep::castRay: r3 = the sweep (+64 offset, +96 scale, +160 boxes, +164 how many, +172 three sorted lists of edges: value and box, 16 bits each; +220 the rounding
//    added to
//    a cell), r4 = the rays (+0 the one start, +16 how many, +20 and +24 the ends, +28 lists of edges cut out before), r5 = a collector a ray, r6 bytes apart. A box: the places
//    of its edges in the lists, min y, min z, max y, max z, min x, max x, and its handle (the lowest bit: a marker). Told (second virtual function, which answers with how far
//    along the ray is still wanted): each box around the start, in order, then each box the ray enters, in the order it gets there.
// 2. Some rays a frame, one end each, no lists cut out.
// 3. Flat: a third turns bits for every edge between the start and the nearer end of each list, a sixth looks through all boxes, half goes along the ray, 290 instructions
//    an edge, much of it through the stack.
// 4. Different: the start's place in each list is found by halving, and sixteen boxes at a time compare their edges' places with it; no list is walked. Along the ray the three
//    distances
//    stay numbers of their own, and the next axis comes from two compares.
// 5. The boxes are independent until they are told; the steps along the ray are a chain.
// 6. Counted: 3 cycles a box for the start against 17, and by estimate some 45 a step against 150.
// 7. Refuses nothing. Lists cut out before hold only some of the boxes: there, and where the walk is shorter, the edges are walked as in the original.
// 8. The bytes of the boxes are left as the original leaves them, in memory that is given back at the end. Distances: products and sums rounded one by one with denormals
//    flushed, the first
//    three fused and not flushed. Differs only if a distance along the ray were a denormal, which 16-bit cells cannot make.
//    Registers: it returns nothing and is called through the table of functions only, so nobody reads any.
namespace n_82F72C28
{
    using namespace guest_native;

    constexpr u32 FRAME = 544;
    constexpr float FAR_AWAY = 2.0f; // past the ray's end
    constexpr u32 INSIDE = 0x77, WORLD = 0x88;

    // The first edge beyond the value; the last one of a list always is.
    template<class M> [[gnu::always_inline]] inline u32 Beyond(M m, u32 edges, u32 size, u32 value)
    {
        u32 at = 1;
        for (u32 n = size - 2; i32(n) > 0;)
        {
            const u32 half = (n + 1) >> 1;
            at = m.U16(edges + 4 * (at + half - 1)) <= value ? at + half : at;
            n -= half;
        }
        return at;
    }

    // Sixteen boxes: 0x11, 0x22 and 0x44 for lying around the place in x, y and z.
    [[gnu::always_inline]] inline uint8x16_t Around(const u8* boxes, uint16x8_t yz, uint16x8_t x)
    {
        struct Four { uint16x8_t yz, x; };
        const auto four = [yz, x](const u8* at) [[gnu::always_inline]]
        {
            const uint32x4x4_t v = vld4q_u32(reinterpret_cast<const u32*>(at));
            const auto below = [](uint16x8_t place, uint32x4_t v) [[gnu::always_inline]] { return vcgtq_u16(place, vreinterpretq_u16_u8(vrev16q_u8(vreinterpretq_u8_u32(v)))); };
            return Four{ veorq_u16(below(yz, v.val[0]), below(yz, v.val[1])), below(x, v.val[2]) };
        };
        const Four a = four(boxes), b = four(boxes + 64), c = four(boxes + 128), d = four(boxes + 192);
        const auto bytes = [](uint16x8_t u, uint16x8_t v) { return vuzp1q_u8(vreinterpretq_u8_u16(u), vreinterpretq_u8_u16(v)); };
        const uint8x16_t inY = bytes(vuzp1q_u16(a.yz, b.yz), vuzp1q_u16(c.yz, d.yz)), inZ = bytes(vuzp2q_u16(a.yz, b.yz), vuzp2q_u16(c.yz, d.yz));
        const uint8x16_t inX = bytes(veorq_u16(vuzp1q_u16(a.x, b.x), vuzp2q_u16(a.x, b.x)), veorq_u16(vuzp1q_u16(c.x, d.x), vuzp2q_u16(c.x, d.x)));
        return vorrq_u8(vorrq_u8(vandq_u8(inX, vdupq_n_u8(0x11)), vandq_u8(inY, vdupq_n_u8(0x22))), vandq_u8(inZ, vdupq_n_u8(0x44)));
    }

    struct Allocator
    {
        u32 slot;

        template<class M> u32 Take(M m, PPCContext& ctx, u32 size) const
        {
            const u32 from = m.U32(slot), at = m.U32(from + 32);
            if (at + size <= m.U32(from + 44)) [[likely]]
            {
                m.Put32(from + 32, at + size);
                return at;
            }
            GN_PATH("the thread's memory is used up");
            ctx.r3.u64 = from;
            ctx.r4.u64 = size;
            GN_INDIRECT(m, m.U32(m.U32(from) + 20), ctx);
            return ctx.r3.u32;
        }
        template<class M> void Give(M m, PPCContext& ctx, u32 at) const
        {
            const u32 to = m.U32(slot), first = m.U32(to + 40);
            m.Put32(to + 32, at);
            if (at != first) [[likely]]
                return;
            GN_PATH("the first of a block given back");
            ctx.r3.u64 = to;
            ctx.r4.u64 = at;
            GN_INDIRECT(m, m.U32(m.U32(to) + 24), ctx);
        }
    };

    // Tells a collector about a box: how far along the ray is still wanted.
    template<class M> [[gnu::always_inline]] inline double Tell(M m, PPCContext& ctx, u32 collector, u32 handle, u32 ray, double wanted)
    {
        ctx.r3.u64 = collector;
        ctx.r4.u64 = handle;
        ctx.r5.u64 = ray;
        GN_INDIRECT(m, m.U32(m.U32(collector) + 4), ctx);
        ctx.fpscr.disableFlushMode();
        const double said = ctx.f1.f64;
        return double(float(wanted - said)) >= 0.0 ? said : wanted;
    }

    // One ray from the start's places in the lists to its end, or to where its collector has enough.
    template<class M> [[gnu::always_inline]] inline void Along(M m, PPCContext& ctx, u32 sweep, u32 rays, u32 ray, u32 collector, u32 bytes, const u32* start, double wanted)
    {
        const u32 from = rays & ~15u, to = m.U32(rays + 20) + m.U32(rays + 24) * ray;
        ctx.fpscr.enableFlushMode();
        float way[4];
        vst1q_f32(way, vsubq_f32(m.V4(to), m.V4(from)));
        ctx.fpscr.disableFlushMode();

        u32 at[3];
        i32 step[3] = { 4, 4, 4 };
        float scale[3], offset[3], distance[3];
        for (u32 k = 0; k < 3; k++)
        {
            const float size = m.F32(sweep + 96 + 4 * k), origin = m.F32(sweep + 64 + 4 * k);
            const float cells = way[k] * size, first = float(origin + m.F32(rays + 4 * k)) * size, last = float(m.F32(to + 4 * k) + origin) * size;
            at[k] = start[k];
            scale[k] = 0.0f;
            offset[k] = -FAR_AWAY;
            if (!(__builtin_fabsf(cells) < first * 0x1p-23f) && !(__builtin_fabsf(cells) < last * 0x1p-23f))
            {
                const float inverse = 1.0f / cells;
                if (cells < 0.0f)
                    at[k] -= 4, step[k] = -4;
                scale[k] = inverse;
                offset[k] = float(first - m.F32(sweep + 220)) * inverse;
            }
            distance[k] = float(__builtin_fma(double(float(m.U16(at[k]))), double(scale[k]), -double(offset[k])));
        }

        ctx.fpscr.enableFlushMode();
        for (;;)
        {
            const float x = distance[0], y = distance[1], z = distance[2];
            float nearest = x >= y ? y : x;
            u32 axis = x >= y ? 1 : 0;
            axis = nearest >= z ? 2 : axis;
            nearest = nearest >= z ? z : nearest;
            if (double(nearest) > wanted)
                return;

            const u32 bit = 0x10u << axis, stride = u32(step[axis]);
            u32 edge = at[axis], now = m.U32(edge), before;
            bool end = false;
            do
            {
                const u32 box = now & 0xFFFF, state = m.U8(bytes + box) ^ bit;
                m.Put8(bytes + box, u8(state));
                if (state >= 0x70) [[unlikely]]
                {
                    if (box == 0)
                    {
                        end = true;
                        break;
                    }
                    const u32 handle = m.U32(m.U32(sweep + 160) + 16 * box + 12);
                    if ((handle & 1) == 0)
                    {
                        wanted = Tell(m, ctx, collector, handle, ray, wanted);
                        ctx.fpscr.enableFlushMode();
                    }
                }
                edge += stride;
                before = now;
                now = m.U32(edge);
            } while (((now ^ before) >> 16) == 0);
            at[axis] = edge;
            distance[axis] = end ? FAR_AWAY : float(float(now >> 16) * scale[axis]) - offset[axis];
        }
    }
}

template<class M> inline bool Native_82F72C28(M m, PPCContext& ctx)
{
    using namespace n_82F72C28;
    const u32 sweep = ctx.r3.u32, rays = ctx.r4.u32, collectors = ctx.r5.u32, apart = ctx.r6.u32, r1 = ctx.r1.u32;
    const Allocator memory{ m.U32(ctx.r13.u32) + 20 };
    const u32 count = m.U32(sweep + 164);

    // (The arguments' places in the caller's frame, as the original leaves them.)
    m.Put32(r1 + 20, sweep);
    m.Put32(r1 + 28, rays);
    m.Put32(r1 + 44, apart);

    // The start's cell: 0 to 65532 in each axis, as the bits of a number from 65536 up.
    ctx.fpscr.enableFlushMode();
    const auto ps = [](float32x4_t v) { return simde__m128_from_neon_f32(v); };
    const float32x4_t placed = vmulq_f32(vaddq_f32(m.V4(rays & ~15u), m.V4((sweep + 64) & ~15u)), m.V4((sweep + 96) & ~15u));
    const simde__m128 held = simde_mm_max_ps(simde_mm_min_ps(ps(placed), simde_mm_set1_ps(65532.0f)), simde_mm_setzero_ps());
    const uint32x4_t cell = vshrq_n_u32(vreinterpretq_u32_f32(vaddq_f32(simde__m128_to_neon_f32(held), vdupq_n_f32(65536.0f))), 7);
    const u32 value[3] = { vgetq_lane_u32(cell, 0) & 0xFFFF, vgetq_lane_u32(cell, 1) & 0xFFFF, vgetq_lane_u32(cell, 2) & 0xFFFF };

    ctx.r1.u32 = r1 - FRAME;
    const u32 bytes = memory.Take(m, ctx, (count + 32) & ~15u);

    // Where the start lies in each list: the first edge beyond it, and how far that is from the nearer end.
    const u32 cut = m.U32(rays + 28), lists = cut ? cut : sweep + 172;
    u32 start[3], place[3], edges[3], from[3], to[3], walk = 0;
    for (u32 k = 0; k < 3; k++)
    {
        edges[k] = m.U32(lists + 12 * k);
        const u32 size = m.U32(lists + 12 * k + 4);
        place[k] = Beyond(m, edges[k], size, value[k]);
        start[k] = edges[k] + 4 * place[k];
        const bool low = value[k] < m.U16(edges[k] + 4 * u32(i32(size) >> 1));
        from[k] = low ? 1 : place[k], to[k] = low ? place[k] : size - 1;
        walk += to[k] - from[k];
    }

    const u32 whole = count >> 4;
    if (cut || count < 16 || 2 * walk < count)
    {
        GN_PATH("the edges are walked");
        for (u32 i = 0; i <= whole; i++)
            m.PutRaw128(bytes + 16 * i, vdupq_n_u8(0));
        for (u32 k = 0; k < 3; k++)
            for (u32 i = from[k]; i < to[k]; i++)
            {
                const u32 at = bytes + m.U16(edges[k] + 4 * i + 2);
                m.Put8(at, u8(m.U8(at) ^ (0x11u << k)));
            }
    }
    else
    {
        const u32 boxes = m.U32(sweep + 160);
        const uint16x8_t yz = vreinterpretq_u16_u32(vdupq_n_u32(place[1] | place[2] << 16)), x = vdupq_n_u16(u16(place[0]));
        m.PutRaw128(bytes + 16 * whole, vdupq_n_u8(0));
        for (u32 i = 0; i < whole; i++)
        {
            m.Ahead(boxes + 256 * i + 512);
            m.Ahead(boxes + 256 * i + 576);
            m.Ahead(boxes + 256 * i + 640);
            m.Ahead(boxes + 256 * i + 704);
            m.PutRaw128(bytes + 16 * i, Around(m.At(boxes + 256 * i), yz, x));
        }
        if (count & 15)
            m.PutRaw128(bytes + count - 16, Around(m.At(boxes + 16 * (count - 16)), yz, x));
        m.Put8(bytes, 0); // the world's own box: its edges are the lists' ends, which nobody walks over
    }

    const u32 numbers = memory.Take(m, ctx, (4 * m.U32(rays + 16) + 16) & ~15u);
    for (u32 i = 0; i32(i) < i32(m.U32(rays + 16)); i++)
        m.PutF32(numbers + 4 * i, 1.0f);

    // Each box around the start.
    const u32 boxes = m.U32(sweep + 160);
    for (u32 i = 0; i <= whole; i++)
    {
        const uint8x16_t around = vceqq_u8(m.Raw128(bytes + 16 * i), vdupq_n_u8(INSIDE));
        u64 mask = vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(around), 4)), 0);
        for (; mask; mask &= mask - 1)
        {
            const u32 bit = u32(__builtin_ctzll(mask)) >> 2;
            mask &= ~(0xEull << (4 * bit));
            const u32 place = boxes + 16 * (16 * i + bit) + 12;
            if (m.U32(place) & 1)
                continue;
            for (u32 ray = 0; i32(ray) < i32(m.U32(rays + 16)); ray++)
            {
                const double wanted = m.F32(numbers + 4 * ray);
                m.PutF32(numbers + 4 * ray, float(Tell(m, ctx, collectors + apart * ray, m.U32(place), ray, wanted)));
            }
        }
    }
    m.Put8(bytes, WORLD);

    for (u32 ray = 0; i32(ray) < i32(m.U32(rays + 16)); ray++)
    {
        ctx.fpscr.disableFlushMode();
        Along(m, ctx, sweep, rays, ray, collectors + apart * ray, bytes, start, double(m.F32(numbers + 4 * ray)));
        if (i32(ray) < i32(m.U32(rays + 16)) - 1)
        {
            GN_PATH("more than one ray");
            for (u32 i = 0; i < (count >> 2) + 1; i += 2) // the start's state again: the low half of each byte
            {
                const u64 low = m.Raw64(bytes + 4 * i) & 0x0F0F0F0F0F0F0F0Full;
                m.PutRaw64(bytes + 4 * i, low | low << 4);
            }
        }
    }

    memory.Give(m, ctx, numbers);
    memory.Give(m, ctx, bytes);
    ctx.r1.u32 = r1;
    return true;
}
