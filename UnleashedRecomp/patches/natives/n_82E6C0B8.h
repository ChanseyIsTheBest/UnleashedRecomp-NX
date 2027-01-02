// GUEST_NATIVE(82E6C0B8, "the units that may run side by side", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13")
// 1. As 82E6C180 (n_82E6C180.h), for the third function of a unit's class (UpdateParallel): a list for each of the manager's workers (+16: +8 the first, +12 behind the last, 16
//    bytes each), worked through here one after the other; 82E6E318 and 82E6E368 say before and after each list whose it is.
// 2. Once a frame, a few lists, some hundred units.
// 3. to 8. as there. Registers: 824EC3B8 is the only caller and reads none afterwards, nor do its twelve.

#include "unit_list.h"

template<class M> inline bool Native_82E6C0B8(M m, PPCContext& ctx)
{
    using namespace unit_list;
    const u32 manager = ctx.r3.u32, told = ctx.r4.u32;
    const auto workers = [&]()
    {
        const u32 all = m.U32(manager + 16), first = m.U32(all + 8);
        return first != 0 ? u32(i32(m.U32(all + 12) - first) >> 4) : 0;
    };
    ctx.r1.u32 -= 144;
    const u32 group = Group(m, ctx, manager, told);
    u32 i = 0;
    if (workers() != 0) do
    {
        ctx.r3.u64 = i;
        GN_CALL(m, 82E6E318, ctx);
        Each(m, ctx, m.U32(m.U32(group + 20) + i * 12 + 4), told, 8);
        GN_CALL(m, 82E6E368, ctx);
    } while (++i < workers());
    ctx.r1.u32 += 144;
    return true;
}
