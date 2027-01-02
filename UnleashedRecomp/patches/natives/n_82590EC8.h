// GUEST_NATIVE(82590EC8, "the range culling's walk over its tree of spheres", " r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13 ")
// 1. One culling method put to a tree of spheres (SWA's visibility culling). Element: +0 centre, +16 radius, +32 flags (top bit: a leaf; the next: changed), +36 sixteen states of
//    two bits, +40 parent, +44 first child, +52 next. r3 = method, r4 = view, r5 = element. The range method (82593088, behind 82593200): out of range 2, whole in range 3, partly
//    1, or what the parent has when that is 2 or 3; +4 the state it writes, +8 and +12 a state that can answer for it, +16 the eye, +32 the range, +48 2 and 3 change places. A
//    group's children are visited when its state changed or is 1; a leaf that changed is marked, and its parents.
// 2. Once a frame and method from the root: some thousand elements, in lists of a few under groups.
// 3. Here and in the two functions under it: one distance at a time with two mode switches each (0.27 ms), and the next element's line, waited for (0.06 ms).
// 4. Different: eight distances at once, taken from four lists by turns, so that a list's next element is asked for three others ahead. No calls in between.
// 5. The order is free: a child needs only its group's state, which is written before its list is taken; the marks only ever add a bit and end at a marked parent either way.
// 6. Counted: about 35 cycles an element against 130.
// 7. Refuses a range between 0 and 1e-30 (there a radius smaller than 1e-38 could matter, which is 0 here and not in the original). Other methods: the game's walk, with its calls.
// 8. The distance is the original's in every step (its estimate of 1 / sqrt, one fused step); the two sums are single ones.
//    Registers: r3 too, nobody reads it (82590FA8, 82594FF8, 82595628, 827BC860, 827BD198).
namespace n_82590EC8
{
    using namespace guest_native;

    constexpr u32 RANGE_METHOD = 0x8203A908; // SWA::CRangeCullingMethod's table
    constexpr u32 LEAF = 0x80000000u, CHANGED = 0x40000000u;
    constexpr u32 LISTS = 4, WAITING = 48, ITEMS = 8;

    struct Method
    {
        float32x4_t eye, range;
        u32 write, read, mode; // the shifts of the two states
        bool turned;
    };
    struct List { u32 at, group, state; };

    // 1 / sqrt as the original gets it: the shipped code's estimate with two steps, and the plain quotient in the text the checker runs.
    template<class M> [[gnu::always_inline]] inline float32x4_t InverseRoot(float32x4_t v)
    {
        if constexpr (M::journal)
            return vdivq_f32(vdupq_n_f32(1.0f), vsqrtq_f32(v));
        else
        {
            float32x4_t x = vrsqrteq_f32(v);
            x = vmulxq_f32(x, vrsqrtsq_f32(vmulxq_f32(v, x), x));
            return vmulxq_f32(x, vrsqrtsq_f32(vmulxq_f32(v, x), x));
        }
    }

    // Four elements' states by range: 1, 2 or 3 in each lane.
    template<class M> [[gnu::always_inline]] inline uint32x4_t ByRange(M m, const Method& method, const u32* at)
    {
        const uint32x4_t a = vreinterpretq_u32_u8(m.Raw128(at[0] & ~15u)), b = vreinterpretq_u32_u8(m.Raw128(at[1] & ~15u));
        const uint32x4_t c = vreinterpretq_u32_u8(m.Raw128(at[2] & ~15u)), d = vreinterpretq_u32_u8(m.Raw128(at[3] & ~15u));
        const uint32x4_t ab = vtrn1q_u32(a, b), cd = vtrn1q_u32(c, d), yy = vtrn2q_u32(a, b), ww = vtrn2q_u32(c, d);
        const auto number = [](uint64x2_t v) { return vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u64(v))); };
        const float32x4_t x = vsubq_f32(vdupq_laneq_f32(method.eye, 0), number(vtrn1q_u64(vreinterpretq_u64_u32(ab), vreinterpretq_u64_u32(cd))));
        const float32x4_t y = vsubq_f32(vdupq_laneq_f32(method.eye, 1), number(vtrn1q_u64(vreinterpretq_u64_u32(yy), vreinterpretq_u64_u32(ww))));
        const float32x4_t z = vsubq_f32(vdupq_laneq_f32(method.eye, 2), number(vtrn2q_u64(vreinterpretq_u64_u32(ab), vreinterpretq_u64_u32(cd))));
        uint32x4_t raw = vld1q_dup_u32(reinterpret_cast<const u32*>(m.At(at[0] + 16)));
        raw = vld1q_lane_u32(reinterpret_cast<const u32*>(m.At(at[1] + 16)), raw, 1);
        raw = vld1q_lane_u32(reinterpret_cast<const u32*>(m.At(at[2] + 16)), raw, 2);
        raw = vld1q_lane_u32(reinterpret_cast<const u32*>(m.At(at[3] + 16)), raw, 3);
        const float32x4_t radius = vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u32(raw)));

        const float32x4_t half = vdupq_n_f32(0.5f);
        const float32x4_t square = vaddq_f32(vmulq_f32(z, z), vaddq_f32(vmulq_f32(x, x), vmulq_f32(y, y)));
        const float32x4_t e = InverseRoot<M>(square);
        const float32x4_t step = vfmsq_f32(half, vmulq_f32(square, half), vmulq_f32(e, e));
        const float32x4_t root = vmulq_f32(square, vfmaq_f32(e, e, step));
        const float32x4_t distance = vbslq_f32(vceqzq_f32(square), square, root);

        const uint32x4_t out = vcltq_f32(vaddq_f32(radius, method.range), distance);
        const uint32x4_t in = vcltq_f32(vaddq_f32(radius, distance), method.range);
        return vbslq_u32(out, vdupq_n_u32(2), vbslq_u32(in, vdupq_n_u32(3), vdupq_n_u32(1)));
    }

    // 825911D0: the element changed, and with it every parent up to one that is marked already.
    template<class M> [[gnu::always_inline]] inline void Mark(M m, u32 element, u32 flags, u32 parent)
    {
        m.Put32(element + 32, flags | CHANGED);
        while (parent)
        {
            const u32 f = m.U32(parent + 32);
            if (f & CHANGED)
                break;
            m.Put32(parent + 32, f | CHANGED);
            parent = m.U32(parent + 40);
        }
    }

    template<class M> [[gnu::noinline]] inline void Walk(M m, const Method& method, List first, bool alone)
    {
        List list[LISTS], waiting[WAITING];
        u32 lists = 1, waits = 0, turn = 0;
        list[0] = first;
        while (lists)
        {
            u32 at[ITEMS], parent[ITEMS], state[ITEMS], count = 0;
            do
            {
                if (turn >= lists)
                    turn = 0;
                List& l = list[turn];
                at[count] = l.at, parent[count] = l.group, state[count] = l.state;
                count++;
                const u32 next = alone ? 0 : m.U32(l.at + 52);
                m.Ahead(next);
                m.Ahead(next + 52);
                if (next)
                    l.at = next, turn++;
                else if (waits)
                    l = waiting[--waits], turn++;
                else
                    l = list[--lists];
            } while (count < ITEMS && lists);

            for (u32 i = count; i < ITEMS; i++)
                at[i] = at[0];
            uint16x4_t low = vmovn_u32(ByRange(m, method, at)), high = vdup_n_u16(0);
            if (count > 4)
                high = vmovn_u32(ByRange(m, method, at + 4));
            u64 states = vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(vcombine_u16(low, high))), 0);

            for (u32 i = 0; i < count; i++, states >>= 8)
            {
                const u32 element = at[i], old = m.U32(element + 36), group = m.U32(element + 40), flags = m.U32(element + 32);
                u32 s = states & 3, above = state[i];
                if (method.turned)
                    s ^= s >> 1;
                if (group != parent[i]) [[unlikely]]
                {
                    GN_PATH("an element in another group's list");
                    above = group ? (m.U32(group + 36) >> method.write) & 3 : 0;
                }
                if (above >= 2)
                    s = above;
                bool changed = ((old >> method.write) & 3) != s || s == 1;
                const u32 before = (old >> method.read) & 3;
                if (method.mode == 2)
                {
                    if (before == 3)
                        s = s == 2 ? 3 : 2;
                }
                else if (method.mode <= 1 && before == method.mode + 2)
                    s = before, changed = false;
                const u32 now = (old & ~(3u << method.write)) | s << method.write;
                if (now != old)
                    m.Put32(element + 36, now);
                if (flags & LEAF)
                {
                    if (now != old)
                        Mark(m, element, flags, group);
                    continue;
                }
                const u32 child = m.U32(element + 44);
                if (!changed || !child)
                    continue;
                m.Ahead(child);
                m.Ahead(child + 52);
                const List l = { child, element, s };
                if (lists < LISTS)
                    list[lists++] = l;
                else if (waits < WAITING)
                    waiting[waits++] = l;
                else
                {
                    GN_PATH("more lists than places");
                    Walk(m, method, l, false);
                }
            }
            alone = false;
        }
    }

    // Any other method, as the game walks: its answer comes from a call, and a call may do anything.
    template<class M> [[gnu::noinline]] inline void WalkCalls(M m, PPCContext& ctx, u32 method, u32 view, u32 element)
    {
        const u32 flags = m.U32(element + 32), old = m.U32(element + 36);
        m.Ahead(m.U32(element + 44));
        ctx.r3.u64 = method, ctx.r4.u64 = view, ctx.r5.u64 = element;
        GN_INDIRECT(m, m.U32(m.U32(method)), ctx);
        if (flags & LEAF)
        {
            if (m.U32(element + 36) != old)
                Mark(m, element, m.U32(element + 32), m.U32(element + 40));
            return;
        }
        if (ctx.r3.u8 == 0)
            return;
        for (u32 next, child = m.U32(element + 44); child; child = next)
        {
            next = m.U32(child + 52);
            m.Ahead(next);
            m.Ahead(next + 52);
            WalkCalls(m, ctx, method, view, child);
        }
    }
}

template<class M> inline bool Native_82590EC8(M m, PPCContext& ctx)
{
    using namespace n_82590EC8;
    const u32 method = ctx.r3.u32, view = ctx.r4.u32, element = ctx.r5.u32;
    if (m.U32(method) != RANGE_METHOD)
    {
        const u64 r1 = ctx.r1.u64;
        ctx.r1.u32 -= 128;
        WalkCalls(m, ctx, method, view, element);
        ctx.r1.u64 = r1;
        return true;
    }

    const u32 write = m.U32(method + 4), read = m.U32(method + 8), range = m.U32(method + 32) & 0x7FFFFFFF;
    if (write > 15 || read > 15 || (range && range < 0x0DA24260)) [[unlikely]]
    {
        GN_PATH("refused: a state past the sixteenth, or no range to speak of");
        return false;
    }
    Method r;
    r.eye = m.V4((method + 16) & ~15u);
    r.range = vdupq_n_f32(m.F32(method + 32));
    r.write = write * 2, r.read = read * 2, r.mode = m.U32(method + 12);
    r.turned = m.U8(method + 48) == 1;
    const u32 parent = m.U32(element + 40);
    ctx.fpscr.enableFlushMode();
    Walk(m, r, { element, parent, parent ? (m.U32(parent + 36) >> r.write) & 3 : 0 }, true);
    return true;
}
