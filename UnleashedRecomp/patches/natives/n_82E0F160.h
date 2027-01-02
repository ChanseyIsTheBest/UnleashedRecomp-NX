// GUEST_NATIVE(82E0F160, "a resource's place by its name", "r9 r10")
// 1. r3 = a std::map by name (+4 its head; a node: +0 less, +4 up, +8 more, +12 the name's address, the byte at +21 says "none"), r4 = where the address of the name looked
//    for lies (0: an empty one). Returns the first node whose name is not less, or the head (lower_bound).
// 2. The resources' data bases, the same names frame after frame; six to ten nodes deep.
// 3. Two waits a node in a row, the node and its name, and a call to compare them byte by byte (82DFAF58).
// 4. All nodes of the way and their names are asked for at once, by the way that the same name took last time. That is a guess and only ever a prefetch, which cannot fault
//    and changes nothing: the search itself reads the tree as it is. Where the guess says nothing both ways down are asked for. Names are compared eight bytes at a time.
// 5. One after the other by nature; only the guess lets the waits overlap.
// 6. Sixteen waits become three or four.
// 7. Refuses nothing.
// 8. Names end with a zero; eight bytes are read only where they stay in the page that the byte looked at lies in. Registers: r9 and r10 are what the last comparison left; none
//    of its five callers reads them (82E0F458 goes on with r3 alone).

namespace n_82E0F160
{
    using namespace guest_native;

    constexpr u32 DEEP = 12;
    struct alignas(128) Way { u32 key; u32 depth; u32 node[DEEP], name[DEEP]; }; // (two lines)
    inline Way g_ways[256]; // (any thread, each word by itself: a mixed up one costs a prefetch)

    inline u32 Get(const u32& x) { return __atomic_load_n(&x, __ATOMIC_RELAXED); }
    inline void Set(u32& x, u32 v) { if (Get(x) != v) __atomic_store_n(&x, v, __ATOMIC_RELAXED); }

    inline u64 Zero(u64 x) { return (x - 0x0101010101010101ull) & ~x & 0x8080808080808080ull; } // (its lowest bit that is set is the first byte that is 0)
    inline bool Near(u32 a) { return (a & 4095) <= 4088; }
    template<class M> inline u64 Eight(M m, u32 a) { return m.Raw64(a); } // (the first byte lowest)
    template<class M> inline u32 Name(M m, u32 holder) { const u32 a = m.U32(holder); return a != 0 ? a : 0x8211C2CCu; } // (the empty name)

    // Whether the name at a comes before the one at b.
    template<class M> inline bool Less(M m, u32 a, u32 b)
    {
        while (Near(a) && Near(b)) [[likely]]
        {
            const u64 x = Eight(m, a), y = Eight(m, b), stop = (x ^ y) | Zero(x);
            if (stop != 0)
            {
                const u32 at = __builtin_ctzll(stop) & 56;
                return u8(x >> at) < u8(y >> at);
            }
            a += 8, b += 8;
        }
        GN_PATH("names at a page's end");
        for (;; a++, b++)
        {
            const u8 x = m.U8(a), y = m.U8(b);
            if (x != y || x == 0)
                return x < y;
        }
    }

    template<class M> inline u32 Key(M m, u32 head, u32 name)
    {
        u32 h = head;
        for (u32 i = 0; i < 8 && Near(name); i++, name += 8)
        {
            const u64 x = Eight(m, name), zero = Zero(x);
            const u64 part = zero == 0 ? x : x & ((zero & -zero) - 1);
            h = __builtin_aarch64_crc32cx(h, part);
            if (zero != 0)
                break;
        }
        return h;
    }
}

template<class M> inline bool Native_82E0F160(M m, PPCContext& ctx)
{
    using namespace n_82E0F160;
    const u32 head = m.U32(ctx.r3.u32 + 4), name = Name(m, ctx.r4.u32), key = Key(m, head, name);
    Way& way = g_ways[key >> 24];
    __builtin_prefetch(&way.name[2]);
    u32 node = m.U32(head + 4), best = head, depth = 0;
    const bool guess = Get(way.key) == key;
    if (guess)
    {
        for (u32 i = 0, n = Get(way.depth); i < n && i < DEEP; i++)
        {
            m.Ahead(Get(way.node[i]));
            m.Ahead(Get(way.name[i]));
        }
    }
    else
    {
        GN_PATH("a name without a guess");
    }
    while (m.U8(node + 21) == 0)
    {
        const u32 less = m.U32(node), more = m.U32(node + 8), here = Name(m, node + 12);
        if (!guess || depth >= DEEP)
        {
            m.Ahead(less);
            m.Ahead(more);
        }
        if (depth < DEEP)
        {
            Set(way.node[depth], node);
            Set(way.name[depth], here);
        }
        depth++;
        if (Less(m, here, name))
            node = more;
        else
            best = node, node = less;
    }
    Set(way.depth, depth < DEEP ? depth : DEEP);
    Set(way.key, key);
    ctx.r3.u64 = best;
    return true;
}
