// GUEST_NATIVE(82E1A258, "a material's textures and constants for the pixel shader", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13")
// 1. r3 = the shader in use (+20 the device's holder, +28..+32 its parts, 8 bytes each: "global" and the shader's own), r4 = the material (+20 its texture set,
//    +32, +48, +64 its float, whole and switch parameters, +79 which of them are off), r5 = 16 floats, one a texture slot. Each texture and parameter is looked
//    up by its name in four std::maps a part, and what the shader has goes to the device: texture, five sampler states, registers, dirty bits.
// 2. Two parts; 2 to 5 textures; 6 to 9 float parameters. The "global" part's map of floats has 65 nodes, the other part's is mostly empty, those of whole numbers always.
// 3. Own loads that wait (name, value, node: all one chain), six or seven steps down the same tree for each parameter, five calls a texture for its sampler.
// 4. The parameters are found all at once: the nodes that the searches for this list of names went through last time are compared with what they were, side by side
//    (scene_parts.h). Parameters, values and textures are asked for in passes before their use. A sampler's five states are worked out as one. Empty maps are asked once.
// 5. The order of the draws' commands (SetTexture) and of writes to the same register (parameter by parameter, part by part) stays; the rest is independent.
// 6. 25 nodes compared, 4 loads each, for about 50 steps that each wait for the step before and guess a branch: under 40 % for this part.
// 7. Refused before anything is done: over 4 parts, 16 textures or 32 float parameters (path "large"); none of the game's shader archive has it.
// 8. Whole numbers only move. The dirty bits are collected and written once. What scene_parts.h keeps over calls is static, and right in every case (told there).
// Registers: none of the 7 callers reads one after the call (followed into what they call next).
#include "scene_parts.h"

namespace n_82E1A258
{
    using namespace scene_parts;

    constexpr u32 TEXTURE_NONE = 33; // in the map from a texture's name to its slots, a std::vector of bytes at +20 to +24

    // The device's five functions for a slot's AddressU, AddressV, MinFilter, MagFilter and MipFilter (82BDCD00, 82BDCD50, 82BDC730, 82BDC588, 82BDC8D0), one after the other,
    // without what the next one writes over: three words of the slot, 24 bytes a slot from +1152, and its dirty bit at +24.
    template<class M> inline void Sampler(M m, u32 device, u32 slot, u32 u, u32 v, u32 near, u32 far, u32 mip)
    {
        const u32 at = device + (slot + 48) * 24;
        const u32 most = m.U32(0x820CD360 + m.U8(device + slot + 11924) * 4), levels = m.U8(device + slot + 12002);
        m.Put32(at, (m.U32(at) & ~0xFC00u) | (u << 10 & 0x1C00) | (v << 13 & 0xE000));
        u32 a = m.U32(at + 12), b = m.U32(at + 16);
        const u32 first = (most & ~(((b >> 11 & 1) | near >> 2) - 1)) << 6 | near >> 2 | near;
        b = (b & ~0x400u) | (near << 8 & 0x400);
        a = (a & ~0x0E180000u) | (first << 19 & 0x0E180000);
        const u32 second = (most & ~(((b >> 10 & 1) | far >> 2) - 1)) << 4 | far >> 2 | far;
        b = (b & ~0x800u) | (far << 9 & 0x800);
        a = (a & ~0x0E600000u) | (second << 21 & 0x0E600000);
        const u32 low = (levels >> 2) - 1;
        b = (b & ~3u) | ((((a >> 19 & 1) | (a >> 20 & 0xFFE)) & low) + (levels & ~low) & 3);
        m.Put32(at + 12, (a & ~0x01800000u) | (mip << 23 & 0x01800000));
        m.Put32(at + 16, b);
        m.Put64(device + 24, m.U64(device + 24) | 0x80000000u >> slot);
    }

    template<class M> [[gnu::noinline, gnu::cold]] void SamplerByCalls(M m, PPCContext& ctx, u32 holder, u32 slot, u32 texture)
    {
        static constexpr u32 STATES[5] = { 0, 4, 16, 20, 24 };
        for (u32 i = 0; i < 5; i++)
        {
            const u32 device = m.U32(holder);
            ctx.r3.u64 = device;
            ctx.r4.u64 = slot;
            ctx.r5.u64 = m.U32(texture + 24 + i * 4);
            GN_INDIRECT(m, m.U32(device + 468 + STATES[i]), ctx);
        }
    }

    // A list of parameters through the game's function for its kind (82E19F60 whole numbers, 82E1A120 switches): (shader, name, 0, values, count).
    template<class M> [[gnu::noinline, gnu::cold]] void ByCalls(M m, PPCContext& ctx, u32 shader, u32 first, i32 count, bool numbers)
    {
        for (; count != 0; count--, first += 8)
        {
            const u32 parameter = m.U32(first);
            ctx.r3.u64 = shader;
            ctx.r4.u64 = m.U32(parameter);
            ctx.r5.u64 = 0;
            ctx.r6.u64 = m.U32(parameter + 8);
            ctx.r7.u64 = m.U32(parameter + 4);
            if (numbers)
                GN_CALL(m, 82E19F60, ctx);
            else
                GN_CALL(m, 82E1A120, ctx);
        }
    }

    template<class M> [[gnu::noinline, gnu::cold]] void UploadByCall(M m, PPCContext& ctx, u32 device, u32 first, u32 values, i32 count)
    {
        const u32 from = first >> 2, more = (((first + u32(count) - 1) >> 2) - from) & 127;
        ctx.r3.u64 = device;
        ctx.r4.u64 = first;
        ctx.r5.u64 = values;
        ctx.r6.u64 = u32(count);
        ctx.r7.u64 = u64(more > 63 ? -1ll : INT64_MIN >> more) >> from;
        GN_CALL(m, 82BDFB80, ctx);
    }

    template<class M> [[gnu::noinline, gnu::cold]] void FirstTime(M m, PPCContext& ctx, u32 flags)
    {
        m.Put32(0x83396E48, flags | 1);
        ctx.r3.u64 = 0x83396E44;
        ctx.r4.u64 = 0x8211CE20;
        GN_CALL(m, 82E014D8, ctx);
    }
}

template<class M> inline bool Native_82E1A258(M m, PPCContext& ctx)
{
    using namespace n_82E1A258;
    constexpr u32 PARTS = 4, TEXTURES = 16, FLOATS = 32;
    const u32 shader = ctx.r3.u32, material = ctx.r4.u32, indices = ctx.r5.u32;

    // What there is, asked for list by list: each pass works with the lines that the one before it asked for.
    const u32 firstPart = m.U32(shader + 28), parts = firstPart != 0 ? u32(i32(m.U32(shader + 32) - firstPart) >> 3) : 0;
    const u32 set = m.U32(material + 20), firstFloat = m.U32(material + 32), off = m.U8(material + 79);
    const u32 floats = (off & 1) == 0 && firstFloat != 0 ? u32(i32(m.U32(material + 36) - firstFloat) >> 3) : 0;
    m.Ahead(firstFloat);
    u32 part[PARTS], texture[TEXTURES], textures = 0, firstTexture = 0;
    if (set != 0 && parts != 0 && (firstTexture = m.U32(set + 16)) != 0)
        textures = u32(std::max<i32>(i32(m.U32(set + 20) - firstTexture) >> 3, 0));
    if (parts > PARTS || textures > TEXTURES || floats > FLOATS) [[unlikely]]
    {
        GN_PATH("large");
        return false;
    }

    for (u32 i = 0; i < parts; i++)
        m.Ahead((part[i] = m.U32(firstPart + i * 8)) + 16);
    for (u32 i = 0; i < textures; i++)
    {
        texture[i] = m.U32(firstTexture + i * 8);
        m.Ahead(texture[i] + 12);
        m.Ahead(texture[i] + 44);
    }
    alignas(16) u32 names[FLOATS], parameter[FLOATS];
    for (u32 i = 0; i < floats; i++)
        m.Ahead(parameter[i] = m.U32(firstFloat + i * 8));
    u32 textureHead[PARTS], floatHead[PARTS];
    for (u32 i = 0; i < parts; i++)
    {
        m.Ahead(textureHead[i] = m.U32(part[i] + 52));
        m.Ahead(floatHead[i] = m.U32(part[i] + 16));
        m.Ahead(m.U32(part[i] + 28));
    }
    for (u32 i = 0; i < textures; i++)
        if (const u32 data = m.U32(texture[i] + 12))
            m.Ahead(data + 12);

    const u32 holder = m.U32(shader + 20);
    const u32 device = m.U32(holder);
    if (textures != 0)
    {
        // (The port's check of the walk puts its own functions into the device's table of them.)
        const bool known = m.Raw64(device + 468) == __builtin_bswap64(0x82BDCD0082BDCD50ull) && m.Raw64(device + 484) == __builtin_bswap64(0x82BDC73082BDC588ull) &&
            m.Raw32(device + 492) == __builtin_bswap32(0x82BDC8D0u);
        for (u32 k = 0; k < parts; k++)
        {
            const u32 head = textureHead[k], root = m.U32(head + 4);
            if (m.U8(root + TEXTURE_NONE) != 0)
                continue;
            u32 taken = 0; // this part's slots that have theirs: a name may have several, for the textures of that name in turn
            for (u32 i = 0; i < textures; i++)
            {
                const u32 t = texture[i], node = Find<TEXTURE_NONE>(m, root, m.U32(t + 44));
                if (node == 0)
                    continue;
                u32 at = m.U32(node + 20);
                const u32 end = at != 0 ? m.U32(node + 24) : 0;
                const auto bit = [](u32 slot) { return slot & 32 ? 0u : 1u << (slot & 31); };
                while (at != end && (bit(m.U8(at)) & taken) != 0)
                    at++;
                if (at == end)
                    continue;
                const u32 slot = m.U8(at);
                taken |= bit(slot);
                if (const u32 data = m.U32(t + 12))
                {
                    ctx.r3.u64 = device;
                    ctx.r4.u64 = slot;
                    ctx.r5.u64 = m.U32(data + 12);
                    GN_CALL(m, 82BE9818, ctx);
                    if (known && slot < 32) [[likely]]
                    {
                        Sampler(m, device, slot, m.U32(t + 24), m.U32(t + 28), m.U32(t + 32), m.U32(t + 36), m.U32(t + 40));
                    }
                    else
                    {
                        GN_PATH("sampler by calls");
                        SamplerByCalls(m, ctx, holder, slot, t);
                    }
                }
                else
                {
                    GN_PATH("no texture yet");
                }
                m.PutF32(indices + slot * 4, float(m.U8(t + 20)));
            }
        }
    }

    if (const u32 flags = m.U32(0x83396E48); (flags & 1) == 0) [[unlikely]]
    {
        GN_PATH("first time");
        FirstTime(m, ctx, flags);
    }

    // The texture slots' numbers are c26 to c29.
    const auto at = [device](u32 index) { return PixelRegister(device, index); };
    const uint8x16_t i0 = m.Raw128(indices), i1 = m.Raw128(indices + 16), i2 = m.Raw128(indices + 32), i3 = m.Raw128(indices + 48);
    m.PutRaw128(at(26), i0), m.PutRaw128(at(27), i1), m.PutRaw128(at(28), i2), m.PutRaw128(at(29), i3);
    u64 dirty = 3ull << 56;

    if (floats != 0)
    {
        for (u32 i = 0; i < floats; i++)
        {
            names[i] = m.Raw32(parameter[i]);
            m.Ahead(m.U32(parameter[i] + 8));
        }
        for (u32 i = floats; (i & 3) != 0; i++)
            names[i] = 0;

        alignas(16) u32 found[PARTS][FLOATS];
        u32 full[PARTS], fulls = 0; // the parts that have float parameters at all
        for (u32 k = 0; k < parts; k++)
        {
            const u32 head = floatHead[k], root = m.U32(head + 4);
            if (m.U8(root + NONE) != 0)
                continue;
            full[fulls++] = k;
            if (m.U32(part[k] + 20) >= 4)
                FindAll(m, head, names, floats, found[k]);
            else
                for (u32 i = 0; i < floats; i++)
                    found[k][i] = Find(m, root, __builtin_bswap32(names[i]));
        }

        for (u32 i = 0; fulls != 0 && i < floats; i++)
        {
            for (u32 k = 0; k < fulls; k++)
            {
                const u32 node = found[full[k]][i];
                if (node == 0)
                    continue;
                const u32 first = m.U8(node + 16), values = m.U32(parameter[i] + 8);
                const i32 count = std::min(i32(m.U8(node + 17)), i32(m.U32(parameter[i] + 4)));
                if (count <= 0 || values - device < 0x5E00) [[unlikely]]
                {
                    GN_PATH("odd upload");
                    UploadByCall(m, ctx, device, first, values, count);
                    continue;
                }
                const u32 to = at(first);
                m.PutRaw128(to, m.Raw128(values));
                for (i32 j = 1; j < count; j++)
                    m.PutRaw128(to + j * 16, m.Raw128(values + j * 16));
                dirty |= Dirty(first, u32(count));
            }
        }
    }
    Or64(m, device + 8, dirty);

    const u32 firstNumber = m.U32(material + 48), firstSwitch = m.U32(material + 64);
    if ((off & 2) == 0 && firstNumber != 0)
    {
        bool any = false;
        for (u32 k = 0; k < parts; k++)
            any |= m.U8(m.U32(m.U32(part[k] + 28) + 4) + NONE) == 0;
        if (any) [[unlikely]]
        {
            GN_PATH("whole numbers");
            ByCalls(m, ctx, shader, firstNumber, i32(m.U32(material + 52) - firstNumber) >> 3, true);
        }
    }
    if ((off & 4) == 0 && firstSwitch != 0 && m.U32(material + 68) != firstSwitch) [[unlikely]]
    {
        GN_PATH("switches");
        ByCalls(m, ctx, shader, firstSwitch, i32(m.U32(material + 68) - firstSwitch) >> 3, false);
    }
    return true;
}
