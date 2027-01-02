// GUEST_NATIVE(830C2F48, "a 2D cast's matrix, corners and colours", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13")
#pragma once
// 1. r3 = the cast (+0 its matrix a b x c d y, +24 and +28 the same without turns and without scale, +44 place, +52 angle, +56 scale, +124 what has changed, +136 how many
//    quads, +140 their corners as made, +144 as drawn, +148 corners of 20 bytes instead of 12), r4 = its kind (+52 what it takes from its parent), r5 = the parent or 0,
//    r6 = the screen. Matrix = the parent's x place x turn x scale; then all corners through it; then the colours times the cast's and the parent's.
// 2. A few hundred casts of the display, mostly one quad each, many of 12-byte corners; most are not turned.
// 3. Half in the loop over the corners (four of them one after the other, 16-byte loads of a matrix just stored in 4-byte pieces, each place stored and read three times), the
//    rest in the nine matrix functions, which do the same between each other; half a dozen divisions.
// 4. The matrix stays in registers from the parent's to the corners and is stored once; four corners at a time; divisions two at a time; an angle of 0 needs no sine.
// 5. Nothing to order: the same operations on each corner. Order, fusing and rounding of each corner's arithmetic are the original's.
// 6. About 1400 cycles a cast become about 500.
// 7. A cast that is not the top of the stack of matrices, or without the two other matrices where they are asked for: the original does it. Nothing is written before that is known.
// 8. Single precision, denormals kept; fused where the original is. Of a zero the game's sine is that zero, its cosine 1. x / 255 of 0..65025 = (x + 1 + (x >> 8)) >> 8.
// Registers: 830C3780, its only caller, returns at once, and its only caller reads none of them.

namespace n_830C2F48
{
    using namespace guest_native;

    // A matrix' a, b, c, d (+0, +4, +12, +16); its place is between them (+8, +20).
    template<class M> inline float32x4_t Load(M m, u32 at)
    {
        return vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u64(vcombine_u64(vcreate_u64(m.Raw64(at)), vcreate_u64(m.Raw64(at + 12))))));
    }

    template<class M> inline void Store(M m, u32 at, float32x4_t v)
    {
        const uint64x2_t raw = vreinterpretq_u64_u8(vrev32q_u8(vreinterpretq_u8_f32(v)));
        m.PutRaw64(at, vgetq_lane_u64(raw, 0));
        m.PutRaw64(at + 12, vgetq_lane_u64(raw, 1));
    }

    inline float32x4_t Pairs(float even, float odd) { return vreinterpretq_f32_u64(vdupq_lane_u64(vreinterpret_u64_f32(float32x2_t{ even, odd }), 0)); }

    // 830C2438: how much the corners are drawn in, along and across, for the screen's shape.
    template<class M> inline float32x2_t Scales(M m, u32 screen, u32 kind)
    {
        const i32 version = i32(m.U32(kind));
        float32x2_t scales = vdup_n_f32(1.0f);
        if (version < 2)
            return scales;
        const float32x2_t shape = { m.F32(0x83354C80), m.F32(0x83354C84) };
        const float32x2_t size = { std::fabs(m.F32(kind + 28) - m.F32(kind + 12)), std::fabs(m.F32(kind + 24) - m.F32(kind + 16)) };
        const i32 across = i32(m.U32(kind + 80)), down = i32(m.U32(kind + 84));
        const float32x2_t cells = vcvt_f32_s32(int32x2_t{ across, down });
        if ((m.U32(kind + 88) & 4) == 0)
            return vdiv_f32(vdiv_f32(cells, shape), size);
        switch (m.U32(version >= 3 ? kind + 112 : kind + 92))
        {
        case 0:
        {
            const float area = float(i32(u32(down) * u32(across))) / (vget_lane_f32(size, 1) * vget_lane_f32(size, 0));
            const float side = std::sqrt(vget_lane_f32(shape, 0) * vget_lane_f32(shape, 1) / area);
            return vdiv_f32(vdup_n_f32(side), vdiv_f32(shape, vdiv_f32(cells, size)));
        }
        case 1:
            GN_PATH("scaled down the screen");
            return vset_lane_f32(vget_lane_f32(shape, 0) * (1.0f / m.F32(screen + 64)) / vget_lane_f32(shape, 1), scales, 1);
        case 2:
            GN_PATH("scaled along the screen");
            return vset_lane_f32(vget_lane_f32(shape, 1) * m.F32(screen + 64) / vget_lane_f32(shape, 0), scales, 0);
        default:
            GN_PATH("scaled not at all");
            return scales;
        }
    }

    // 830C26A8: every quad's corners. Theirs is multiplied in height and divided again, and stored back so.
    template<u32 SIZE, class M> inline void Corners(M m, u32 from, u32 to, u32 quads, float32x4_t matrix, float x, float y, float aspect, float32x2_t scales, float32x2_t shift)
    {
        const float flat = 1.0f / aspect;
        for (; quads != 0; quads--, from += 4 * SIZE, to += 4 * SIZE)
        {
            const float32x4_t one = vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u64(uint64x2_t{ m.Raw64(from), m.Raw64(from + SIZE) })));
            const float32x4_t two = vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u64(uint64x2_t{ m.Raw64(from + 2 * SIZE), m.Raw64(from + 3 * SIZE) })));
            const float32x4_t u = vuzp1q_f32(one, two), v = vmulq_n_f32(vuzp2q_f32(one, two), flat);
            const float32x4_t px = vaddq_f32(vfmaq_laneq_f32(vmulq_laneq_f32(u, matrix, 0), v, matrix, 1), vdupq_n_f32(x));
            const float32x4_t py = vaddq_f32(vfmaq_laneq_f32(vmulq_laneq_f32(v, matrix, 3), u, matrix, 2), vdupq_n_f32(y));
            const float32x4_t sx = vfmaq_lane_f32(vdupq_n_f32(x), vsubq_f32(px, vdupq_n_f32(x)), scales, 0);
            const float32x4_t sy = vmulq_n_f32(vfmaq_lane_f32(vdupq_n_f32(y), vsubq_f32(py, vdupq_n_f32(y)), scales, 1), aspect);
            const float32x4_t ox = vaddq_f32(sx, vdupq_lane_f32(shift, 0)), oy = vaddq_f32(sy, vdupq_lane_f32(shift, 1));
            const uint32x4_t back = vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_f32(vmulq_n_f32(v, aspect))));
            m.PutRaw32(from + 4, vgetq_lane_u32(back, 0));
            m.PutRaw32(from + SIZE + 4, vgetq_lane_u32(back, 1));
            m.PutRaw32(from + 2 * SIZE + 4, vgetq_lane_u32(back, 2));
            m.PutRaw32(from + 3 * SIZE + 4, vgetq_lane_u32(back, 3));
            const uint64x2_t first = vreinterpretq_u64_u8(vrev32q_u8(vreinterpretq_u8_f32(vzip1q_f32(ox, oy))));
            const uint64x2_t second = vreinterpretq_u64_u8(vrev32q_u8(vreinterpretq_u8_f32(vzip2q_f32(ox, oy))));
            m.PutRaw64(to, vgetq_lane_u64(first, 0));
            m.PutRaw64(to + SIZE, vgetq_lane_u64(first, 1));
            m.PutRaw64(to + 2 * SIZE, vgetq_lane_u64(second, 0));
            m.PutRaw64(to + 3 * SIZE, vgetq_lane_u64(second, 1));
        }
    }

    // Colours times colours, a byte each: x * y / 255, rounded down.
    inline uint8x8_t Times(uint8x8_t a, uint8x8_t b)
    {
        const uint16x8_t x = vmull_u8(a, b);
        return vshrn_n_u16(vsraq_n_u16(vaddq_u16(x, vdupq_n_u16(1)), x, 8), 8);
    }

    // 830C1FC0: every corner's colour (+8).
    template<u32 SIZE, class M> inline void Colours(M m, u32 from, u32 to, u32 quads, u32 rawColour)
    {
        const uint8x8_t colour = vreinterpret_u8_u32(vdup_n_u32(rawColour));
        for (; quads != 0; quads--, from += 4 * SIZE, to += 4 * SIZE)
        {
            const uint32x2_t one = { m.Raw32(from + 8), m.Raw32(from + SIZE + 8) }, two = { m.Raw32(from + 2 * SIZE + 8), m.Raw32(from + 3 * SIZE + 8) };
            const uint32x2_t a = vreinterpret_u32_u8(Times(vreinterpret_u8_u32(one), colour)), b = vreinterpret_u32_u8(Times(vreinterpret_u8_u32(two), colour));
            m.PutRaw32(to + 8, vget_lane_u32(a, 0));
            m.PutRaw32(to + SIZE + 8, vget_lane_u32(a, 1));
            m.PutRaw32(to + 2 * SIZE + 8, vget_lane_u32(b, 0));
            m.PutRaw32(to + 3 * SIZE + 8, vget_lane_u32(b, 1));
        }
    }
}

template<class M> inline bool Native_830C2F48(M m, PPCContext& ctx)
{
    using namespace n_830C2F48;
    const u32 cast = ctx.r3.u32, kind = ctx.r4.u32, parent = ctx.r5.u32, screen = ctx.r6.u32;
    const u32 changed = m.U32(cast + 124), takes = m.U32(kind + 52);
    const u32 quads = m.U32(cast + 136), from = m.U32(cast + 140), to = m.U32(cast + 144);
    const bool wide = m.Raw32(cast + 148) != 0;
    m.Ahead(from);
    m.Ahead(to);

    if ((changed & 0x10000) != 0)
    {
        const u32 locals = m.U32(ctx.r13.u32), stack = m.U32(locals + 72), now = m.U32(locals + 64), before = m.U32(locals + 68);
        const u32 level = m.U32(cast + 24), upright = m.U32(cast + 28), levelBefore = m.U32(before + 24), uprightBefore = m.U32(before + 28);
        // A cast that takes its parent's turn and scale whole has no other matrices: nothing below asks for them then.
        const bool bare = level == 0 && upright == 0 && (takes & 0xC02) == 0xC02;
        if (stack == 0 || now != cast || before == cast || m.U32(m.U32(stack + 8) - 4) != cast
            || (!bare && (level == 0 || upright == 0 || level == upright || levelBefore == 0 || uprightBefore == 0))) [[unlikely]]
        {
            GN_PATH("left to the original");
            return false;
        }
        if (!bare)
        {
            m.Ahead(levelBefore);
            m.Ahead(uprightBefore);
        }
        m.Ahead(from + 64);
        m.Ahead(to + 64);
        ctx.fpscr.disableFlushMode();

        // The place, in the parent's axes where the kind says so (830C75A8, 830C7768, 830C7680, 830C74D8).
        float32x4_t whole = Load(m, before), flat = bare ? whole : Load(m, levelBefore), turned = bare ? whole : Load(m, uprightBefore);
        const float unit = m.F32(0x8339C5F4), aspect = i32(m.U32(screen)) < 1 ? m.F32(0x8218872C) : m.F32(screen + 64);
        const float32x2_t aspects = vdiv_f32(float32x2_t{ unit, aspect }, float32x2_t{ aspect, unit });
        const float32x2_t size = { m.F32(0x8339C5C0), m.F32(0x8339C5C4) };
        float x = m.F32(cast + 44) * vget_lane_f32(size, 0), y = vget_lane_f32(aspects, 0) * (m.F32(cast + 48) * vget_lane_f32(size, 1));
        switch (takes >> 8 & 3)
        {
        case 0:
            break;
        case 1:
            x = __builtin_fmaf(vgetq_lane_f32(whole, 0), x, m.F32(before + 8));
            break;
        case 2:
            y = __builtin_fmaf(vgetq_lane_f32(whole, 3), y, m.F32(before + 20));
            break;
        case 3:
        {
            const float along = __builtin_fmaf(vgetq_lane_f32(whole, 0), x, vgetq_lane_f32(whole, 1) * y) + m.F32(before + 8);
            y = __builtin_fmaf(vgetq_lane_f32(whole, 2), x, vgetq_lane_f32(whole, 3) * y) + m.F32(before + 20);
            x = along;
            if (bare)
                break;
            for (u32 at : { 8, 20 })
            {
                m.PutRaw32(upright + at, m.Raw32(uprightBefore + at));
                m.PutRaw32(level + at, m.Raw32(levelBefore + at));
            }
            break;
        }
        }

        // What it takes of the parent's turn (2) and of its scale along (0x400) and across (0x800).
        const float32x4_t none = { 1.0f, 0.0f, 0.0f, 1.0f };
        float32x4_t again = vdupq_n_f32(1.0f);
        bool twice = false;
        if ((takes & 2) == 0)
        {
            whole = flat;
            turned = none;
            switch (takes >> 10 & 3)
            {
            case 0:
                whole = flat = none;
                break;
            case 1:
                whole = flat = vcopyq_laneq_f32(none, 0, flat, 0);
                break;
            case 2:
                whole = flat = vcopyq_laneq_f32(none, 3, flat, 3);
                break;
            }
        }
        else
        {
            switch (takes >> 10 & 3)
            {
            case 0:
                whole = turned;
                flat = none;
                break;
            case 1:
                twice = true;
                whole = turned;
                again = Pairs(vgetq_lane_f32(flat, 0), 1.0f);
                flat = vsetq_lane_f32(1.0f, flat, 3);
                break;
            case 2:
                twice = true;
                whole = turned;
                again = Pairs(1.0f, vgetq_lane_f32(flat, 3));
                flat = vsetq_lane_f32(1.0f, flat, 0);
                break;
            }
        }

        // The turn (830C7850).
        const float angle = m.F32(cast + 52) * m.F32(0x8200DA0C);
        float sine = angle, cosine = 1.0f; // (Of either zero the game's sine is the angle itself, with its sign.)
        if (angle != 0.0f)
        {
            GN_PATH("turned");
            ctx.f1.f64 = angle;
            GN_CALL(m, 831B1868, ctx);
            cosine = float(ctx.f1.f64);
            ctx.f1.f64 = angle;
            GN_CALL(m, 831B1788, ctx);
            sine = float(ctx.f1.f64);
            ctx.fpscr.disableFlushMode();
        }
        const float32x4_t sines = Pairs(-sine, sine);
        whole = vfmaq_n_f32(vmulq_f32(vrev64q_f32(whole), sines), whole, cosine);
        const float32x4_t other = vrev64q_f32(turned);
        const float32x4_t even = vfmaq_f32(vmulq_n_f32(turned, cosine), other, sines), odd = vfmaq_n_f32(vmulq_f32(other, sines), turned, cosine);
        turned = vbslq_f32(vreinterpretq_u32_u64(vdupq_n_u64(0xFFFFFFFF)), even, odd);

        // The scale (830C79B0), and the parent's once more where the turn went before it.
        const float32x4_t scale = Pairs(m.F32(cast + 56), m.F32(cast + 60));
        whole = vmulq_f32(whole, scale);
        flat = vmulq_f32(flat, scale);
        if (twice)
        {
            whole = vmulq_f32(whole, again);
            flat = vmulq_f32(flat, again);
        }
        Store(m, cast, whole);
        m.PutF32(cast + 8, x);
        m.PutF32(cast + 20, y);
        if (!bare)
        {
            Store(m, level, flat);
            Store(m, upright, turned);
        }
        m.Put32(locals + 68, cast);

        if (i32(quads) > 0)
        {
            const float32x2_t scales = Scales(m, screen, kind), shift = vmul_f32(float32x2_t{ m.F32(0x8339C5D0), m.F32(0x8339C5D4) }, size);
            if (wide)
                Corners<20>(m, from, to, quads, whole, x, y, vget_lane_f32(aspects, 1), scales, shift);
            else
                Corners<12>(m, from, to, quads, whole, x, y, vget_lane_f32(aspects, 1), scales, shift);
        }
    }

    if ((changed & 0x20000) != 0)
    {
        const u32 shown = m.Raw32(cast + 40);
        m.PutRaw32(cast + 32, parent != 0 && (takes & 0x10) != 0 ? shown | m.Raw32(parent + 32) : shown);
    }
    if ((changed & 0x40000) != 0)
    {
        u32 colour = m.Raw32(cast + 68);
        if (parent != 0 && (takes & 8) != 0)
            colour = vget_lane_u32(vreinterpret_u32_u8(Times(vreinterpret_u8_u32(vdup_n_u32(colour)), vreinterpret_u8_u32(vdup_n_u32(m.Raw32(parent + 36))))), 0);
        m.PutRaw32(cast + 36, colour);
        if (i32(quads) > 0)
        {
            if (wide)
                Colours<20>(m, from, to, quads, colour);
            else
                Colours<12>(m, from, to, quads, colour);
        }
    }
    return true;
}
