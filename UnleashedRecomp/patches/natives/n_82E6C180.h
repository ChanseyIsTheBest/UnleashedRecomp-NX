// GUEST_NATIVE(82E6C180, "the units that run one after the other", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13")
// 1. r3 = the manager of a part of the game, r4 = what its units are told (time passed; +8 the group's name). Every unit of the group's lists that is not asleep gets its
//    class's fourth function (UpdateSerial) called.
// 2. Once a frame, some hundred units in a few rings.
// 3. Nine tenths of its own time are four waits for memory for every unit: link, unit, class, function.
// 4. The next three units are made ready while one is at work (unit_list.h).
// 5. The order of the calls and every look at the ring behind a call are the original's: units put in or take out others.
// 6. About 440 cycles for a unit become some 120.
// 7. Refuses nothing.
// 8. No arithmetic. Registers: 824F0AB0, 824F1880 and 824EC420 read none afterwards (they are what the last unit left, and the unit is the same).

#include "unit_list.h"

template<class M> inline bool Native_82E6C180(M m, PPCContext& ctx)
{
    using namespace unit_list;
    const u32 manager = ctx.r3.u32, told = ctx.r4.u32;
    ctx.r1.u32 -= 144;
    const u32 group = Group(m, ctx, manager, told), lists = m.U32(group + 20);
    const u32 count = lists != 0 ? u32(i32(m.U32(group + 24) - lists) / 12) : 0;
    for (u32 i = 0; i < count; i++)
        Each(m, ctx, m.U32(m.U32(group + 20) + i * 12 + 4), told, 12);
    ctx.r1.u32 += 144;
    return true;
}
