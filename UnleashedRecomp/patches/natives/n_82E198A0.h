// GUEST_NATIVE(82E198A0, "a local light into the pixel shader's constants", "r3 r4 r5 r6 r7 r8 r9 r10")
#pragma once
// 82E198A0 (with 82E19308, 82E18B28 and 82BDFB80 written in): r3 the renderer, r4 which of its four lights, r5 the light. Three registers: the light's
// 16 bytes at +16, +48 and +64, to the register that the pixel shader set now has for the light's name; then the light counts as on (+266).
//   Renderer: +0 -> +0 the device, +16 -> +12 the shader's map (name -> register), +104 the four names, +266 four bytes "off".
// Real calls: 0 to 4 a draw, from 82E1C3D8 (models) and, before its native, 82E28BE0 (terrain).
// Where the time went: a wait for the light (a quarter), the map's walk to its very bottom with guessed branches, 48 bytes through the guest's stack, 4 calls.
// Different: the light is asked for first and comes while the map is searched; the search stops at the name; the bytes go straight to the device.
// Independent: all. Expected: some 70 cycles instead of 200 and a wait. Refuses nothing.
// Exact: only bytes are moved. The setter's other callers see the same device. The registers: the callers go on with calls that take r3 to r5 (82E198A0,
// 82E17DE0) or r3 to r7, each set anew (82BE5CF0 after 82E1C3D8 in 82E1E838 and 82E2C1B8).
namespace n_82E198A0
{
    constexpr u32 VERTEX = 120, PIXEL = 376; // where a stage's registers start in the device, in registers of 16 bytes; its changed bits: +0 and +8
    constexpr u32 NONE = 0x100;              // (A register is a byte.)

    // std::map<name, ...>::find: +4 its head, whose +4 is the root; a node: +0 less, +8 more, +12 the name, +16 the register, +17 how many, +21 "none".
    // 0: not there.
    [[gnu::always_inline]] inline u32 Find(const guest_native::Memory& m, u32 map, u32 name)
    {
        u32 node = m.U32(m.U32(map + 4) + 4);
        while (m.U8(node + 21) == 0)
        {
            const u32 here = m.U32(node + 12);
            if (here == name)
                return node;
            node = m.U32(node + (here < name ? 8 : 0));
        }
        return 0;
    }

    // The register of the renderer's light `slot` in the pixel shader that is set now.
    inline u32 RegisterOf(const guest_native::Memory& m, u32 renderer, u32 slot)
    {
        const u32 node = Find(m, m.U32(renderer + 16) + 12, m.U32(renderer + 104 + slot * 4));
        return node != 0 ? m.U8(node + 16) : NONE;
    }

    // What the setters' callers give them for `count` registers from `first` on: a bit for four registers, the top one for the first four.
    [[gnu::always_inline]] inline u64 ChangedFew(u32 first, u32 count) // (1 to 4)
    {
        const u32 from = first >> 2;
        return u64(INT64_MIN >> (((first + count - 1) >> 2) - from)) >> from;
    }
    [[gnu::always_inline]] inline u64 Changed(u32 first, u32 count)
    {
        const u32 from = first >> 2, more = (((first + count - 1) >> 2) - from) & 0x7F;
        return u64(INT64_MIN >> (more > 63 ? 63 : more)) >> from;
    }

    template<class M>
    [[gnu::always_inline]] inline void Mark(M m, u32 word, u64 changed)
    {
        m.PutRaw64(word, m.Raw64(word) | __builtin_bswap64(changed));
    }

    template<class M>
    [[gnu::always_inline]] inline void PutLight(M m, u32 device, u32 first, u32 light)
    {
        const u32 to = (device + ((first + PIXEL) << 4)) & ~15u;
        const uint8x16_t a = m.Raw128(light + 16), b = m.Raw128(light + 48), c = m.Raw128(light + 64);
        m.PutRaw128(to, a);
        m.PutRaw128(to + 16, b);
        m.PutRaw128(to + 32, c);
    }
}

template<class M>
inline bool Native_82E198A0(M m, PPCContext& ctx)
{
    using namespace n_82E198A0;
    const u32 renderer = ctx.r3.u32, slot = ctx.r4.u32, light = ctx.r5.u32;
    m.Ahead(light + 16);
    m.Ahead(light + 64);

    if (const u32 first = RegisterOf(m, renderer, slot); first != NONE)
    {
        const u32 device = m.U32(m.U32(renderer));
        PutLight(m, device, first, light);
        Mark(m, device + 8, ChangedFew(first, 3));
    }
    m.Put8(renderer + slot + 266, 0);
    return true;
}
