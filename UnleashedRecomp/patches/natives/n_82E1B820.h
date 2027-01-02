// GUEST_NATIVE(82E1B820, "the scene graph's walk", " r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13 ")
// 1. Brings a node and everything below it up to date. r3 = the node, r4 = the phase it shall have (always 1), r5 = its parent, r7 = its parent changed, f1 = the time step.
//    Node: +12 and +16 its children, +28 and +32 its listeners, +44 and +48 a map with more, +52 how often it changed, +56 and +57 the phases of the node and of what is below,
//    +58 flags (1 stands for its parent, 2 takes none), +60 children wait to come or go, +61 being walked. Virtual: +4 the update, +12 its matrix. A listener: +4 the change it
//    has seen, virtual +4 tells it. r3 = 1 when something was not ready.
// 2. Once a frame for each graph, some thousand nodes; most have a child or a listener or two. Nearly all time goes to nodes that did not change, for want of memory.
// 3. Here: waiting for the children's array, the child, the listeners' array and the listener, one after the other at every node; and a call a node for a matrix that mostly nobody takes.
// 4. Different: a node's arrays are asked for while the child before it is walked, its first child and listener when it is entered; the matrix is fetched only for a listener that
//    is told; both functions and the map's step in one, with one frame.
// 5. The order of all calls is the game's: an update may do anything, so nothing read before a call is used after it, but to ask for memory.
// 6. Not timed. Counted: 63 instructions for a quiet node with nothing below it against 102 and a call through a pointer. 7. Refuses nothing. 8. No numbers of its own.
//    Registers: 82E1B9C0 (its tail call) and itself take r3; none of the callers behind it reads another.
namespace n_82E1B820
{
    using namespace guest_native;

    constexpr u32 WATCHED = 0x83396E4C, WATCHER = 0x83396E50; // a byte: every update is announced to the object, before (+4) and after (+12)

    template<class M> struct Job { M m; PPCContext& ctx; double step; u32 phase; };

    template<class M> [[gnu::noinline, gnu::cold]] inline void Announce(M m, PPCContext& ctx, u32 method)
    {
        GN_PATH("updates are watched");
        const u32 watcher = m.U32(WATCHER);
        ctx.r3.u64 = watcher;
        GN_INDIRECT(m, m.U32(m.U32(watcher) + method), ctx);
    }

    // The matrices that are only a place, by the method that names it: 0 for any other method.
    [[gnu::always_inline]] inline u32 Place(u32 method, u32 node)
    {
        switch (method)
        {
        case 0x82E329C8: case 0x8246C608: return node + 160;
        case 0x824907E8: return node + 176;
        case 0x82A8F590: return node + 192;
        case 0x82449AD0: return 0x833971A0;
        }
        return 0;
    }

    // True when the listener was not ready.
    template<class M> [[gnu::noinline]] inline bool Tell(const Job<M>& j, u32 listener, u32 changes, u64 matrix)
    {
        const M m = j.m;
        PPCContext& ctx = j.ctx;
        ctx.r3.u64 = listener, ctx.r4.u64 = matrix, ctx.f1.f64 = j.step;
        GN_INDIRECT(m, m.U32(m.U32(listener) + 4), ctx);
        if (ctx.r3.u32)
            return true;
        m.Put32(listener + 4, changes);
        return false;
    }

    template<class M> [[gnu::noinline]] inline bool TellMap(const Job<M>& j, u32 head, u32 changes, u64 matrix)
    {
        const M m = j.m;
        bool failed = false;
        for (u32 at = m.U32(head); at != head;)
        {
            const u32 listener = m.U32(at + 16);
            if (m.U32(listener + 4) != changes)
                failed |= Tell(j, listener, changes, matrix);
            // 830C8360: the next one in order.
            if (m.U8(at + 25))
                continue;
            u32 next = m.U32(at + 8);
            if (m.U8(next + 25) == 0)
            {
                for (u32 left = m.U32(next); m.U8(left + 25) == 0; left = m.U32(left))
                    next = left;
                at = next;
                continue;
            }
            for (next = m.U32(at + 4); m.U8(next + 25) == 0 && m.U32(next + 8) == at; next = m.U32(next + 4))
                at = next;
            at = next;
        }
        return failed;
    }

    template<class M> [[gnu::always_inline]] inline void AskArrays(M m, u32 node)
    {
        m.Ahead(m.U32(node + 12));
        m.Ahead(m.U32(node + 28));
    }

    template<class M> [[gnu::always_inline]] inline void AskNode(M m, u32 node)
    {
        m.Ahead(node);
        m.Ahead(node + 56);
    }

    template<class M> [[gnu::noinline]] inline bool Walk(const Job<M>& j, u32 node, u32 parent, bool changed)
    {
        const M m = j.m;
        PPCContext& ctx = j.ctx;
        const u32 phase = j.phase;
        const guest_native::Memory n = { m.At(node) }; // the node's own fields, to read
        if (const u32 child = n.U32(12); child != n.U32(16))
            AskNode(m, m.U32(child));
        if (const u32 listener = n.U32(28); listener && listener != n.U32(32))
            m.Ahead(m.U32(listener));

        bool failed = false;
        if (changed || n.U8(56) != phase)
        {
            if (!(n.U8(58) & 1))
            {
                if (m.U8(WATCHED)) [[unlikely]]
                    Announce(m, ctx, 4);
                ctx.r3.u64 = node, ctx.r4.u64 = n.U8(58) & 2 ? 0 : parent, ctx.f1.f64 = j.step;
                GN_INDIRECT(m, m.U32(n.U32(0) + 4), ctx);
                if (ctx.r3.u32 == 0)
                    m.Put8(node + 56, u8(phase));
                else
                    failed = true;
                if (m.U8(WATCHED)) [[unlikely]]
                    Announce(m, ctx, 12);
                m.Put32(node + 52, n.U32(52) + 1);
                changed = true;
            }
            m.Put8(node + 57, 0);
        }

        // 82E1AB08: the listeners that have not seen the last change.
        {
            const u32 method = m.U32(n.U32(0) + 12);
            u64 matrix = Place(method, node);
            if (!matrix) [[unlikely]]
            {
                GN_PATH("a matrix that has to be worked out");
                ctx.r3.u64 = node, ctx.f1.f64 = j.step;
                GN_INDIRECT(m, method, ctx);
                matrix = ctx.r3.u64;
            }
            const u32 changes = n.U32(52);
            u32 begin = n.U32(28), count = begin ? u32(i32(n.U32(32) - begin) >> 2) : 0;
            for (u32 i = 0; i < count; i++)
            {
                const u32 listener = m.U32(begin + i * 4);
                if (i + 1 < count)
                    m.Ahead(m.U32(begin + i * 4 + 4));
                if (m.U32(listener + 4) == changes)
                    continue;
                failed |= Tell(j, listener, changes, matrix);
                begin = n.U32(28), count = begin ? u32(i32(n.U32(32) - begin) >> 2) : 0;
            }
            if (n.U32(48)) [[unlikely]]
            {
                GN_PATH("a node with a map of listeners");
                failed |= TellMap(j, n.U32(44), changes, matrix);
            }
        }

        if (n.U8(57) == phase)
            return failed;
        const u32 above = n.U8(58) & 1 ? parent : node, end = n.U32(16);
        u32 at = n.U32(12);
        bool ready = true;
        if (at != end)
        {
            m.Put8(node + 61, 1);
            u32 child = m.U32(at);
            AskArrays(m, child);
            if (at + 4 != end)
                AskNode(m, m.U32(at + 4));
            for (;;)
            {
                // The next one's arrays, and the lines of the one after it.
                if (at + 4 != end)
                {
                    AskArrays(m, m.U32(at + 4));
                    if (at + 8 != end)
                        AskNode(m, m.U32(at + 8));
                }
                if (Walk(j, child, above, changed))
                    ready = false;
                at += 4;
                if (at == end)
                    break;
                child = m.U32(at);
            }
        }
        if (ready)
            m.Put8(node + 57, u8(phase));
        else
            failed = true;
        const u32 waiting = n.U8(60);
        m.Put8(node + 61, 0);
        if (waiting) [[unlikely]]
        {
            GN_PATH("children come or go");
            ctx.r3.u64 = node;
            GN_CALL(m, 82E1B5D0, ctx);
        }
        return failed;
    }
}

template<class M> inline bool Native_82E1B820(M m, PPCContext& ctx)
{
    using namespace n_82E1B820;
    const Job<M> j = { m, ctx, ctx.f1.f64, ctx.r4.u32 };
    const u64 r1 = ctx.r1.u64;
    ctx.r1.u64 = ctx.r1.u32 - 336; // the frames of both functions: no callee gets a pointer into them
    const bool failed = Walk(j, ctx.r3.u32, ctx.r5.u32, ctx.r7.u8 != 0);
    ctx.r1.u64 = r1;
    ctx.r3.u64 = failed;
    return true;
}
