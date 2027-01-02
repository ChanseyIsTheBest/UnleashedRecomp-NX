// GUEST_NATIVE(830C28C8, "a menu picture's part of its texture", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13")
#pragma once
// 830C28C8 (with 830C2648, the C library's modf 831B4AF0, 830C73E0 and 830C73F0 written in): r3 a cast of the HUD or a menu (Chao's CSD), r4 its node,
// r5 the project. The cast's picture number (+64, a float) is a + 10000 b + t: picture a, going over to picture b by t. Each picture of the node is the number
// of a crop: a texture and a rectangle in it. The rectangle between the two goes to the texture coordinates of the cast's four corners, in both of its
// vertex lists, turned round left to right or top to bottom by the node's flags 0x400 and 0x800; the texture's number goes to +148.
//   Node: +4 kind (1: a picture), +56 flags, +60 how many pictures, +64 -> their crops' numbers. Project: +32 -> crops of 20 bytes (texture, left, top,
//   right, bottom). Cast: +136 quads, +140, +144 -> two vertex lists (20 bytes each, +12 the coordinates), +148 -> textures, +316 lists from the heap; room
//   for one quad lies in the cast (+152, +232, +312).
// Real calls: one for each picture of the HUD whose number moved.
// Where the time went: spread out. modf, which reads the processor's rounding mode twice and sets it twice; a loop over the two corners through the stack;
// sixteen single stores, each after a new load of the list's address, then all read back (out of the store buffer) and copied.
// Different: a number cut off is one instruction; the four sides are one sum of vectors; eight stores of a corner each, nothing read back.
// Independent: all. Expected: 30 % (some 90 cycles), and modf's own time on top.
// Refuses: a cast that changes from a picture to none or back (its lists have to be made over: rare), and a number beyond 2^30.
// Exact: fused sums in double and then rounded, as the original's code has it here, so the same bits; the cut is modf's (its rounding mode is fixed in the
// image, 0x8335F74C, towards zero), with its sign of a zero. Registers: both callers (830C3780, 830C4D20) go on with calls that take r3 alone or r3 to
// r6 set anew, or return to 830C38A0, which reads none.
namespace n_830C28C8
{
    constexpr u32 CROP = 20, VERTEX = 20;
}

template<class M>
inline bool Native_830C28C8(M m, PPCContext& ctx)
{
    using namespace n_830C28C8;
    const u32 cast = ctx.r3.u32, node = ctx.r4.u32, project = ctx.r5.u32;
    if (m.U32(node + 4) != 1)
        return true;
    m.Ahead(cast + 140);

    const double number = m.F32(cast + 64);
    if (!(__builtin_fabs(number) < 1073741824.0)) [[unlikely]]
        return false;
    ctx.fpscr.disableFlushMode();
    const double whole = __builtin_trunc(number);
    const i32 both = i32(float(whole)), picture = both % 10000, next = both / 10000, pictures = i32(m.U32(node + 60));
    const i32 crop = picture >= 0 && picture < pictures ? i32(m.U32(m.U32(node + 64) + u32(picture) * 4)) : -1;
    const u32 crops = m.U32(project + 32), here = crops + u32(crop) * CROP;
    u32 corners = m.U32(cast + 140);
    const u32 textures = m.U32(cast + 148);

    if (crop < 0 || here == 0)
    {
        // No picture: no coordinates.
        if (corners == 0)
        {
            GN_PATH("a cast's first time, without a picture");
            m.Put32(cast + 148, 0);
            m.Put32(cast + 140, cast + 152);
            m.Put32(cast + 144, cast + 232);
            m.Put32(cast + 136, 1);
            m.Put32(cast + 316, 0);
            return true;
        }
        return textures == 0;
    }
    if (corners != 0 && textures == 0)
        return false;

    u64 leftTop, rightBottom; // (in the game's byte order)
    if (const double rest = number - whole; rest == 0.0 && next >= pictures)
    {
        leftTop = m.Raw64(here + 4);
        rightBottom = m.Raw64(here + 12);
    }
    else
    {
        // left and right: here * (1 - t) + there * t with the second product rounded; top and bottom: with the first one rounded.
        const u32 there = crops + m.U32(m.U32(node + 64) + u32(next) * 4) * CROP;
        const float t = float(__builtin_copysign(rest, number)), u = 1.0f - t;
        const uint32x4_t odd = { 0, ~0u, 0, ~0u };
        const float32x4_t a = m.V4(here + 4), b = m.V4(there + 4), ts = vdupq_n_f32(t), us = vdupq_n_f32(u);
        const float32x4_t fused = vbslq_f32(odd, b, a), by = vbslq_f32(odd, ts, us), rounded = vmulq_f32(vbslq_f32(odd, a, b), vbslq_f32(odd, us, ts));
        const float64x2_t low = vfmaq_f64(vcvt_f64_f32(vget_low_f32(rounded)), vcvt_f64_f32(vget_low_f32(fused)), vcvt_f64_f32(vget_low_f32(by)));
        const float64x2_t high = vfmaq_f64(vcvt_high_f64_f32(rounded), vcvt_high_f64_f32(fused), vcvt_high_f64_f32(by));
        const uint64x2_t sides = vreinterpretq_u64_u8(vrev32q_u8(vreinterpretq_u8_f32(vcvt_high_f32_f64(vcvt_f32_f64(low), high))));
        leftTop = vgetq_lane_u64(sides, 0);
        rightBottom = vgetq_lane_u64(sides, 1);
    }

    constexpr u64 X = 0xFFFFFFFF; // (the first word in the game's memory)
    const u32 flags = m.U32(node + 56);
    const u64 x0 = (flags & 0x400) != 0 ? rightBottom : leftTop, x1 = (flags & 0x400) != 0 ? leftTop : rightBottom;
    const u64 y0 = (flags & 0x800) != 0 ? rightBottom : leftTop, y1 = (flags & 0x800) != 0 ? leftTop : rightBottom;
    const u64 corner[4] = { (x0 & X) | (y0 & ~X), (x0 & X) | (y1 & ~X), (x1 & X) | (y0 & ~X), (x1 & X) | (y1 & ~X) };

    u32 copy = cast + 232, texture = cast + 312;
    if (corners == 0)
    {
        GN_PATH("a cast's first time, with a picture");
        corners = cast + 152;
        m.Put32(cast + 140, corners);
        m.Put32(cast + 144, copy);
        m.Put32(cast + 148, texture);
        m.Put32(cast + 136, 1);
        m.Put32(cast + 316, 0);
    }
    else
    {
        copy = m.U32(cast + 144);
        texture = textures;
    }
    m.PutRaw32(texture, m.Raw32(here));
    for (u32 i = 0; i < 4; i++)
        m.PutRaw64(corners + i * VERTEX + 12, corner[i]);
    for (u32 i = 0; i < 4; i++)
        m.PutRaw64(copy + i * VERTEX + 12, corner[i]);
    return true;
}
