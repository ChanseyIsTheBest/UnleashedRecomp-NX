#pragma once

// Shared by n_82E6C0B8.h and n_82E6C180.h (guest_native.h is included before): a list of the game's units (Hedgehog::Universe::CUpdateUnit), one after the other.
// A link of the ring: +0 the next, +8 the unit. A unit: +0 its class, +8 and +36 a byte each that says "not now".

namespace unit_list
{
    using namespace guest_native;

    // Every unit costs four waits in a row: its link, the unit, its class, the function's place in the port's table. So while one is at work the next three are made
    // ready, each one step further. All is read from the ring as it is now, before the unit runs: what a unit changes in the ring is seen, and nothing of this is kept.
    template<class M> [[gnu::always_inline]] inline void Ready(M m, u32 link, u32 end, u32 slot)
    {
        const auto known = [](u32 table) { return table - 0x82000000u < 0x02000000u; }; // (a class lies in the program; only then is it looked into)
        const u32 first = m.U32(link);
        if (first == end)
            return;
        if (const u32 table = m.U32(m.U32(first + 8)); known(table))
            __builtin_prefetch(m.base + PPC_IMAGE_BASE + PPC_IMAGE_SIZE + uint64_t(u32(m.U32(table + slot) - PPC_CODE_BASE)) * 2, 0, 3);
        const u32 second = m.U32(first);
        if (second == end)
            return;
        m.Ahead(m.U32(m.U32(second + 8)) + slot);
        const u32 third = m.U32(second);
        if (third == end)
            return;
        const u32 unit = m.U32(third + 8);
        m.Ahead(unit);
        m.Ahead(unit + 36);
        m.Ahead(unit + 200); // (what most of them look at first)
        m.Ahead(m.U32(third));
    }

    // Calls a function of every unit's class (slot: where its address lies there) with what is told to all.
    template<class M> inline void Each(M m, PPCContext& ctx, u32 end, u32 told, u32 slot)
    {
        for (u32 link = m.U32(end); link != end; link = m.U32(link))
        {
            Ready(m, link, end, slot);
            const u32 unit = m.U32(link + 8);
            if ((m.U8(unit + 8) | m.U8(unit + 36)) != 0)
                continue;
            ctx.r3.u64 = unit;
            ctx.r4.u64 = told;
            GN_INDIRECT(m, m.U32(m.U32(unit) + slot), ctx);
        }
    }

    // 82E6BFF0: the group of a name among the manager's (+4). Its lists: +20 the first, 12 bytes each, +24 behind the last.
    template<class M> inline u32 Group(M m, PPCContext& ctx, u32 manager, u32 told)
    {
        ctx.r3.u64 = ctx.r1.u32 + 80;
        ctx.r4.u64 = manager + 4;
        ctx.r5.u64 = told + 8;
        GN_CALL(m, 82E6BFF0, ctx);
        return m.U32(ctx.r1.u32 + 80);
    }
}
