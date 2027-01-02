// GUEST_NATIVE(82E28BE0, "a terrain mesh drawn", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13")
#pragma once
// 82E28BE0 (with 82E180A8, 82E17AF0, 82E1D060, 82E31B20, 82E198A0, 82E17DE0, 82DFB148 written in): r3 a terrain entry, r4 the walk's context, r5 its flags.
// One mesh: the declaration if it is another, its vertices, the light map if it is another, its matrix; then the lights that reach it (82E314F0 finds them
// in a tree) and a draw; or, if the mesh is cut into pieces that have lights of their own, for each piece its lights, its indices and a draw.
//   Entry: +0 instance (+28 -> +16 the local lights, 8 bytes each), +8 holder (+12 -> +80 its box, +36 the matrix, whose +80 is the light map), +16 mesh,
//   +20 pieces (+16, +20: 8 bytes each -> +12 how many lights, +16 their numbers, +24 primitives, +28 indices).
//   Context: +0 state (+0 device, +4 declaration), +4 renderer, +12 scene lights. Flags: +0 (4: depth alone; 32: no search for lights), +4 the light map.
// Real calls: 1200 to 1800 a frame at night, most with pieces. Only 82E29020 calls it, whose native has Draw() of this file written in.
// Where the time went: waits. Each piece is a list entry -> piece -> numbers -> light, and the loop met every one of them cold (a third of it on the
// piece alone), as it did the mesh, the matrix and the pieces' list; between them the renderer works for hundreds of cycles in which nothing was asked for.
// Different: what the next pieces need is asked for while this one is drawn; the lights' four registers are looked up once, not for each light
// of each draw; matrix and lights go straight into the device, whose "changed" bits are set once a draw.
// In order: the renderer's calls. Independent: the rest. Expected: 45 % (its own work is some 300 cycles a draw, the remainder was waiting).
// Refuses nothing. Exact: the three sums for the light search are the original's; else only bytes are moved. Registers: after it 82E29020 sets its next call's or
// returns, through 82E29328 and 82E294A8 to 82E2AA30, which calls 82E17008 and 82E170F8 with r3 alone; none of them reads f1 to f13.
#include "n_82E198A0.h"

namespace n_82E28BE0
{
    namespace constants = n_82E198A0;
    constexpr u32 BLACK = 0x83397230, UNKNOWN = ~0u; // what a light that is off gets; a light's register not looked up yet

    // What stays the same from draw to draw of a walk.
    struct Scene
    {
        u32 context, flags, flagBits, state, renderer, device, constants; // (the last two: the same device, as the state and as the renderer have it)
        u32 lights = 0;                                                   // 0: nothing to search
        u32 first[4] = { UNKNOWN, UNKNOWN, UNKNOWN, UNKNOWN };             // the lights' registers
        u32 frame;                                                        // the original's frame: what it gives to the search lies in it

        Scene(const guest_native::Memory& m, u32 context, u32 flags, u32 frame) : context(context), flags(flags), frame(frame)
        {
            flagBits = m.U32(flags);
            state = m.U32(context);
            renderer = m.U32(context + 4);
            device = m.U32(state);
            constants = m.U32(m.U32(renderer));
            if ((flagBits & (4 | 32)) != 0)
                return;
            // (The conditions of 82E31B20, called with 2 here, and of 82E314F0 before its first look.)
            const u32 all = m.U32(context + 12), nodes = m.U32(all + 196), list = m.U32(all + 180);
            if ((m.U32(all + 212) & 8) != 0 && nodes != 0 && list != 0 && i32(m.U32(all + 200) - nodes) / 24 != 0 && i32(m.U32(all + 184) - list) / 20 != 0)
                lights = all;
        }
    };

    // The four steps in which the memory that an entry needs comes to the processor, each from what the one before asked for.
    inline void Ask1(const guest_native::Memory& m, u32 entry)
    {
        const u32 mesh = m.U32(entry + 16), holder = m.U32(entry + 8);
        m.Ahead(mesh + 12);
        m.Ahead(mesh + 48);
        m.Ahead(holder + 12);
        m.Ahead(holder + 36);
        m.Ahead(m.U32(entry + 20) + 16);
    }
    inline void Ask2(const guest_native::Memory& m, const Scene& s, u32 entry)
    {
        const u32 holder = m.U32(entry + 8), matrix = m.U32(holder + 36), pieces = m.U32(entry + 20);
        m.Ahead(matrix);
        m.Ahead(matrix + 64);
        if (s.lights != 0)
            m.Ahead(m.U32(holder + 12) + 80);
        if (pieces != 0 && (s.flagBits & 4) == 0)
            m.Ahead(m.U32(pieces + 16));
    }
    inline void Ask3(const guest_native::Memory& m, const Scene& s, u32 entry)
    {
        if ((s.flagBits & 4) != 0)
            return;
        if (s.lights != 0)
            m.Ahead(m.U32(m.U32(m.U32(entry + 8) + 12) + 80) + 16);
        if (const u32 pieces = m.U32(entry + 20); pieces != 0)
        {
            const u32 first = m.U32(pieces + 16), bytes = first != 0 ? m.U32(pieces + 20) - first : 0;
            for (u32 at = 0; at < 24 && at < bytes; at += 8)
            {
                const u32 piece = m.U32(first + at);
                m.Ahead(piece + 12);
                m.Ahead(piece + 28);
            }
        }
    }
    inline void Ask4(const guest_native::Memory& m, const Scene& s, u32 entry)
    {
        const u32 pieces = m.U32(entry + 20);
        if (pieces == 0 || (s.flagBits & 4) != 0)
            return;
        const u32 first = m.U32(pieces + 16), bytes = first != 0 ? m.U32(pieces + 20) - first : 0;
        for (u32 at = 0; at < 16 && at < bytes; at += 8)
            m.Ahead(m.U32(m.U32(first + at) + 16));
    }

    [[gnu::always_inline]] inline u32 OwnLights(const guest_native::Memory& m, u32 piece)
    {
        const u32 own = m.U32(piece + 12);
        return own < 3 ? own : 3;
    }

    // Draws one entry. ctx.r1 is the frame (Scene::frame) before and after; meanwhile() is called once, with the renderer's work before and after it.
    template<class M, class Meanwhile>
    inline void Draw(M m, PPCContext& ctx, Scene& s, u32 entry, Meanwhile&& meanwhile)
    {
        const u32 mesh = m.U32(entry + 16), holder = m.U32(entry + 8);

        const auto setLight = [&](u32 slot, u32 light) -> u64
        {
            u32 first = s.first[slot];
            if (first == UNKNOWN) [[unlikely]]
                s.first[slot] = first = constants::RegisterOf(m, s.renderer, slot);
            m.Put8(s.renderer + 266 + slot, 0);
            if (first == constants::NONE)
                return 0;
            constants::PutLight(m, s.constants, first, light);
            return constants::ChangedFew(first, 3);
        };
        const auto putOff = [&](u32 slot, u32 end) -> u64
        {
            u64 changed = 0;
            for (; slot < end; slot++)
            {
                if (m.U8(s.renderer + 266 + slot) != 0)
                    continue;
                m.Put8(s.renderer + 266 + slot, 1);
                if (const u32 first = m.U8(s.renderer + 258 + slot * 2); first != 0xFF)
                {
                    m.PutRaw128(s.constants + ((first + constants::PIXEL) << 4), m.Raw128(BLACK));
                    changed |= u64(INT64_MIN) >> (first >> 2);
                }
            }
            return changed;
        };
        const auto draw = [&](u64 changed, u32 indices, u32 start, u32 primitives)
        {
            if (changed != 0)
                constants::Mark(m, s.constants + 8, changed);
            ctx.r3.u64 = s.device;
            ctx.r4.u64 = indices;
            GN_CALL(m, 82BDD218, ctx);
            ctx.r3.u64 = s.device;
            ctx.r4.u64 = 6;
            ctx.r5.u64 = 0;
            ctx.r6.u64 = start;
            ctx.r7.u64 = primitives;
            GN_CALL(m, 82BE5CF0, ctx);
        };

        if (const u32 declaration = m.U32(mesh + 48); m.U32(s.state + 4) != declaration)
        {
            m.Put32(s.state + 4, declaration);
            ctx.r3.u64 = s.device;
            ctx.r4.u64 = declaration;
            GN_CALL(m, 82BE02E0, ctx);
        }
        ctx.r3.u64 = s.device;
        ctx.r4.u64 = 0;
        ctx.r5.u64 = m.U32(mesh + 44);
        ctx.r6.u64 = m.U32(mesh + 32);
        ctx.r7.u64 = m.U32(mesh + 20);
        ctx.r8.u64 = 1;
        GN_CALL(m, 82BDD0F8, ctx);

        const u32 matrix = m.U32(holder + 36);
        if (const u32 texture = m.U32(matrix + 80); texture != 0 && texture != m.U32(s.flags + 4))
        {
            ctx.r3.u64 = s.device;
            ctx.r4.u64 = 10;
            ctx.r5.u64 = texture;
            ctx.r6.u64 = 0x200000;
            GN_CALL(m, 82BE9818, ctx);
            m.Put32(s.flags + 4, texture);
        }
        u64 moved = 0;
        if (const u32 first = m.U8(s.renderer + 244); first != 0xFF)
        {
            m.PutRaw128(s.constants + ((first + constants::VERTEX) << 4), m.Raw128(matrix + 64));
            moved = u64(INT64_MIN) >> (first >> 2);
        }
        if (const u32 first = m.U8(s.renderer + 228); first != 0xFF)
        {
            const u32 to = (s.constants + ((first + constants::VERTEX) << 4)) & ~15u;
            for (u32 i = 0; i < 64; i += 16)
                m.PutRaw128(to + i, m.Raw128(matrix + i));
            moved |= constants::ChangedFew(first, 4);
        }
        if (moved != 0)
            constants::Mark(m, s.constants, moved);

        meanwhile();
        if ((s.flagBits & 4) != 0)
        {
            draw(0, m.U32(mesh + 40), m.U32(mesh + 36), m.U32(mesh + 12));
            return;
        }

        // The pieces: 8 bytes each; the first one's lights come while the search runs.
        const u32 pieces = m.U32(entry + 20), list = pieces != 0 ? m.U32(pieces + 16) : 0, all = list != 0 ? u32(i32(m.U32(pieces + 20) - list) >> 3) : 0;
        const u32 local = pieces != 0 ? m.U32(m.U32(m.U32(entry) + 28) + 16) : 0;
        const auto lightOf = [&](u32 piece, u32 i) { return m.U32(local + m.U32(m.U32(piece + 16) + i * 4) * 8); };
        const auto askLights = [&](u32 piece)
        {
            for (u32 i = 0, own = OwnLights(m, piece); i < own; i++)
            {
                const u32 light = lightOf(piece, i);
                m.Ahead(light + 16);
                m.Ahead(light + 64);
            }
        };
        if (all != 0)
            askLights(m.U32(list));

        // The scene's lights that reach the mesh: 8 bytes each. (The search is given room for four; its list grows in the game's heap.)
        u32 found = 0, count = 0;
        if (s.lights != 0)
        {
            const u32 owner = m.U32(m.U32(holder + 12) + 80), box = owner != 0 ? owner + 16 : 0, call = s.frame - 144;
            const uint8x16_t middle = m.Raw128(box & ~15u);
            ctx.fpscr.disableFlushMode();
            float32x4_t at = vreinterpretq_f32_u8(vrev32q_u8(middle));
            at = vaddq_f32(m.V4(matrix + 48), at);
            m.PutRaw128(s.frame + 112, vreinterpretq_u8_u32(vsetq_lane_u32(vgetq_lane_u32(vreinterpretq_u32_u8(middle), 3),
                vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_f32(at))), 3)));
            m.PutRaw32(s.frame + 128, m.Raw32(box + 16));
            m.PutRaw32(s.frame + 96, 0);
            m.PutRaw64(s.frame + 100, 0);
            m.Put32(call + 80, 4);
            ctx.r1.u64 = call;
            ctx.r3.u64 = s.lights;
            ctx.r4.u64 = s.frame + 80;
            ctx.r5.u64 = s.lights + 192;
            ctx.r6.u64 = s.lights + 176;
            ctx.r7.u64 = s.frame + 112;
            ctx.r8.u64 = 0;
            ctx.r9.u64 = call + 80;
            GN_CALL(m, 82E314F0, ctx);
            ctx.r1.u64 = s.frame;
            found = m.U32(s.frame + 96);
            count = found != 0 ? u32(i32(m.U32(s.frame + 100) - found) >> 3) : 0;
        }
        const u32 end = (s.flagBits & 32) != 0 ? 3 : 4; // (Without local lights the fourth is left alone.)

        if (pieces == 0)
        {
            GN_PATH("a mesh without pieces");
            const u32 lit = count < 4 ? count : 4;
            u64 changed = 0;
            for (u32 i = 0; i < lit; i++)
                changed |= setLight(i, m.U32(found + i * 8));
            draw(changed | putOff(lit, end), m.U32(mesh + 40), m.U32(mesh + 36), m.U32(mesh + 12));
        }
        else
        {
            for (u32 j = 0; j < all; j++)
            {
                // Three steps ahead of this piece: the third next itself, the numbers of the next but one, the lights of the next.
                const u32 piece = m.U32(list + j * 8), left = all - j;
                if (left > 3)
                {
                    const u32 third = m.U32(list + j * 8 + 24);
                    m.Ahead(third + 12);
                    m.Ahead(third + 28);
                }
                if (left > 2)
                    m.Ahead(m.U32(m.U32(list + j * 8 + 16) + 16));
                if (left > 1)
                    askLights(m.U32(list + j * 8 + 8));

                const u32 own = OwnLights(m, piece), lit = (s.flagBits & 32) != 0 ? own : own + count < 4 ? own + count : 4;
                u64 changed = 0;
                for (u32 i = 0; i < own; i++)
                    changed |= setLight(i, lightOf(piece, i));
                for (u32 i = own; i < lit; i++)
                    changed |= setLight(i, m.U32(found + (i - own) * 8));
                draw(changed | putOff(lit, end), m.U32(piece + 28), 0, m.U32(piece + 24));
            }
        }

        if (found != 0)
        {
            GN_PATH("a list of lights given back");
            ctx.r3.u64 = s.frame + 92;
            GN_CALL(m, 82E9C9D0, ctx);
        }
    }
}

template<class M>
inline bool Native_82E28BE0(M m, PPCContext& ctx)
{
    using namespace n_82E28BE0;
    const u32 entry = ctx.r3.u32;
    const u64 sp = ctx.r1.u64;
    Ask1(m, entry);
    Scene s(m, ctx.r4.u32, ctx.r5.u32, ctx.r1.u32 - 256);
    Ask2(m, s, entry);
    ctx.r1.u64 = s.frame;
    Draw(m, ctx, s, entry, [&]
    {
        Ask3(m, s, entry);
        Ask4(m, s, entry);
    });
    ctx.r1.u64 = sp;
    return true;
}
