// GUEST_NATIVE(82E23180, "a material's parameters into the vertex shader's constants", "r3 r4 r5 r6 r7 r8 r9 r10")
#pragma once
// 82E23180 (with 82E22A40, 82E22E88, 82E23048, the map's find 82E18B28 and the setter 82BDFAA0 written in): r3 the vertex shader, r4 the material, r5 four
// registers for c187. Then all that the material has of what the shader knows by name, for each of the shader's parts (usually one): floats, whole
// numbers, switches, in the material's order, each to the register of that name, as many as both have.
//   Shader: +20 -> +0 the device, +28, +32 its parts (8 bytes each: +0 -> +12, +24, +36 a map of each kind: name -> register, count).
//   Material: +32, +48, +64 a list of each kind (+0, +4: 8 bytes an entry: +0 the parameter: +0 name, +4 count, +8 the values), +79 bits: a kind left out.
// Real calls: one for each bundle of meshes and pass; a handful of parameters, most of which the vertex shader does not have.
// Where the time went: waits for the parameters one after the other (half of it), and a walk through the map for each name, every step of it a guess for the
// processor and a wait for the one before.
// Different: up to sixteen parameters are asked for at once; where their names' searches ended is remembered with all nodes on the way, which are only
// looked at again (scene_parts.h); the registers' "changed" bits are collected and set once. (First the names went down the map side by side, all to its
// bottom: that lost on the console, 0.64 ms a frame for the machine copy's 0.40.)
// Independent: the searches (only read). In order: the writes, as two names may share a register. Expected: 40 % with its part of the searches.
// Refuses nothing. Exact: only bytes are moved. Registers: after each of the seven calls comes one that takes r3 alone or r3 to r5, all set anew.
#include "n_82E198A0.h"
#include "scene_parts.h"

namespace n_82E23180
{
    constexpr i32 SIDE = scene_parts::Paths::NAMES, PARTS = 4;

    // Each parameter of one kind with each part's node of its name, in order: use(node, parameter).
    template<class M, class Use>
    [[gnu::always_inline]] inline void Each(M m, u32 shader, u32 list, u32 kind, Use&& use)
    {
        const u32 first = m.U32(list), parts = m.U32(shader + 28);
        const i32 all = first != 0 ? i32(m.U32(list + 4) - first) >> 3 : 0, pieces = parts != 0 ? i32(m.U32(shader + 32) - parts) >> 3 : 0;
        if (pieces > PARTS) [[unlikely]]
        {
            GN_PATH("a shader of more than four parts");
            for (i32 i = 0; i < all; i++)
                for (i32 k = 0; k < pieces; k++)
                {
                    const u32 parameter = m.U32(first + i * 8);
                    if (const u32 node = n_82E198A0::Find(m, m.U32(parts + k * 8) + kind, m.U32(parameter)); node != 0)
                        use(node, parameter);
                }
            return;
        }

        for (i32 done = 0; done < all; done += SIDE)
        {
            const i32 count = all - done < SIDE ? all - done : SIDE;
            u32 parameters[SIDE];
            alignas(16) u32 names[SIDE], nodes[PARTS][SIDE];
            for (i32 i = 0; i < count; i++)
                m.Ahead(parameters[i] = m.U32(first + (done + i) * 8));
            for (i32 i = 0; i < count; i++)
            {
                names[i] = m.Raw32(parameters[i]);
                m.Ahead(m.U32(parameters[i] + 8));
            }
            for (i32 i = count; i & 3; i++)
                names[i] = 0;
            for (i32 k = 0; k < pieces; k++)
                scene_parts::FindAll(m, m.U32(m.U32(parts + k * 8) + kind + 4), names, u32(count), nodes[k], scene_parts::g_vertexPaths);
            for (i32 i = 0; i < count; i++)
                for (i32 k = 0; k < pieces; k++)
                    if (nodes[k][i] != 0)
                        use(nodes[k][i], parameters[i]);
        }
    }
}

template<class M>
inline bool Native_82E23180(M m, PPCContext& ctx)
{
    using namespace n_82E23180;
    namespace constants = n_82E198A0;
    const u32 shader = ctx.r3.u32, material = ctx.r4.u32, given = ctx.r5.u32, leftOut = m.U8(material + 79);
    for (u32 kind = 0; kind < 3; kind++)
        m.Ahead(m.U32(material + 32 + kind * 16));
    const u32 device = m.U32(m.U32(shader + 20));
    u64 changed = 0x30000;
    for (u32 i = 0; i < 64; i += 16)
        m.PutRaw128(((device + ((187 + constants::VERTEX) << 4)) & ~15u) + i, m.Raw128(given + i));

    // As many registers as the shader's name and the material's parameter both have.
    const auto countOf = [m](u32 node, u32 parameter)
    {
        const i32 wanted = m.U8(node + 17), there = i32(m.U32(parameter + 4));
        return wanted < there ? wanted : there;
    };

    if ((leftOut & 1) == 0)
        Each(m, shader, material + 32, 12, [&](u32 node, u32 parameter)
        {
            const u32 first = m.U8(node + 16), from = m.U32(parameter + 8), to = (device + ((first + constants::VERTEX) << 4)) & ~15u;
            const i32 count = countOf(node, parameter);
            for (i32 i = 0; i < count; i++)
                m.PutRaw128(to + i * 16, m.Raw128(from + i * 16));
            changed |= constants::Changed(first, count);
        });
    constants::Mark(m, device, changed);

    if ((leftOut & 2) == 0)
        Each(m, shader, material + 48, 24, [&](u32 node, u32 parameter)
        {
            ctx.r3.u64 = device;
            ctx.r4.u64 = m.U8(node + 16);
            ctx.r5.u64 = m.U32(parameter + 8);
            ctx.r6.u64 = u32(countOf(node, parameter));
            GN_CALL(m, 82BDFD20, ctx);
        });
    if ((leftOut & 4) == 0)
        Each(m, shader, material + 64, 36, [&](u32 node, u32 parameter)
        {
            GN_PATH("a switch among the parameters");
            ctx.r3.u64 = device;
            ctx.r4.u64 = m.U8(node + 16);
            ctx.r5.u64 = m.U32(parameter + 8);
            ctx.r6.u64 = u32(countOf(node, parameter));
            GN_CALL(m, 82BDFC60, ctx);
        });
    return true;
}
