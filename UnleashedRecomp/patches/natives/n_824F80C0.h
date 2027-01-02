// GUEST_NATIVE(824F80C0, "the culling tree against one view's six planes", " r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13 ")
// 1. Which pieces of the stage a view sees (beside g_EnableFrustumCulling, g_EnableOcclusionCulling). r3 = the set (+0 its groups, +16 a byte a view: to be done, +20 six planes a
//    view, 96 bytes), r4 = the root, r5 = the view (0 to 2). Node, 80 bytes: +0 a leaf, +2 and +4 its children's numbers (a leaf: group and piece), +32 centre, +48 radius, +64
//    and +66 two bits a view (1 partly, 0 whole, 2 not seen; +66 from the stage's occlusion data), +68 its parent's number, +72 the tree (+16 its nodes). A child of a part takes
//    its own test, else its parent's answer; nothing below a node changes when its answer is the one it had. A leaf sets its piece's bit in the view's row of 512 (piece +160 the
//    table, +164 its number).
// 2. Three views a frame, some hundred nodes each; the depth some ten.
// 3. Here: waiting for the nodes (two lines each, the children asked for when they are due), and for a leaf's chain group -> list -> piece -> table; the planes one node at a time.
// 4. Different: eight nodes a round, asked for when their parent was decided; four nodes' planes in one pass with one answer; a leaf's chain in four rounds, each asking for the
//    next.
// 5. Nodes need only their parent. The leaves' order would matter only if two had the same piece: then the later one in the game's order counts (`key`, the way from the root).
// 6. Counted: about 60 cycles a node against 190, and two thirds of the waiting.
// 7. Refuses a view above 7. 8. The distances are fused as in the original, x, y and z in its order; denormals flushed.
//    Registers, r3 too: the one caller (824F88A0) reads none.
namespace n_824F80C0
{
    using namespace guest_native;

    constexpr u32 ROUND = 8, PLACES = 384, NARROW = 200, LEAVES = 64, SLOTS = 2048, MOST = 1536;

    struct Item { u64 key, bit; u32 node, parent, above; }; // above: the parent's two answers, +64's and (<< 2) +66's
    struct Leaf { u64 key; u32 at, piece; bool seen; };
    struct Written { u64 key; u32 table, number; };
    struct Planes { float32x4_t x[2], y[2], z[2], d[2]; };  // 0 to 3; 4, 5, 0, 0

    struct Work
    {
        Item item[PLACES];
        Leaf leaf[LEAVES];                 // a ring: [done, listed), [listed, grouped), [grouped, head) wait for their next step
        u32 done = 0, listed = 0, grouped = 0, head = 0;
        u32 written = 0;
        u64 used[SLOTS / 64] = {};         // of `slot`: each piece written so far, at its place or the next one that was not taken
        Written slot[SLOTS];
        std::vector<Written> more;         // those for which there was no room
    };

    [[gnu::noinline, gnu::cold]] inline bool LaterOfMore(Work& w, u32 table, u32 number, u64 key)
    {
        for (Written& l : w.more)
            if (l.number == number && l.table == table)
            {
                if (l.key > key)
                    return true;
                l.key = key;
                return false;
            }
        w.more.push_back({ key, table, number });
        return false;
    }

    // Whether a leaf written before has the same piece and comes later in the game's order. (Common: half of a night's leaves share their piece with another.)
    template<class M> [[gnu::always_inline]] inline bool Later(Work& w, u32 table, u32 number, u64 key)
    {
        for (u32 at = number ^ (table * 0x9E3779B1u >> 21);; at++)
        {
            at %= SLOTS;
            Written& l = w.slot[at];
            if (!(w.used[at >> 6] >> (at & 63) & 1))
            {
                if (w.written >= MOST) [[unlikely]]
                {
                    GN_PATH("more pieces than there is room for");
                    return LaterOfMore(w, table, number, key);
                }
                w.written++;
                w.used[at >> 6] |= 1ull << (at & 63);
                l = { key, table, number };
                return false;
            }
            if (l.number == number && l.table == table)
            {
                if (l.key > key)
                    return true;
                l.key = key;
                return false;
            }
        }
    }

    // One step for every leaf on its way: the piece's list in its group, the piece, its bit.
    template<class M> inline void Advance(M m, Work& w, u32 view)
    {
        for (; w.done != w.listed; w.done++)
        {
            const Leaf& l = w.leaf[w.done % LEAVES];
            if (!l.at || !(m.U8(l.at + 4) & 1))
                continue;
            const u32 number = m.U32(l.at + 164), table = m.U32(l.at + 160);
            if (number >= 512)
                continue;
            const u64 bit = 1ull << (number & 63);
            if (Later<M>(w, table, number, l.key))
                continue;
            const u32 row = table + (view * 8 + (number >> 6) + 10) * 8;
            const u64 old = m.U64(row), now = l.seen ? old | bit : old & ~bit;
            if (now != old)
                m.Put64(row, now);
        }
        for (; w.listed != w.grouped; w.listed++)
        {
            Leaf& l = w.leaf[w.listed % LEAVES];
            if (!l.at)
                continue;
            l.at = m.U32(l.at);
            m.Ahead(l.at);
            m.Ahead(l.at + 164);
        }
        for (; w.grouped != w.head; w.grouped++)
        {
            Leaf& l = w.leaf[w.grouped % LEAVES];
            if (m.U8(l.at + 4) & 1)
            {
                l.at = m.U32(l.at + 16) + l.piece * 8;
                m.Ahead(l.at);
            }
            else
                l.at = 0;
        }
    }

    [[gnu::always_inline]] inline float32x4_t Smaller(float32x4_t a, float32x4_t b) { return vbslq_f32(vcltq_f32(a, b), a, b); }

    // Four nodes against the planes: 2 beyond one of them, 1 on one, 0 inside all.
    template<class M> [[gnu::always_inline]] inline uint32x4_t Seen(M m, const Planes& p, const u32* node)
    {
        uint32x4_t beyond[4], on[4];
#pragma GCC unroll 4
        for (u32 i = 0; i < 4; i++)
        {
            const float32x4_t c = m.V4(node[i] + 32);
            const float32x4_t radius = vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u32(vld1q_dup_u32(reinterpret_cast<const u32*>(m.At(node[i] + 48))))));
            const float32x4_t a = vfmaq_laneq_f32(vfmaq_laneq_f32(vfmaq_laneq_f32(p.d[0], p.z[0], c, 2), p.y[0], c, 1), p.x[0], c, 0);
            const float32x4_t b = vfmaq_laneq_f32(vfmaq_laneq_f32(vfmaq_laneq_f32(p.d[1], p.z[1], c, 2), p.y[1], c, 1), p.x[1], c, 0);
            beyond[i] = vcgtq_f32(vnegq_f32(radius), Smaller(a, b));
            on[i] = vcgtq_f32(radius, Smaller(vabsq_f32(a), vabsq_f32(b)));
        }
        const auto any = [](const uint32x4_t (&v)[4]) { return vpmaxq_u32(vpmaxq_u32(v[0], v[1]), vpmaxq_u32(v[2], v[3])); };
        const uint32x4_t out = any(beyond);
        return vbslq_u32(out, vdupq_n_u32(2), vshrq_n_u32(any(on), 31));
    }
}

template<class M> inline bool Native_824F80C0(M m, PPCContext& ctx)
{
    using namespace n_824F80C0;
    const u32 set = ctx.r3.u32, root = ctx.r4.u32, view = ctx.r5.u32, shift = view * 2;
    if (view > 7) [[unlikely]]
        return false;
    if (m.U8(set + 16 + view) == 0)
        return true;
    m.Put8(set + 16 + view, 0);

    const u32 tree = m.U32(root + 72), nodes = m.U32(tree + 16), groups = m.U32(m.U32(set) + 12);
    Work w;
    {
        // The root's answers from above: its parent's, if it has one.
        const i32 parent = i32(m.U32(root + 68));
        u32 above = (m.U8(0x8328BBAC) != 0) | 1 << 2;
        if (const u32 node = nodes + u32(parent) * 80; parent >= 0 && node)
            above = ((m.U16(node + 64) >> shift) & 3) | ((m.U16(node + 66) >> shift) & 3) << 2;
        w.item[0] = { 0, 1ull << 63, root, u32(parent), above };
    }
    u32 count = 1;

    Planes p;
    {
        float32x4_t v[6];
        for (u32 i = 0; i < 6; i++)
            v[i] = m.V4(set + 20 + view * 96 + i * 16);
        const auto turn = [&](u32 k, float32x4_t a, float32x4_t b, float32x4_t c, float32x4_t d)
        {
            const float32x4_t ab = vtrn1q_f32(a, b), ba = vtrn2q_f32(a, b), cd = vtrn1q_f32(c, d), dc = vtrn2q_f32(c, d);
            const auto low = [](float32x4_t x, float32x4_t y) { return vcombine_f32(vget_low_f32(x), vget_low_f32(y)); };
            const auto high = [](float32x4_t x, float32x4_t y) { return vcombine_f32(vget_high_f32(x), vget_high_f32(y)); };
            p.x[k] = low(ab, cd), p.y[k] = low(ba, dc), p.z[k] = high(ab, cd);
            p.d[k] = vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(high(ba, dc)), vdupq_n_u32(0x80000000u)));
        };
        turn(0, v[0], v[1], v[2], v[3]);
        turn(1, v[4], v[5], v[0], v[0]);
    }
    ctx.fpscr.enableFlushMode();

    while (count)
    {
        // The last ones put on the pile; one at a time when it is high, so that it grows no more than the game's.
        const u32 n = count > NARROW ? 1 : count < ROUND ? count : ROUND;
        Item now[ROUND];
        u32 answer[ROUND + 4], halves[ROUND], own[ROUND], test[ROUND + 4], tested[ROUND], tests = 0;
        for (u32 i = 0; i < n; i++)
        {
            const Item& q = now[i] = w.item[--count];
            u32 a = q.above & 3, b = q.above >> 2;
            if (const u32 parent = m.U32(q.node + 68); parent != q.parent) [[unlikely]]
            {
                GN_PATH("a child with another parent");
                const u32 node = m.U32(m.U32(q.node + 72) + 16) + parent * 80;
                const bool has = i32(parent) >= 0 && node;
                a = has ? (m.U16(node + 64) >> shift) & 3 : m.U8(0x8328BBAC) != 0;
                b = has ? (m.U16(node + 66) >> shift) & 3 : 1;
            }
            u32 h = m.U32(q.node + 64); // both halves
            const u32 was = (h >> (16 + shift)) & 3;
            u32 data = (h >> shift) & 3;
            if (b != 1 && b != data)
            {
                h = (h & ~(3u << shift)) | b << shift;
                m.Put16(q.node + 66, u16(h));
                data = b;
            }
            halves[i] = h;
            own[i] = data;
            answer[i] = a != 1 ? a : 2;
            if (a == 1 && data != 2)
                test[tests] = q.node, tested[tests++] = i;
            else if (was == answer[i])
                answer[i] = 4; // nothing changes here or below
        }
        for (u32 i = 0; i < tests; i += 4)
        {
            for (u32 k = tests; k < i + 4; k++)
                test[k] = test[0];
            u32 r[4];
            vst1q_u32(r, Seen(m, p, test + i));
            for (u32 k = i; k < i + 4 && k < tests; k++)
                answer[tested[k]] = r[k - i];
        }
        for (u32 i = 0; i < n; i++)
        {
            const Item& q = now[i];
            const u32 a = answer[i];
            if (a == 4)
                continue;
            const u32 h = (halves[i] & ~(3u << (16 + shift))) | a << (16 + shift);
            if (h != halves[i])
                m.Put16(q.node + 64, u16(h >> 16));
            const u32 first = m.U16(q.node + 4), second = m.U16(q.node + 2);
            if (m.U8(q.node))
            {
                const u32 group = m.U32(groups + second * 8);
                m.Ahead(group);
                w.leaf[w.head++ % LEAVES] = { q.key, group, first, a != 2 };
                continue;
            }
            const u32 parent = (q.node - nodes) / 80, above = a | own[i] << 2;
            const u32 x = nodes + second * 80, y = nodes + first * 80;
            m.Ahead(y), m.Ahead(y + 64), m.Ahead(x), m.Ahead(x + 64);
            w.item[count++] = { q.key | q.bit, q.bit >> 1, x, parent, above };
            w.item[count++] = { q.key, q.bit >> 1, y, parent, above };
        }
        Advance(m, w, view);
    }
    for (u32 i = 0; i < 3; i++)
        Advance(m, w, view);
    return true;
}
