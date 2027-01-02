// GUEST_NATIVE(830C38A0, "the walk over a 2D scene's casts", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13")
#pragma once
// 1. A scene of the display (Chao's CSD) is a tree of casts. For each from r4 on, children after their parent, then the next beside it: its fifteen values (+40: hidden, place, turn,
//    scale, picture number, colour, four corner colours, three of the game's) from the key frames at frame f1, then its picture (830C28C8), matrix, corners and colours (830C2F48).
//    r3 = the scene (+4 casts of 324 bytes, +8 "nothing left to do"), r5 = its data (+4 -> the casts' kinds, +12 -> {first child, next beside it}), r6 = its motion or 0 (+4 -> {which values
//    move, -> their tracks}), r7 = the key frames' anchors or 0, r8 = the fonts, f2 = how far the frame went, r10 = the parent or 0; on the stack the project, what to do anew, the depth.
//    Cast +124: bits 0-14 a value is final, 15 to draw anew, 16 matrix, 17 hidden, 18 colour, 19 all final, 20 so are all below it, 21 its place is final; +116, +120 values that the game set.
// 2. Some 220 casts a frame in scenes of up to a hundred; few values of a cast move, most are final after the first frame.
// 3. A third waits for the cast (+124) alone; the rest is spread over five functions that hand each other everything through memory: all fifteen values one by one with the cast's
//    word of flags read and stored for each, the stack of matrices (three calls a cast), a chain of five loads to an anchor that nobody asks for.
// 4. One function: the next cast, its kind and its tracks are asked for while the present one is worked on. Only the values that move are visited (masks say which), the flags stay in a
//    register, key frames are compared as whole numbers, an anchor is fetched only for a place. The stack of matrices is four stores.
// 5. A child needs its parent's matrix; otherwise nothing of one cast is read by another. What the children leave to do goes up as a result, not through the parent's memory.
// 6. 830C38A0, 830C3780, 830C35E8, 830C3310 and the stack took about 1700 cycles a cast; expected 600 to 700.
// 7. Refuses a frame that is no single or beyond 2^24, and a thread without a stack of matrices (the original stops there). A track without keys does not exist (the original reads before it).
// 8. Sums, products and quotients of singles, fused ones in double and then rounded, as the original has them; a key's own value goes out as its bits (a signalling NaN with an
//    anchor becomes a quiet one, as there).
// Registers: 830C3B10 and the walk itself go on with registers set anew; 830C3BA0 reads none after it.

#include "n_830C28C8.h"
#include "n_830C2F48.h"

namespace n_830C38A0
{
    using namespace guest_native;

    constexpr u32 CAST = 324, KEY = 24, TRACK = 12, VALUES = 0x7FFF, MOVES = 0x3E; // (MOVES: place, turn and scale)
    constexpr u32 DRAW = 0x8000, MATRIX = 0x10000, HIDDEN = 0x20000, COLOUR = 0x40000, ANEW = DRAW | MATRIX | HIDDEN | COLOUR;
    constexpr u32 FINAL = 0x80000, ALL_FINAL = 0x100000, PLACE_FINAL = 0x200000;

    struct Scene
    {
        u32 casts, kinds, tree, records, anchors, project, fonts, flags, locals, stack;
        bool moves; // it has a motion
        float frame, speed;
        i32 whole;  // the frame, rounded down: a key lies behind it when its number is greater
    };

    struct Value // one value of a cast, and where its keys' anchors are
    {
        u32 kind, project, anchors, index, track;
    };

    inline float Single(u32 v) { float f; memcpy(&f, &v, 4); return f; }
    inline u32 Bits(float f) { u32 v; memcpy(&v, &f, 4); return v; }
    inline float Fused(float a, float b, float c) { return float(__builtin_fma(double(a), double(b), double(c))); }

    // The anchor of key n: three numbers, or 0.
    template<class M> inline u32 Anchor(M m, const Value& v, i32 n)
    {
        if (v.anchors == 0)
            return 0;
        const u32 keys = m.U32(m.U32(v.anchors) + v.track * 4);
        return keys != 0 ? m.U32(m.U32(keys) + u32(n) * 4) : 0;
    }

    // 830C21C8: a place (1 along, 2 down) that hangs on an edge of the screen.
    template<class M> inline float Anchored(M m, const Value& v, u32 anchor, float value)
    {
        const u32 kind = v.kind;
        const bool along = v.index == 1;
        const float base = m.F32(along ? anchor : anchor + 4), width = m.F32(0x83354C80), height = m.F32(0x83354C84);
        if ((m.U32(kind + 88) & 2) == 0)
            return m.F32(anchor + 8) / (along ? width : height) + base;
        const u32 how = m.U32(kind + 92);
        float scale = 1.0f;
        if (how == 3)
            return base + value;
        if (how == 0)
        {
            GN_PATH("anchored by the area");
            const float wide = std::fabs(m.F32(kind + 28) - m.F32(kind + 12)), high = std::fabs(m.F32(kind + 24) - m.F32(kind + 16));
            const u32 across = m.U32(kind + 80), down = m.U32(kind + 84);
            const float side = std::sqrt(width * height / (float(i32(down * across)) / (high * wide)));
            scale = along ? side / (width / (float(i32(across)) / wide)) : side / (height / (float(i32(down)) / high));
        }
        else if (how == 2 && along)
            scale = height * m.F32(v.project + 64) / width;
        else if (how == 1 && !along)
            scale = width * (1.0f / m.F32(v.project + 64)) / height;
        return Fused(scale, value, base);
    }

    // 830C23D8: the value of key n as it stands, as bits.
    template<class M> inline u32 KeyValue(M m, const Value& v, u32 key, i32 n)
    {
        const u32 value = m.U32(key + 4);
        if (v.index - 1 < 2)
        {
            if (v.anchors != 0 && i32(m.U32(v.kind)) >= 2)
                if (const u32 anchor = Anchor(m, v, n); anchor != 0)
                    return Bits(Anchored(m, v, anchor, Single(value)));
        }
        else if ((value & 0x7FC00000) == 0x7F800000 && (value & 0x3FFFFF) != 0) [[unlikely]]
        {
            GN_PATH("a colour that is a signalling NaN");
            if (Anchor(m, v, n) != 0)
                return value | 0x400000;
        }
        return value;
    }

    // 830C2D48 and 830C2E20: between two keys, straight or along a curve.
    inline float Straight(float a, float b, float t) { return Fused(1.0f - t, a, b * t); }
    inline float Curve(float a, float b, float t, float in, float out, float length)
    {
        const float way = b - a, t2 = t * t, t3 = t2 * t;
        const float square = Fused(way, 3.0f, -(Fused(in, 2.0f, out) * length)) * t2;
        return Fused(length * in, t, Fused(Fused(out + in, length, -(way * 2.0f)), t3, square)) + a;
    }

    // 830C20F8: between two colours, a byte each, rounded down.
    inline u32 Mix(u32 a, u32 b, float t)
    {
        const float32x4_t x = vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(a))))));
        const float32x4_t y = vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(b)))))), t);
        const float64x2_t u = vdupq_n_f64(1.0f - t);
        const float64x2_t low = vfmaq_f64(vcvt_f64_f32(vget_low_f32(y)), vcvt_f64_f32(vget_low_f32(x)), u), high = vfmaq_f64(vcvt_high_f64_f32(y), vcvt_high_f64_f32(x), u);
        const uint16x4_t halves = vmovn_u32(vreinterpretq_u32_s32(vcvtq_s32_f32(vcvt_high_f32_f64(vcvt_f32_f64(low), high))));
        return vget_lane_u32(vreinterpret_u32_u8(vmovn_u16(vcombine_u16(halves, halves))), 0);
    }

    // 830C3310: a value from its track (+0 kind, 2: again from the start; +4 how many keys, +8 -> keys: frame, value, way to the next, two slopes).
    template<class M> inline u32 FromTrack(M m, PPCContext& ctx, const Scene& s, const Value& v, u32 track, bool& final)
    {
        const u32 index = v.index, keys = m.U32(track + 8);
        const i32 count = i32(m.U32(track + 4)), end = i32(m.U32(keys + u32(count) * KEY - KEY));
        float frame = s.frame;
        i32 whole = s.whole;
        if (end <= whole)
        {
            if (m.U32(track) != 2)
            {
                final = s.speed > 0.0f;
                return KeyValue(m, v, keys + u32(count) * KEY - KEY, count - 1);
            }
            GN_PATH("round again");
            const float length = float(end);
            if (end == 0)
            {
                frame = 0.0f;
                final = s.speed > 0.0f;
            }
            else if (end > 0 && frame < 2.0f * length)
                frame -= length;
            else
            {
                GN_PATH("round again more than once");
                ctx.f1.f64 = frame;
                ctx.f2.f64 = length;
                GN_CALL(m, 831B32C0, ctx);
                ctx.fpscr.disableFlushMode();
                frame = float(ctx.f1.f64);
            }
            whole = vcvtms_s32_f32(frame);
        }
        if (i32(m.U32(keys)) > whole)
        {
            final |= s.speed < 0.0f;
            return KeyValue(m, v, keys, 0);
        }

        // The last key that is not behind the frame, and the one after it.
        u32 after = keys + KEY;
        i32 n = 1;
        for (; n < count && i32(m.U32(after)) <= whole; n++)
            after += KEY;
        if (n >= count)
        {
            n--;
            after -= KEY;
        }
        const i32 here = n > 0 ? n - 1 : 0;
        const u32 before = n > 0 ? after - KEY : after;
        if (index == 0 || index > 11)
            return KeyValue(m, v, before, here);
        const u32 way = m.U32(before + 8);
        if (index < 6 && way - 1 >= 2)
            return KeyValue(m, v, before, here);

        const i32 from = i32(m.U32(before)), length = i32(m.U32(after) - u32(from));
        const auto part = [&] { return length > 0 ? (frame - float(from)) / float(length) : 0.0f; };
        if (index > 6)
            return __builtin_bswap32(Mix(m.Raw32(before + 4), m.Raw32(after + 4), part()));
        float value = Single(KeyValue(m, v, before, here));
        if (way == 1)
            value = Straight(value, Single(KeyValue(m, v, after, n)), part());
        else if (way == 2)
            value = Curve(value, Single(KeyValue(m, v, after, n)), part(), m.F32(before + 12), m.F32(before + 16), float(length));
        if (index < 6)
            return Bits(value);

        // A picture's number: this picture, the next one (in ten thousands), and how far over it is.
        const float a = m.F32(before + 4), b = m.F32(after + 4);
        const float over = a == b || value == a ? 0.0f : (value - a) / (b - a);
        const i32 picture = i32(a), next = i32(b);
        if (picture > 10000) [[unlikely]]
        {
            ctx.r3.s64 = picture;
            ctx.r4.s64 = next;
            GN_CALL(m, 830C25F0, ctx); // (It says so and never comes back.)
        }
        return Bits(float(i32(u32(next) * 10000u + u32(picture))) + over);
    }

    // 830C35E8: the cast's values; its flags with what has become final.
    template<class M> inline u32 Values(M m, PPCContext& ctx, const Scene& s, u32 cast, u32 kind, u32 idx, u32 state)
    {
        // The original goes up to the last value that was not final.
        const u32 open = ~state & VALUES, reach = open != 0 ? (2u << (31 - __builtin_clz(open))) - 1 : 1;
        const u32 given = m.U32(cast + 116) & reach;
        if (given != 0)
        {
            const u32 from = m.U32(cast + 120);
            for (u32 bits = given; bits != 0; bits &= bits - 1)
            {
                const u32 at = u32(__builtin_ctz(bits)) * 4;
                m.PutRaw32(cast + 40 + at, m.Raw32(from + at));
            }
        }
        const u32 record = s.records + idx * 8, moves = s.moves ? m.U32(record) & reach : 0;
        u32 now = reach & (given | ~moves);
        if (const u32 due = moves & ~given & ~state; due != 0)
        {
            ctx.fpscr.disableFlushMode();
            const u32 tracks = m.U32(record + 4);
            Value v{ kind, s.project, s.anchors != 0 ? m.U32(s.anchors + idx * 4) : 0, 0, 0 };
            for (u32 bits = moves; bits != 0; bits &= bits - 1, v.track++)
            {
                v.index = u32(__builtin_ctz(bits));
                if ((due >> v.index & 1) == 0)
                    continue;
                bool final = false;
                m.Put32(cast + 40 + v.index * 4, FromTrack(m, ctx, s, v, tracks + v.track * TRACK, final));
                now |= u32(final) << v.index;
            }
        }
        state |= now;
        if ((state & MOVES) == MOVES)
            state |= PLACE_FINAL;
        if ((state & VALUES) == VALUES)
            state |= FINAL;
        return state;
    }

    // 830C1F10: the four corners' own colours (+72) into every quad.
    template<class M> inline void CornerColours(M m, u32 cast)
    {
        const u32 size = m.Raw32(cast + 148) != 0 ? 20 : 12;
        const u32 colours[4] = { m.Raw32(cast + 72), m.Raw32(cast + 76), m.Raw32(cast + 80), m.Raw32(cast + 84) };
        u32 to = m.U32(cast + 140) + 8;
        for (i32 quads = i32(m.U32(cast + 136)); quads > 0; quads--)
            for (u32 i = 0; i < 4; i++, to += size)
                m.PutRaw32(to, colours[i]);
    }

    // Asks for what the next cast's turn will read: itself, its kind, its tracks and its anchors.
    template<class M> inline void AskCast(M m, const Scene& s, i32 idx)
    {
        const u32 cast = s.casts + u32(idx) * CAST, kind = s.kinds + u32(idx) * 4, tree = s.tree + u32(idx) * 8;
        for (u32 at = 0; at < CAST; at += 64)
            m.Ahead(cast + at);
        m.Ahead(kind + 64);
        m.Ahead(tree + 64);
        m.Ahead(m.U32(kind));
        m.Ahead(m.U32(kind) + 64);
        if (s.moves)
        {
            const u32 record = s.records + u32(idx) * 8;
            m.Ahead(record + 64);
            m.Ahead(m.U32(record + 4));
            if (s.anchors != 0)
                m.Ahead(m.U32(s.anchors + u32(idx) * 4));
        }
    }

    // And then for its keys: the last one is read first.
    template<class M> inline void AskKeys(M m, const Scene& s, i32 idx)
    {
        const u32 record = s.records + u32(idx) * 8;
        u32 due = m.U32(record) & VALUES;
        if ((s.flags & 2) == 0)
            due &= ~m.U32(s.casts + u32(idx) * CAST + 124);
        if (due == 0)
            return;
        u32 track = m.U32(record + 4);
        for (u32 bits = m.U32(record) & VALUES; bits != 0; bits &= bits - 1, track += TRACK)
        {
            if ((due & bits & -bits) == 0)
                continue;
            const u32 keys = m.U32(track + 8);
            m.Ahead(keys);
            m.Ahead(keys + m.U32(track + 4) * KEY - KEY);
        }
    }

    // A cast and all that hang beside and below it. `inherited`: what of the parent is drawn anew; `after`: the cast whose turn comes when these are done, or -1.
    // True when something is left to do.
    template<class M> [[gnu::noinline]] bool Branch(M m, PPCContext& ctx, const Scene& s, i32 idx, u32 parent, u32 inherited, i32 depth, i32 after)
    {
        bool left = false;
        do
        {
            const u32 cast = s.casts + u32(idx) * CAST, kind = m.U32(s.kinds + u32(idx) * 4);
            const i32 child = i32(m.U32(s.tree + u32(idx) * 8)), beside = i32(m.U32(s.tree + u32(idx) * 8 + 4));
            const i32 then = beside >= 0 ? beside : after;
            m.Put32(cast + 128, depth > 0 ? parent : 0);
            if ((s.flags & 8) != 0)
            {
                GN_PATH("made over");
                ctx.r3.u64 = cast;
                ctx.r4.u64 = kind;
                ctx.r5.u64 = s.project;
                ctx.r6.u64 = s.fonts;
                GN_CALL(m, 830C5EF8, ctx);
            }
            u32 state = (s.flags & 10) != 0 ? 0 : m.U32(cast + 124);
            if ((inherited & DRAW) == 0 && (state & ALL_FINAL) != 0)
            {
                if (then >= 0)
                    AskCast(m, s, then);
                m.Put32(cast + 320, 1);
                idx = beside;
                continue;
            }
            state = (state & ~ANEW) | ((inherited & DRAW) != 0 ? inherited : 0);
            const i32 next = child >= 0 ? child : then;
            if (next >= 0)
                AskCast(m, s, next);

            // 830C81E8: its matrix on top of the stack.
            const u32 top = m.U32(s.stack + 8), bottom = m.U32(s.stack + 4);
            if (bottom != 0 && (top - bottom) >> 2 < (m.U32(s.stack + 12) - bottom) >> 2) [[likely]]
            {
                m.PutRaw32(s.locals + 68, m.Raw32(top - 4));
                m.Put32(top, cast);
                m.Put32(s.stack + 8, top + 4);
                m.Put32(s.locals + 64, cast);
            }
            else
            {
                GN_PATH("the stack of matrices grows");
                ctx.r3.u64 = cast;
                GN_CALL(m, 830C81E8, ctx);
            }

            // 830C3780.
            if (m.Raw32(cast + 140) != 0 && m.Raw32(kind + 8) != 0)
            {
                if ((s.flags & 1) == 0 && (state & FINAL) == 0)
                {
                    const u32 was = state, hidden = m.Raw32(cast + 40), colour = m.Raw32(cast + 68);
                    state = Values(m, ctx, s, cast, kind, u32(idx), state);
                    state |= (was & PLACE_FINAL) == 0 ? DRAW | MATRIX : 0;
                    state |= m.Raw32(cast + 40) != hidden ? DRAW | HIDDEN : 0;
                    state |= m.Raw32(cast + 68) != colour ? DRAW | COLOUR : 0;
                    if ((was & 0x40) == 0)
                    {
                        ctx.r3.u64 = cast;
                        ctx.r4.u64 = kind;
                        ctx.r5.u64 = s.project;
                        if (!Native_830C28C8(m, ctx)) [[unlikely]]
                        {
                            GN_PATH("a picture left to the original");
                            GN_CALL(m, 830C28C8, ctx);
                        }
                    }
                    if ((was & 0xF00) != 0xF00)
                    {
                        CornerColours(m, cast);
                        state |= DRAW | COLOUR;
                    }
                }
                if (s.moves && next >= 0)
                    AskKeys(m, s, next);
                if ((state & DRAW) != 0)
                {
                    m.Put32(cast + 124, state);
                    ctx.r3.u64 = cast;
                    ctx.r4.u64 = kind;
                    ctx.r5.u64 = parent;
                    ctx.r6.u64 = s.project;
                    if (!Native_830C2F48(m, ctx)) [[unlikely]]
                    {
                        GN_PATH("a matrix left to the original");
                        GN_CALL(m, 830C2F48, ctx);
                    }
                }
            }

            state = (state & FINAL) != 0 ? state | ALL_FINAL : state & ~ALL_FINAL;
            if (child >= 0 && Branch(m, ctx, s, child, cast, state & ANEW, depth + 1, then))
                state &= ~ALL_FINAL;
            m.Put32(cast + 124, state);
            left |= (state & ALL_FINAL) == 0;

            // 830C7AE8: and off it again.
            const u32 end = m.U32(s.stack + 8), begin = m.U32(s.stack + 4);
            if (begin != 0 && i32(end - begin) >> 2 != 0)
                m.Put32(s.stack + 8, end - 4);
            m.Put32(cast + 320, 1);
            idx = beside;
        } while (idx >= 0);
        return left;
    }
}

template<class M> inline bool Native_830C38A0(M m, PPCContext& ctx)
{
    using namespace n_830C38A0;
    const u32 scene = ctx.r3.u32, data = ctx.r5.u32, motion = ctx.r6.u32, anchors = ctx.r7.u32, parent = ctx.r10.u32, sp = ctx.r1.u32;
    const i32 first = i32(ctx.r4.u32);
    Scene s;
    s.frame = float(ctx.f1.f64);
    s.speed = float(ctx.f2.f64);
    s.locals = m.U32(ctx.r13.u32);
    s.stack = m.U32(s.locals + 72);
    if (s.stack == 0 || double(s.frame) != ctx.f1.f64 || double(s.speed) != ctx.f2.f64 || !(std::fabs(s.frame) < 16777216.0f)) [[unlikely]]
        return false;
    s.whole = vcvtms_s32_f32(s.frame);
    s.casts = m.U32(scene + 4);
    s.kinds = m.U32(data + 4);
    s.tree = m.U32(data + 12);
    s.moves = motion != 0;
    s.records = s.moves ? m.U32(motion + 4) : 0;
    s.anchors = s.moves && anchors != 0 ? m.U32(anchors) : 0;
    s.fonts = ctx.r8.u32;
    s.project = m.U32(sp + 84);
    s.flags = m.U32(sp + 92);

    ctx.r1.u64 = sp - 240; // (what it calls has its frames below the original's first one)
    AskCast(m, s, first);
    if (Branch(m, ctx, s, first, parent, parent != 0 ? m.U32(parent + 124) & ANEW : 0, i32(m.U32(sp + 108)), -1))
    {
        if (parent != 0)
            m.Put32(parent + 124, m.U32(parent + 124) & ~ALL_FINAL);
        m.Put32(scene + 8, 0);
    }
    ctx.r1.u64 = sp;
    return true;
}
