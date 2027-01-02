// GUEST_NATIVE(82E1BD30, "a bundle's parts drawn", "")
// 1. CBundle::Render: r3 = the bundle (+12 to +16 its parts, 8 bytes each: a pointer and its count), r4, r5, r6 handed on to each part's second virtual function if the
//    part is switched on (+4, 82E1A4F8 written in).
// 2. A few to some hundred parts, each drawn in some thousand instructions.
// 3. Three quarters of it waits: 24 % for the part's first line, 38 % for its table of functions, 12 % for what lies between; each part's were thrown out while the ones
//    before were drawn.
// 4. A part's lines are asked for three parts early, its table two, the host's entry for its function one: each has come before the next needs it.
// 5. The parts go in order, one at a time; list and end are read again after every call, as in the original, and only what is read then is used.
// 6. Two waits of a hundred cycles and more go for each part but the first two.
// 7. Nothing. 8. No arithmetic.
// Registers: r3 stays what the last part left, the others are the last call's too.

template<class M> inline bool Native_82E1BD30(M m, PPCContext& ctx)
{
    using namespace guest_native;
    const u32 bundle = ctx.r3.u32, a = ctx.r4.u32, b = ctx.r5.u32, c = ctx.r6.u32;
    u32 at = m.U32(bundle + 12);
    const auto askPart = [m](u32 place)
    {
        const u32 part = m.U32(place);
        m.Ahead(part);
        m.Ahead(part + 128);
    };
    if (const u32 count = (m.U32(bundle + 16) - at) >> 3; count > 1)
    {
        askPart(at + 8);
        if (count > 2)
            askPart(at + 16);
    }

    for (u32 end; (end = m.U32(bundle + 16)) != at; at += 8)
    {
        const u32 left = (end - at) >> 3, part = m.U32(at);
        if (left > 3)
            askPart(at + 24);
        ctx.r3.u64 = part;
        if (m.U8(part + 4) == 0)
            continue;
        const u32 function = m.U32(m.U32(part) + 4);
        if (left > 2)
            m.Ahead(m.U32(m.U32(at + 16)) + 4);
        if (left > 1)
            __builtin_prefetch(&PPC_LOOKUP_FUNC(m.base, m.U32(m.U32(m.U32(at + 8)) + 4)));
        ctx.r4.u64 = a;
        ctx.r5.u64 = b;
        ctx.r6.u64 = c;
        GN_INDIRECT(m, function, ctx);
    }
    return true;
}
