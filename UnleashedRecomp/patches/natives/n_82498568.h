// GUEST_NATIVE(82498568, "a polygon cut by a plane", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13")
// 1. r5 = a polygon (a vector: +4 begin, +8 end, +12 room; points of 12 bytes), r6 = a plane: a point lies outside when x a + y b + z c + d >= 0.01. To r4 what lies inside: all of it,
//    nothing, or the corners inside and the two places where an edge goes through the plane; these two also to r7 (if it is there), the new edge. r8 = room for one byte a point: outside or not.
// 2. 8249A398 cuts the faces of a body (the volume that a shadow map has to hold) by the planes of another, face by face: three to eight points, most faces whole.
// 3. Two thirds went into the question on which side each point lies: one point at a time through the stack in words, read back whole before the words had landed, two changes of the
//    processor's mode and a count in memory each.
// 4. Four points at a time, their answers one number; a whole face is copied in blocks of 16 bytes.
// 5. The points are independent. Pushes and allocations keep their order.
// 6. About 90 cycles a point; expected under 30, and the rest of a call half of what it was.
// 7. A polygon of more than 64 points, one that is cut into itself, a plane that is not aligned or whose d is next to nothing but not 0 (the original works without flushing there).
// 8. Products and sums one by one, the place on the edge in one fused step, both as the original's vector code. The mode is the vector code's; the quotient cannot tell the difference.
//    A place on an edge comes from four numbers, the fourth 0. The new edge's other end holds what the original's stack held until it is written: the last point, or the place before.
// Registers: 8249A398, its only caller, sets all anew.

namespace n_82498568
{
    using namespace guest_native;

    constexpr u32 POINT = 12;

    struct Word3 { u64 xy; u32 z; }; // a point as it lies in memory

    template<class M> inline Word3 Get(M m, u32 at) { return { m.Raw64(at), m.Raw32(at + 8) }; }
    template<class M> inline void Put(M m, u32 at, Word3 p) { m.PutRaw64(at, p.xy); m.PutRaw32(at + 8, p.z); }
    inline float32x4_t Floats(Word3 p) { return vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u64(vcombine_u64(vcreate_u64(p.xy), vcreate_u64(p.z))))); }

    inline float32x4_t Turned(float32x4_t v) { return vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_f32(v))); }

    // 8270B0C0: one more point at the end of a vector.
    template<class M> inline void Push(M m, PPCContext& ctx, u32 list, Word3 p)
    {
        const u32 end = m.U32(list + 8);
        if (m.Raw32(list + 4) != 0 && m.U32(list + 12) - end >= POINT) [[likely]]
        {
            if (end != 0)
                Put(m, end, p);
            m.Put32(list + 8, end + POINT);
            return;
        }
        GN_PATH("no room for a point");
        Put(m, ctx.r1.u32 + 128, p);
        ctx.r3.u64 = list;
        ctx.r4.u64 = ctx.r1.u32 + 128;
        GN_CALL(m, 8270B0C0, ctx);
        ctx.fpscr.enableFlushMode();
    }
}

template<class M> inline bool Native_82498568(M m, PPCContext& ctx)
{
    using namespace n_82498568;
    const u32 out = ctx.r4.u32, in = ctx.r5.u32, plane = ctx.r6.u32, edge = ctx.r7.u32, sides = ctx.r8.u32, sp = ctx.r1.u32;
    const u32 points = m.U32(in + 4), count = points != 0 ? (m.U32(in + 8) - points) / POINT : 0, far = m.U32(plane + 12);
    if (count > 64 || in == out || in == edge || out == edge || (plane & 15) != 0 || (far & 0x7FFFFFFF) - 1 < 0x0D7FFFFF) [[unlikely]]
        return false;
    ctx.r1.u64 = sp - 368;
    ctx.fpscr.enableFlushMode();

    // Room for the answers.
    u32 answers = m.U32(sides + 4);
    if (answers != 0 && m.U32(sides + 12) - answers >= count) [[likely]]
        m.Put32(sides + 8, answers + count);
    else
    {
        GN_PATH("no room for the answers");
        ctx.r3.u64 = sides;
        GN_CALL(m, 82496F38, ctx);
        ctx.r3.u64 = sides;
        ctx.r4.u64 = count;
        ctx.r5.u64 = 0;
        GN_CALL(m, 82497320, ctx);
        answers = m.U32(sides + 4);
        ctx.fpscr.enableFlushMode();
    }

    // Which points lie outside.
    const float32x4_t whole = m.V4(plane), direction = vsetq_lane_f32(0.0f, whole, 3);
    const float d = vgetq_lane_f32(whole, 3);
    u64 outside = 0;
    if (count >= 4)
    {
        for (u32 i = 0;;)
        {
            const float32x4x3_t raw = vld3q_f32(reinterpret_cast<const float*>(m.At(points + i * POINT)));
            const float32x4_t x = Turned(raw.val[0]), y = Turned(raw.val[1]), z = Turned(raw.val[2]);
            const float32x4_t along = vaddq_f32(vaddq_f32(vmulq_laneq_f32(x, whole, 0), vmulq_laneq_f32(y, whole, 1)), vmulq_laneq_f32(z, whole, 2));
            const uint32x4_t inside = vcltq_f32(vaddq_f32(along, vdupq_n_f32(d)), vdupq_n_f32(0.01f)); // (not a number: outside)
            const uint16x4_t ones = vmovn_u32(vaddq_u32(inside, vdupq_n_u32(1)));
            const u32 bytes = vget_lane_u32(vreinterpret_u32_u8(vmovn_u16(vcombine_u16(ones, ones))), 0);
            m.PutRaw32(answers + i, bytes);
            outside |= u64((bytes * 0x01020408u) >> 24) << i;
            if (i + 4 == count)
                break;
            i = i + 8 <= count ? i + 4 : count - 4;
        }
    }
    else
    {
        for (u32 i = 0; i < count; i++)
        {
            const u32 at = points + i * POINT;
            const float along = m.F32(at) * vgetq_lane_f32(whole, 0) + m.F32(at + 4) * vgetq_lane_f32(whole, 1) + m.F32(at + 8) * vgetq_lane_f32(whole, 2);
            const u32 answer = !(along + d < 0.01f);
            m.Put8(answers + i, u8(answer));
            outside |= u64(answer) << i;
        }
    }

    const u64 all = count != 0 ? ~u64(0) >> (64 - count) : 0;
    if (outside == all)
    {
        ctx.r1.u64 = sp;
        return true;
    }
    if (outside == 0)
    {
        // 82497BB8: all of it.
        ctx.r3.u64 = out;
        if (m.Raw32(out + 4) != 0)
        {
            GN_PATH("into a polygon that has points");
            ctx.r4.u64 = in;
            GN_CALL(m, 82497BB8, ctx);
        }
        else
        {
            ctx.r4.u64 = count;
            GN_CALL(m, 8279B3F0, ctx);
            const u32 to = m.U32(out + 4), size = count * POINT;
            if (size < 16)
                Put(m, to, Get(m, points));
            else
            {
                for (u32 at = 0; at + 16 <= size; at += 16)
                    m.PutRaw128(to + at, m.Raw128(points + at));
                m.PutRaw128(to + size - 16, m.Raw128(points + size - 16));
            }
            m.Put32(out + 8, to + size);
        }
        ctx.r1.u64 = sp;
        return true;
    }

    // 827D7BB8: room for as many points as there were.
    if (const u32 begin = m.U32(out + 4); begin == 0 || (m.U32(out + 12) - begin) / POINT < count)
    {
        ctx.r3.u64 = out;
        ctx.r4.u64 = count;
        GN_CALL(m, 827D7BB8, ctx);
        ctx.fpscr.enableFlushMode();
    }

    Word3 spare = Get(m, points + (count - 1) * POINT);
    Word3 from = Get(m, points);
    for (u32 i = 0; i < count; i++)
    {
        const u32 next = i + 1 == count ? 0 : i + 1;
        const Word3 to = Get(m, points + next * POINT);
        const bool leaves = (outside >> i & 1) == 0, goes = (outside >> next & 1) != 0; // it starts inside; it ends outside
        if (leaves == goes)
        {
            // 82496AF8: the place where the edge goes through the plane, if it does so at an angle and between its ends, or a hundredth beyond.
            const float32x4_t start = Floats(from), way = vsubq_f32(Floats(to), start);
            const float32x4_t pairs = vpaddq_f32(vmulq_f32(direction, way), vmulq_f32(direction, start));
            const float32x2_t sums = vpadd_f32(vget_low_f32(pairs), vget_high_f32(pairs));
            const float steep = vget_lane_f32(sums, 0), part = (-d - vget_lane_f32(sums, 1)) / steep;
            if (!(std::fabs(steep) < 0.01f || part < -0.01f || part > 1.01f))
            {
                const uint64x2_t raw = vreinterpretq_u64_u8(vrev32q_u8(vreinterpretq_u8_f32(vfmaq_n_f32(start, way, part))));
                const Word3 place = { vgetq_lane_u64(raw, 0), u32(vgetq_lane_u64(raw, 1)) };
                if (leaves)
                    spare = place;
                Push(m, ctx, out, place);
                if (edge != 0)
                {
                    const u32 begin = m.U32(edge + 4);
                    if (begin == 0 || (m.U32(edge + 8) - begin) / POINT != 2)
                    {
                        ctx.r3.u64 = edge;
                        ctx.r4.u64 = 2;
                        ctx.r5.u64 = __builtin_bswap64(spare.xy);
                        ctx.r6.u64 = u64(__builtin_bswap32(spare.z)) << 32;
                        GN_CALL(m, 822F4938, ctx);
                        ctx.fpscr.enableFlushMode();
                    }
                    Put(m, m.U32(edge + 4) + (leaves ? POINT : 0), place);
                }
            }
            else
                GN_PATH("an edge along the plane");
        }
        if (!goes)
            Push(m, ctx, out, to);
        from = to;
    }
    ctx.r1.u64 = sp;
    return true;
}
