// GUEST_NATIVE(82E29020, "a terrain bundle: one material, its meshes", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13")
// HOOKED IN gpu/unseen_walk.inl
#pragma once
// 82E29020 (with 82E26688, 82E26498, 82E28BE0 and the early ends of 822C6518 and 822E6F00 written in): r3 the bundle, r4 the walk's context, r5 its
// flags, r6 the kind of pass. Nothing if none of its layers is shown or it is empty; else its material (pixel shader 82E1A258, vertex shader 82E23180,
// eight render states), then each entry of an instance on a shown layer that is visible in this pass (an override for the pass, or two bits).
//   Bundle: +4, +8 entries of 24 bytes (+0 instance, +4 its visibility, +8 holder -> +32 the override's number, +12 how many entries follow with this
//   instance, +14 a number in the second bit array), +16 material, +24, +28 instances one of which must be shown.
//   Visibility: +80, +84 overrides (8 bytes -> +8: 1 hidden, 2 visible), +112 the second bit array, +160 -> the first one, +164 the number in it.
// Real calls: some 300 a frame with 5000 hidden and 1200 to 1800 drawn entries at night. gpu/unseen_walk.inl stands before it and may have answers for
// the entries (Unseen's, by the box of each): they are given here as by the hook of 82E26498.
// Where the time went: for each entry two or three waits to learn that it is hidden; for each that is drawn the waits of n_82E28BE0.h; and eight calls
// that find a render state set already, and two pairs of interlocked adds around nothing.
// Different: all entries are asked first, sixteen at a time with their memory asked for together, and an instance's bits are read once; only those that
// are drawn are kept. So the memory of the first ones comes while the material is set, and that of each later one in four steps during the four draws
// before it.
// Independent: the questions (only read). In order: every call. Expected: 82E26498 and 82E26688 under it at half, 82E28BE0 at 45 %.
// Refuses nothing. Exact: no arithmetic but the light search's sums. The holders of the two shaders are counted up and let go again in one go by the
// original: left out. Registers: see n_82E28BE0.h.
#include "n_82E28BE0.h"
#include <gpu/unseen_walk.h>

namespace n_82E29020
{
    constexpr u32 ENTRY = 24, BLOCK = 16, MOST = 128; // bytes of an entry; entries or instances asked about together; entries kept before they are drawn
    constexpr u32 KINDS = 0x83396EB4;                 // two kinds of pass: +0, +8

    // 82E26688 for layer set 0: two ways to be always shown, or a layer that the instance (+80) and the walk's mask in it (+272) have in common.
    inline bool OnShownLayer(const guest_native::Memory& m, u32 instance)
    {
        uint8x16_t both = vdupq_n_u8(0);
        for (u32 i = 0; i < 64; i += 16)
            both = vorrq_u8(both, vandq_u8(m.Raw128(instance + 80 + i), m.Raw128(instance + 272 + i)));
        if (vmaxvq_u32(vreinterpretq_u32_u8(both)) != 0)
            return true;
        const u32 list = m.U32(instance + 16), state = m.U32(instance + 68);
        return (list != 0 && u32(i32(m.U32(instance + 20) - list) >> 3) >= 512) || (state != 0 && m.U32(state + 8) == 2);
    }

    inline void AskInstance(const guest_native::Memory& m, u32 instance)
    {
        m.Ahead(instance + 80);
        m.Ahead(instance + 128);
        m.Ahead(instance + 272);
        m.Ahead(instance + 320);
    }

    // What 82E26498 needs of a visibility in this pass.
    struct Visibility
    {
        u32 overrides, count;
        u32 word, bit; // in the first bit array; word 0: always visible there
        u32 second;    // address of the pass's two words in the second
    };

    // 82E26498 for `count` entries (at most BLOCK): a bit for each that is visible in the pass.
    template<class M>
    inline u32 Visible(M m, const u32* entries, u32 count, u32 pass)
    {
        Visibility own[BLOCK];
        u32 owners[BLOCK], of[BLOCK], slots[BLOCK], owned = 0, overridden = 0;
        for (u32 i = 0; i < count; i++)
        {
            const u32 owner = owners[i] = m.U32(entries[i] + 4);
            if (i == 0 || owner != owners[i - 1])
            {
                m.Ahead(owner + 80);
                m.Ahead(owner + 160);
                m.Ahead(owner + ((pass + 7) << 4));
            }
        }
        for (u32 i = 0; i < count; i++)
        {
            const u32 owner = owners[i];
            if (i == 0 || owner != owners[i - 1])
            {
                Visibility& v = own[owned++];
                v.overrides = m.U32(owner + 80);
                v.count = v.overrides != 0 ? u32(i32(m.U32(owner + 84) - v.overrides) >> 3) : 0;
                const u32 number = m.U32(owner + 164);
                v.word = number < 512 ? m.U32(owner + 160) + ((number >> 6) + pass * 8 + 10) * 8 : 0;
                v.bit = number & 63;
                v.second = owner + ((pass + 7) << 4);
                if (v.word != 0)
                    m.Ahead(v.word);
            }
            of[i] = owned - 1;
            if (own[owned - 1].count != 0)
            {
                m.Ahead(m.U32(entries[i] + 8) + 32);
                overridden |= 1u << i;
            }
        }

        // The overrides, where a visibility has any: the entry's number, then its slot, then what that says.
        u32 shown = 0, decided = 0;
        for (u32 left = overridden; left != 0; left &= left - 1)
        {
            const u32 i = __builtin_ctz(left), number = m.U32(m.U32(entries[i] + 8) + 32);
            const Visibility& v = own[of[i]];
            if (i32(number) >= 0 && number < v.count)
                m.Ahead(slots[i] = v.overrides + number * 8);
            else
                overridden &= ~(1u << i);
        }
        for (u32 left = overridden; left != 0; left &= left - 1)
        {
            const u32 i = __builtin_ctz(left);
            slots[i] = m.U32(slots[i]);
            if (slots[i] != 0)
                m.Ahead(slots[i] + 8);
            else
                overridden &= ~(1u << i);
        }
        for (u32 left = overridden; left != 0; left &= left - 1)
        {
            GN_PATH("an entry with an override");
            const u32 i = __builtin_ctz(left), says = m.U32(slots[i] + 8);
            decided |= u32(says == 1 || says == 2) << i;
            shown |= u32(says == 2) << i;
        }

        u32 bits = 0;
        u64 firstBit = 1;
        for (u32 i = 0; i < count; i++)
        {
            const Visibility& v = own[of[i]];
            if (i == 0 || of[i] != of[i - 1])
                firstBit = v.word != 0 ? m.U64(v.word) >> v.bit & 1 : 1;
            const u32 number = m.U8(entries[i] + 14);
            const u64 second = number < 128 ? m.U64(v.second + (number >> 6) * 8) >> (number & 63) & 1 : 1;
            bits |= u32(firstBit & second) << i;
        }
        return shown | (bits & ~decided);
    }

    // The same with the answers that gpu/unseen_walk.inl has for the bundle.
    template<class M>
    inline u32 VisibleAsTold(M m, const u32* entries, u32 count, u32 pass)
    {
        using namespace unseen_walk;
        u32 visible = 0;
        for (u32 i = 0; i < count; i++)
        {
            if (const u32 offset = entries[i] - g_entries.first; offset < g_entries.bytes) [[likely]]
            {
                const Verdict verdict = g_entries.verdicts[offset / ENTRY];
                visible |= u32(verdict == UNKNOWN || verdict == SEEN || (verdict == UNSEEN && g_entries.check)) << i;
            }
            else
                visible |= Visible(m, entries + i, 1, pass) << i;
        }
        return visible;
    }
}

template<class M>
inline bool Native_82E29020(M m, PPCContext& ctx)
{
    using namespace n_82E29020;
    namespace mesh = n_82E28BE0;
    const u32 bundle = ctx.r3.u32, context = ctx.r4.u32, flags = ctx.r5.u32, kind = ctx.r6.u32, frame = ctx.r1.u32 - 224;
    const u64 sp = ctx.r1.u64;

    const u32 first = m.U32(bundle + 4), material = m.U32(bundle + 16);
    const i32 entries = first != 0 ? i32(m.U32(bundle + 8) - first) / i32(ENTRY) : 0;
    if (entries == 0)
        return true;
    m.Ahead(first);
    m.Ahead(material + 32);
    m.Ahead(material + 64);
    for (u32 at = m.U32(bundle + 24), last = m.U32(bundle + 28);; at += 4)
    {
        if (at == last)
            return true;
        if (OnShownLayer(m, m.U32(at)))
            break;
    }

    mesh::Scene scene(m, context, flags, frame - 256);
    const u32 state = scene.state, pass = m.U32(context + 24);
    u32 kept[MOST + BLOCK], count = 0; // entries to draw
    u32 asked[BLOCK], waiting = 0;     // entries on a shown layer
    bool isSet = false;                // the material

    // Entry i's memory, in four steps (n_82E28BE0.h), the last just before it is drawn.
    const auto ask = [&](i32 step, i32 i)
    {
        if (u32(i) >= count)
            return;
        if (step == 1)
            mesh::Ask1(m, kept[i]);
        else if (step == 2)
            mesh::Ask2(m, scene, kept[i]);
        else if (step == 3)
            mesh::Ask3(m, scene, kept[i]);
        else
            mesh::Ask4(m, scene, kept[i]);
    };
    const auto askFor = [&](i32 i) // (before entry i is drawn; below 0: before the first)
    {
        ask(1, i + 4);
        ask(2, i + 3);
        ask(3, i + 2);
        ask(4, i + 1);
    };

    const auto setState = [&](u32 number, u32 value)
    {
        // (What 822E6F00 asks first: is the state held, or has it this value already?)
        const u32 at = state + 132 + number * 140;
        if (m.U32(at + 4) != 0 || (m.U32(at + 8) != 0 && m.U32(at) == value))
            return;
        ctx.r3.u64 = state;
        ctx.r4.u64 = number;
        ctx.r5.u64 = value;
        GN_CALL(m, 822E6F00, ctx);
    };
    const auto setMaterial = [&]
    {
        const u32 pixel = m.U32(state + 28), vertex = m.U32(state + 20);
        const uint8x16_t minusOne = vreinterpretq_u8_u32(vdupq_n_u32(__builtin_bswap32(0xBF800000)));
        for (u32 i = 0; i < 64; i += 16)
            m.PutRaw128(frame + 80 + i, minusOne);
        ctx.r1.u64 = frame;
        askFor(-4);
        if (pixel != 0)
        {
            ctx.r3.u64 = pixel;
            ctx.r4.u64 = material;
            ctx.r5.u64 = frame + 80;
            GN_CALL(m, 82E1A258, ctx);
        }
        askFor(-3);
        if (vertex != 0)
        {
            ctx.r3.u64 = vertex;
            ctx.r4.u64 = material;
            ctx.r5.u64 = frame + 80;
            GN_CALL(m, 82E23180, ctx);
        }
        askFor(-2);
        if (m.U8(scene.renderer + 270) != 0) // (Bones: 822C6518 does nothing when they are off already.)
        {
            ctx.r3.u64 = scene.renderer;
            ctx.r4.u64 = 0;
            GN_CALL(m, 822C6518, ctx);
        }

        const bool other = m.U8(material + 77) != 0;
        if (m.U8(state + 38) == 0)
            setState(56, other ? 4 : 6);
        else
        {
            setState(56, other ? 0 : 2);
            setState(208, m.U32(state + (other ? 48 : 40)));
            setState(204, m.U32(state + (other ? 52 : 44)));
        }
        if (m.U8(material + 78) == 0)
        {
            setState(60, kind == m.U32(KINDS) || kind == m.U32(KINDS + 8));
            setState(72, 6);
            setState(76, 7);
        }
        else
        {
            setState(60, 1);
            setState(72, kind == m.U32(KINDS) ? 6 : 1);
            setState(76, 1);
        }
        askFor(-1);
    };

    const auto drawKept = [&]
    {
        if (!isSet)
            setMaterial();
        else
            for (i32 i = -4; i < 0; i++)
                askFor(i);
        isSet = true;
        ctx.r1.u64 = scene.frame;
        for (i32 i = 0; i < i32(count); i++)
        {
            ask(1, i + 4);
            ask(3, i + 2);
            if constexpr (!M::journal)
            {
                u64 visible;
                unseen_walk::Answer(kept[i], visible); // (Tells the renderer what is known of this draw.)
            }
            mesh::Draw(m, ctx, scene, kept[i], [&]
            {
                ask(2, i + 3);
                ask(4, i + 1);
            });
        }
        count = 0;
    };
    const auto askWaiting = [&]
    {
        u32 visible;
        if (!M::journal && unseen_walk::g_entries.bytes != 0)
            visible = VisibleAsTold(m, asked, waiting, pass);
        else
            visible = Visible(m, asked, waiting, pass);
        for (; visible != 0; visible &= visible - 1)
            kept[count++] = asked[__builtin_ctz(visible)];
        waiting = 0;
        if (count >= MOST)
        {
            GN_PATH("a bundle with more entries than are kept");
            drawKept();
        }
    };

    // The entries: each instance's follow one another, and the first says how many they are.
    u32 at = first;
    const u32 end = first + u32(entries) * ENTRY;
    do
    {
        u32 runs[BLOCK + 1], many = 0;
        do
        {
            runs[many++] = at;
            AskInstance(m, m.U32(at));
            at += m.U16(at + 12) * ENTRY;
        } while (at < end && many < BLOCK);
        runs[many] = at;
        for (u32 i = 0; i < many; i++)
            if (OnShownLayer(m, m.U32(runs[i])))
                for (u32 entry = runs[i]; entry != runs[i + 1]; entry += ENTRY)
                {
                    asked[waiting++] = entry;
                    if (waiting == BLOCK)
                        askWaiting();
                }
    } while (at < end);
    askWaiting();
    if (count != 0 || !isSet) // (The material is set though nothing may be visible.)
        drawKept();
    ctx.r1.u64 = sp;
    return true;
}
