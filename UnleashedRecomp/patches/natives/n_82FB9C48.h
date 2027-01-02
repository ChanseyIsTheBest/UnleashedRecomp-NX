// GUEST_NATIVE(82FB9C48, "all animation controls of a skeleton stepped (82FBCF80)", " r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 ")
// 1. hkaAnimatedSkeleton::stepDeltaTime: r3 = the skeleton (+16 its controls, +20 how many), f1 = the step. Each control's update (its fourth virtual function) is the Havok
//    default, 82FBCF80, and written in here: +8 the local time is moved by step * speed (+64) and wrapped at the animation's length less what is cropped (+124, +128; the length
//    is two pointers away: +40 the binding, its first word the animation, +12 there), with the overflows counted (+68, +72, +76 their limit); +116 the way through an ease-in
//    or ease-out (+120: 0 in, 1 is in, 2 out, 3 is out; +112 its speed); +12 the weight: +60 times the ease curve (four numbers at +80 or +96). Listeners (+132, +136) are
//    called for a wrap and at the end of an ease.
// 2. Some hundred controls a frame in few skeletons: every animation a figure can play has one, mostly with weight 0.
// 3. 82FBCF80: 85 % waits for two lines, the binding's first word and the animation's length. Both are read for nothing but the length.
// 4. Different: one walk over the list with the three steps of that chain asked for nine, six and three controls ahead; the update written in, with one store of the time
//    and one of the weight where the original has three, and no frame, no call and no look-up for a control.
// 5. The controls go in order, one at a time (a listener may look at any). The list is read again after each call to somebody else.
// 6. Estimated from the code: about 90 cycles a control against 110 of work and some 400 of waiting.
// 7. Refuses a skeleton when Havok's timer stream is on (it writes the time into it; a release game has none).
// 8. The steps are the original's: products and sums rounded one by one, the four fused ones in double. Denormals kept. What a listener can see (the time, the counts) is stored
//    before it is called.
//    Registers: it returns nothing and is called through the table of functions only, so nobody reads any.
namespace n_82FB9C48
{
    using namespace guest_native;

    constexpr u32 DEFAULT_UPDATE = 0x82FBCF80;

    [[gnu::always_inline]] inline float Fused(float a, double b, float c) { return float(__builtin_fma(double(a), b, double(c))); }

    // A control's listeners: [0] overflows, [1] underflows, [2] eased in, [3] eased out. Number 4: in or out by the state at the time of the call.
    template<class M> [[gnu::noinline, gnu::cold]] inline void Tell(M m, PPCContext& ctx, u32 control, double step, u32 what, i32 count)
    {
        for (u32 i = 0; i32(i) < i32(m.U32(control + 136)); i++)
        {
            const u32 listener = m.U32(m.U32(control + 132) + 4 * i);
            u32 entry = what;
            if (what == 4)
                entry = m.U32(control + 120) <= 1 ? 2 : 3;
            ctx.r3.u64 = listener;
            ctx.r4.u64 = control;
            ctx.f1.f64 = step;
            if (what < 2)
                ctx.r6.s64 = count;
            GN_INDIRECT(m, m.U32(m.U32(listener) + 4 * entry), ctx);
        }
    }

    // The time left the animation: how often, and where it is now.
    template<class M> [[gnu::noinline, gnu::cold]] inline float Wrap(M m, u32 control, float time, float length, i32& loops)
    {
        if (time > length)
        {
            const double turns = float(time / length);
            const i32 n = turns > double(INT_MAX) ? INT_MAX : simde_mm_cvttsd_si32(simde_mm_load_sd(&turns));
            m.Put32(control + 68, m.U32(control + 68) + u32(n));
            loops = n;
            const float rest = float(-__builtin_fma(double(float(double(n))), double(length), -double(time)));
            return rest >= 0.0f ? rest : 0.0f;
        }
        const double turns = -double(float(time / length));
        const i32 n = turns > double(INT_MAX) ? INT_MAX : simde_mm_cvttsd_si32(simde_mm_load_sd(&turns));
        const i32 back = i32(u32(n) + 1);
        m.Put32(control + 72, m.U32(control + 72) + u32(back));
        loops = i32(~u32(n));
        const float rest = Fused(float(double(back)), length, time);
        return float(rest - length) >= 0.0f ? length : rest;
    }

    // 82FBCF80 for one control. True: somebody else's code ran.
    template<class M> [[gnu::always_inline]] inline bool Update(M m, PPCContext& ctx, u32 control, double step)
    {
        const float32x4_t ease = m.V4(control + 112), play = m.V4(control + 60); // ease speed, its way, its state, crop at the start; full weight, speed, turns, turns back
        const float crop = vgetq_lane_f32(ease, 3);
        float length = 3.402820018375656e+38f;
        if (const u32 binding = m.U32(control + 40)) [[likely]]
            if (const u32 animation = m.U32(binding)) [[likely]]
            {
                const float left = float(float(m.F32(animation + 12) - m.F32(control + 128)) - crop);
                length = -left >= 0.0f ? 0.0f : left;
            }
        float time = float(m.F32(control + 8) - crop);
        if (time < 0.0f)
            time = 0.0f;
        if (length == 0.0f) [[unlikely]]
        {
            GN_PATH("an animation without length");
            m.PutF32(control + 8, float(crop + time));
            return false;
        }

        i32 loops = 0;
        time = Fused(vgetq_lane_f32(play, 1), step, time);
        if (time > length || time < 0.0f) [[unlikely]]
        {
            GN_PATH("the time wraps");
            time = Wrap(m, control, time, length, loops);
        }
        if (const u32 limit = m.U32(control + 76); i32(limit) > 0) [[unlikely]]
        {
            GN_PATH("a limit of turns");
            if (m.U32(control + 68) >= limit)
                time = length, m.Put32(control + 64, 0);
            else if (m.U32(control + 72) >= limit + 1)
                time = 0.0f, m.Put32(control + 64, 0);
        }

        bool eased = false;
        float t = vgetq_lane_f32(ease, 1);
        u32 state = vgetq_lane_u32(vreinterpretq_u32_f32(ease), 2);
        if (t < 1.0f)
        {
            t = Fused(vgetq_lane_f32(ease, 0), __builtin_fabs(step), t);
            if (!(t < 1.0f)) [[unlikely]]
            {
                GN_PATH("an ease ends");
                t = 1.0f;
                state = state == 0 ? 1 : 3;
                m.Put32(control + 120, state);
                eased = true;
            }
            m.PutF32(control + 116, t);
        }

        // a (1 - t)^3 + b 3 t (1 - t)^2 + c 3 t^2 (1 - t) + d t^3, in the original's steps.
        const float32x4_t curve = m.V4(control + (state <= 1 ? 80 : 96));
        const float a = vgetq_lane_f32(curve, 0), b = vgetq_lane_f32(curve, 1), d = vgetq_lane_f32(curve, 3);
        const float32x4_t three = vmulq_n_f32(curve, 3.0f);
        const float a3 = vgetq_lane_f32(three, 0), b3 = vgetq_lane_f32(three, 1), c3 = vgetq_lane_f32(three, 2);
        const float t2 = t * t, t3 = t2 * t;
        const float square = float(-__builtin_fma(double(b), 6.0, -double(a3))) + c3;
        const float cube = float(float(b3 - a) - c3) + d;
        float weight = Fused(cube, t3, float(square * t2));
        weight = Fused(float(b3 - a3), t, weight);
        m.PutF32(control + 12, float(float(weight + a) * vgetq_lane_f32(play, 0)));

        if ((loops != 0 || eased) && i32(m.U32(control + 136)) > 0) [[unlikely]]
        {
            GN_PATH("listeners told");
            m.PutF32(control + 8, time);
            if (loops != 0)
                Tell(m, ctx, control, step, loops > 0 ? 0 : 1, loops > 0 ? loops : i32(0u - u32(loops)));
            if (eased)
                Tell(m, ctx, control, step, 4, 0);
            ctx.fpscr.disableFlushMode();
            m.PutF32(control + 8, float(m.F32(control + 124) + m.F32(control + 8)));
            return true;
        }
        m.PutF32(control + 8, float(crop + time));
        return false;
    }
}

template<class M> inline bool Native_82FB9C48(M m, PPCContext& ctx)
{
    using namespace n_82FB9C48;
    const u32 skeleton = ctx.r3.u32;
    const double step = ctx.f1.f64;
    if (const u32 stream = m.U32(m.U32(ctx.r13.u32) + 24); m.U32(stream + 4) < m.U32(stream + 12)) [[unlikely]]
    {
        GN_PATH("the timer stream is on");
        return false;
    }

    ctx.fpscr.disableFlushMode();
    const u32 r1 = ctx.r1.u32;
    i32 count = i32(m.U32(skeleton + 20));
    u32 list = m.U32(skeleton + 16);
    const auto askControl = [m](u32 control) { m.Ahead(control); m.Ahead(control + 64); m.Ahead(control + 128); };
    const auto askBinding = [m](u32 control) { m.Ahead(m.U32(control + 40)); };
    const auto askLength = [m](u32 control) { if (const u32 binding = m.U32(control + 40)) m.Ahead(m.U32(binding) + 12); };

    // The first nine, in the same three steps.
    const i32 first = count < 9 ? count : 9;
    for (i32 i = 0; i < first; i++)
        askControl(m.U32(list + 4 * i));
    for (i32 i = 0; i < first && i < 6; i++)
        askBinding(m.U32(list + 4 * i));
    for (i32 i = 0; i < first && i < 3; i++)
        askLength(m.U32(list + 4 * i));

    for (i32 i = 0; i < count; i++)
    {
        const u32 control = m.U32(list + 4 * i);
        if (i + 9 < count)
            askControl(m.U32(list + 4 * i + 36));
        if (i + 6 < count)
            askBinding(m.U32(list + 4 * i + 24));
        if (i + 3 < count)
            askLength(m.U32(list + 4 * i + 12));

        const u32 update = m.U32(m.U32(control) + 12);
        if (update == DEFAULT_UPDATE) [[likely]]
        {
            ctx.r1.u32 = r1 - 288;
            if (!Update(m, ctx, control, step)) [[likely]]
                continue;
        }
        else
        {
            GN_PATH("a control of another kind");
            ctx.r1.u32 = r1 - 144;
            ctx.r3.u64 = control;
            ctx.f1.f64 = step;
            GN_INDIRECT(m, update, ctx);
            ctx.fpscr.disableFlushMode();
        }
        count = i32(m.U32(skeleton + 20));
        list = m.U32(skeleton + 16);
    }
    ctx.r1.u32 = r1;
    return true;
}
