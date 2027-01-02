// GUEST_NATIVE(82F55CD0, "a keyframed body sent to a place and a turn", " r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13 ")
// 1. hkpKeyFrameUtility::applyHardKeyFrame: r3 = the place to reach, r4 = the turn to reach (a quaternion), f1 = one over the step, r6 = the body. Its velocities become what
//    takes it
//    there in one step. Body: +8 the world, +184 the island (+38: bits 4 and 5 = awake), +208 the motion (+8 its kind, 7 = fixed; +96 centre of mass, +128 turn, +144 centre of
//    mass
//    in the body, +208 velocity, +224 spin). The motion is told through its table: +64 velocity, +68 spin. All of Havok's kinds but the fixed one only store the vector there.
// 2. Once a moving object a step, from the game's own two objects that follow a path and from the figures' bones.
// 3. 36 % waits for the island's pointer and its flag, 10 % for the body's numbers; the rest is vectors turned round and sent through the stack for single numbers, four changes of
//    the flush mode, an arc cosine behind three calls and two calls through the table.
// 4. Different: the body's five lines are read at once at the start; the numbers stay in registers; the arc cosine is written in; the two stores are made here; the second look
//    whether the body is awake is left out when nothing but the first store lies between.
// 5. One body a call, so the vectors are the original's own, in the guest's order of words.
// 6. Counted: 175 instructions and some 230 cycles; the original has about 650 and its calls on top. One of the two waits for the body itself goes, the island's stays.
// 7. Refuses nothing. A sleeping body is woken and a motion of another kind told through the game's own functions, in the original's order.
// 8. Sums, products and fused steps are the original's, one by one, in the flush mode of its vector parts. Its scalar parts run without flush, but none of their numbers can be a
//    denormal: they come from flushed sums, and from roots of those.
//    Registers: none of the three callers reads one after the call.
namespace n_82F55CD0
{
    using namespace guest_native;

    constexpr u32 SET_VELOCITY = 0x82EE2A78, SET_SPIN = 0x82EE2A88;

    // The arc cosine's numbers, from the image (0x8335F678).
    constexpr double P0 = -0x1.b5e55a83a0a62p+4, P1 = 0x1.c9aa7360ad48ap+5, P2 = -0x1.3d82ca9a6da9fp+5, P3 = 0x1.44e1764ec3927p+3, P4 = -0x1.64bbdb5e61e65p-1;
    constexpr double Q0 = -0x1.486c03e2b87ccp+7, Q1 = 0x1.a124f101eb843p+8, Q2 = -0x1.7ddcefc56a848p+8, Q3 = 0x1.2de7c96591c70p+7, Q4 = -0x1.7d2e86ef9861fp+4;
    constexpr double HIGH = 0x0.0p+0, LOW = 0x1.921fb54442d18p+0;

    [[gnu::always_inline]] inline float32x4_t Fma(float32x4_t a, float32x4_t b, float32x4_t c)
    {
        return simde__m128_to_neon_f32(PPCVectorFma(simde__m128_from_neon_f32(a), simde__m128_from_neon_f32(b), simde__m128_from_neon_f32(c)));
    }

    [[gnu::always_inline]] inline float32x4_t Yzxw(float32x4_t v) // words 1, 2, 0, 3
    {
        const float32x4_t wxyz = vextq_f32(v, v, 3);
        return vcombine_f32(vget_low_f32(vextq_f32(v, v, 1)), vrev64_f32(vget_low_f32(wxyz)));
    }

    [[gnu::always_inline]] inline float32x4_t Zxyw(float32x4_t v) { return Yzxw(Yzxw(v)); } // words 2, 0, 1, 3

    [[gnu::always_inline]] inline float Sum(float32x4_t v) { const float32x4_t two = vpaddq_f32(v, v), one = vpaddq_f32(two, two); return vgetq_lane_f32(one, 0); }

    [[gnu::always_inline]] inline float Dot3(float32x4_t a, float32x4_t b) { return Sum(vsetq_lane_f32(0.0f, vmulq_f32(a, b), 3)); }

    // 831B3D58 for 0 <= x < 1: the C library's arc cosine.
    [[gnu::always_inline]] inline double ArcCosine(double x)
    {
        const bool high = x > 0.5;
        const double z = high ? (1.0 - x) * 0.5 : x * x;
        const double y = high ? -(__builtin_sqrt(z) * 2.0) : x;
        const auto fma = [](double a, double b, double c) { return __builtin_fma(a, b, c); };
        const double p = fma(fma(fma(fma(P4, z, P3), z, P2), z, P1), z, P0) * z;
        const double q = fma(fma(fma(fma(z + Q4, z, Q3), z, Q2), z, Q1), z, Q0);
        return (high ? HIGH : LOW) - (p * y / q + y);
    }

    template<class M> [[gnu::always_inline]] inline bool Awake(M m, u32 body, u32 island)
    {
        if (island && (m.U8(island + 38) & 0x30)) [[likely]]
            return true;
        return m.U8(body + 216) == 7 || m.U32(body + 8) == 0;
    }

    template<class M> [[gnu::noinline, gnu::cold]] inline void Wake(M m, PPCContext& ctx, u32 body)
    {
        ctx.r3.u64 = body;
        GN_CALL(m, 82EE1120, ctx);
        ctx.fpscr.enableFlushMode();
    }

    template<class M> [[gnu::noinline, gnu::cold]] inline void TellMotion(M m, PPCContext& ctx, u32 body, u32 target, u32 at, float32x4_t v)
    {
        m.PutV4(at & ~15u, v);
        ctx.r3.u64 = body + 208;
        ctx.r4.u64 = at;
        GN_INDIRECT(m, target, ctx);
        ctx.fpscr.enableFlushMode();
    }
}

template<class M> inline bool Native_82F55CD0(M m, PPCContext& ctx)
{
    using namespace n_82F55CD0;
    const u32 body = ctx.r6.u32, turnAt = ctx.r4.u32 & ~15u;
    const u32 island = m.U32(body + 184);
    u32 table = m.U32(body + 208);
    const float32x4_t centre = m.V4((body + 304) & ~15u), inBody = m.V4((body + 352) & ~15u);
    float32x4_t has = m.V4((body + 336) & ~15u), turn = m.V4(turnAt);
    const float32x4_t place = m.V4(ctx.r3.u32 & ~15u);
    const double rate = ctx.f1.f64;
    const u32 r1 = ctx.r1.u32, frame = r1 - 208;
    ctx.fpscr.enableFlushMode();
    m.PutF32(r1 + 36, float(rate)); // (where the original keeps it: its own word in the caller's frame, which no caller reads)

    // The velocity: the turned centre of mass (2 (c (w w - 1/2) + q (q c) + w q x c)) at the new place, less where it is.
    const float32x4_t w = vdupq_laneq_f32(turn, 3);
    const float32x4_t turnYzx = Yzxw(turn), turnZxy = Zxyw(turn);
    const float32x4_t cross = vsubq_f32(vmulq_f32(turnYzx, Zxyw(inBody)), vmulq_f32(turnZxy, Yzxw(inBody)));
    const float32x4_t scaled = vmulq_f32(inBody, Fma(w, w, vdupq_n_f32(-0.5f)));
    const float32x4_t half = Fma(w, cross, Fma(vdupq_n_f32(Dot3(turn, inBody)), turn, scaled));
    const float32x4_t velocity = vmulq_n_f32(vsubq_f32(vaddq_f32(vaddq_f32(half, half), place), centre), float(rate));

    bool other = false; // somebody else's code ran
    if (!Awake(m, body, island)) [[unlikely]]
    {
        GN_PATH("the body is woken");
        ctx.r1.u32 = frame;
        Wake(m, ctx, body);
        table = m.U32(body + 208);
        other = true;
    }
    if (const u32 target = m.U32(table + 64); target == SET_VELOCITY) [[likely]]
        m.PutV4((body + 416) & ~15u, velocity);
    else
    {
        GN_PATH("a motion of another kind");
        ctx.r1.u32 = frame;
        TellMotion(m, ctx, body, target, frame + 128, velocity);
        other = true;
    }
    if (other) [[unlikely]]
        has = m.V4((body + 336) & ~15u), turn = m.V4(turnAt);

    // The spin: the turn that is left (new times the old one's inverse), made one long, as an axis and an angle.
    const float32x4_t newYzx = other ? Yzxw(turn) : turnYzx, newZxy = other ? Zxyw(turn) : turnZxy;
    const float32x4_t across = vsubq_f32(vmulq_f32(Yzxw(has), newZxy), vmulq_f32(Zxyw(has), newYzx));
    const float32x4_t less = vnegq_f32(Fma(has, vdupq_laneq_f32(turn, 3), vnegq_f32(across)));
    float32x4_t left = vsetq_lane_f32(Sum(vmulq_f32(turn, has)), Fma(turn, vdupq_laneq_f32(has, 3), less), 3);
    left = vmulq_n_f32(left, 1.0f / __builtin_sqrtf(Sum(vmulq_f32(left, left))));
    const float sine = __builtin_sqrtf(Dot3(left, left));
    float32x4_t spin = vdupq_n_f32(0.0f);
    if (sine > 1.1920928955078125e-07f)
    {
        const float cosine = vgetq_lane_f32(left, 3), high = __builtin_fabsf(cosine);
        float angle = high > 0.0f ? 0.0f : 3.1415927410125732f; // (one or more; the second only for a number that is none)
        if (high < 1.0f) [[likely]]
            angle = float(ArcCosine(double(high)));
        angle *= 2.0f;
        spin = vmulq_n_f32(left, 1.0f / sine);
        if (!(cosine >= 0.0f))
            spin = vnegq_f32(spin);
        spin = vmulq_n_f32(spin, float(double(angle) * rate));
    }

    if (other) [[unlikely]]
    {
        if (!Awake(m, body, m.U32(body + 184)))
            Wake(m, ctx, body);
        table = m.U32(body + 208);
    }
    if (const u32 target = m.U32(table + 68); target == SET_SPIN) [[likely]]
        m.PutV4((body + 432) & ~15u, spin);
    else
    {
        ctx.r1.u32 = frame;
        TellMotion(m, ctx, body, target, frame + 96, spin);
    }
    ctx.r1.u32 = r1;
    return true;
}
