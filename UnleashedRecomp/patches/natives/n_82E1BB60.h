// GUEST_NATIVE(82E1BB60, "a scene node's matrix in the world", "r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13")
// 1. r3 = the node (+96 its matrix in its parent, +160 in the world), r4 = the parent or 0. World = own matrix x the parent's, which the parent's fourth virtual function
//    gives (82E329C8: its +160; four other classes have their own). Returns 0.
// 2. Some hundred nodes a frame, one after the other, nearly all with a parent of a known class.
// 3. A quarter waits behind the call through the parent's table of functions, a quarter for the node's own matrix; the rest is sixteen dot products one by one,
//    their shuffles, and the way over the stack.
// 4. The five known functions are asked by their address and written in; the node's lines are asked for before the parent is looked at; a row of the product is a sum of
//    the parent's rows, no shuffles; straight to its place.
// 5. All loads before the first store. Each sum is (x + y) + (z + w), as the dot product adds.
// 6. About 250 instructions become 70, and one wait instead of three: half of 0.11 ms.
// 7. A node that does not lie at 16 bytes (none does): the original does it.
// 8. Single precision, denormals to zero (the vector mode, which stays on as the original leaves it), nothing fused.
// Registers: only called through pointers, so nobody can count on more than r3.

namespace n_82E1BB60
{
    using namespace guest_native;

    // Where a parent keeps its matrix; 0: ask it.
    inline u32 MatrixOf(u32 function, u32 parent)
    {
        switch (function)
        {
        case 0x82E329C8:
        case 0x8246C608:
            return parent + 160;
        case 0x824907E8:
            return parent + 176;
        case 0x82A8F590:
            return parent + 192;
        case 0x8313A398:
            return parent + 96;
        case 0x82449AD0:
            return 0x833971A0; // (one that moves nothing)
        default:
            return 0;
        }
    }
}

template<class M> inline bool Native_82E1BB60(M m, PPCContext& ctx)
{
    using namespace n_82E1BB60;
    const u32 node = ctx.r3.u32, parent = ctx.r4.u32, own = node + 96, world = node + 160;
    if ((node & 15) != 0) [[unlikely]]
    {
        GN_PATH("left to the original");
        return false;
    }
    m.Ahead(own);
    m.Ahead(own + 48);
    m.Ahead(world + 48);
    if (parent == 0)
    {
        const uint8x16_t a = m.Raw128(own), b = m.Raw128(own + 16), c = m.Raw128(own + 32), d = m.Raw128(own + 48);
        m.PutRaw128(world, a), m.PutRaw128(world + 16, b), m.PutRaw128(world + 32, c), m.PutRaw128(world + 48, d);
        ctx.r3.u64 = 0;
        return true;
    }

    const u32 function = m.U32(m.U32(parent) + 12);
    u32 over = MatrixOf(function, parent);
    if (over == 0) [[unlikely]]
    {
        GN_PATH("a parent of another class");
        ctx.r3.u64 = parent;
        GN_INDIRECT(m, function, ctx);
        over = ctx.r3.u32;
    }
    over &= ~15u;

    ctx.fpscr.enableFlushMode();
    const float32x4_t a = m.V4(over), b = m.V4(over + 16), c = m.V4(over + 32), d = m.V4(over + 48);
    const float32x4_t rows[4] = { m.V4(own), m.V4(own + 16), m.V4(own + 32), m.V4(own + 48) };
    const auto row = [&](float32x4_t r)
    {
        return vaddq_f32(vaddq_f32(vmulq_laneq_f32(a, r, 0), vmulq_laneq_f32(b, r, 1)), vaddq_f32(vmulq_laneq_f32(c, r, 2), vmulq_laneq_f32(d, r, 3)));
    };
    const float32x4_t first = row(rows[0]), second = row(rows[1]), third = row(rows[2]), fourth = row(rows[3]);
    m.PutV4(world, first);
    m.PutV4(world + 16, second);
    m.PutV4(world + 32, third);
    m.PutV4(world + 48, fourth);
    ctx.r3.u64 = 0;
    return true;
}
