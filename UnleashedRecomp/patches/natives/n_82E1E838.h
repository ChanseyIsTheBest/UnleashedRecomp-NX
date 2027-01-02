// GUEST_NATIVE(82E1E838, "a single model's meshes drawn", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13")
// 1. r3 = the element (+132 its instance, +140 a map of materials that stand in for others), r4 = a list of meshes (+4 to +8), r5 = the walk's state (+0 the device's holder,
//    +4 the shaders' parameters, +16 the pass), r6 -> flags, r7 = the kind of list (a name). For each mesh: bones, material, the two shaders for it, render states,
//    the material's textures and constants (82E1A258, 82E23180), vertices, indices, lights, draw.
// 2. One to thirty meshes, each with its own material, most with their own list of shaders; most elements have bones.
// 3. Flat: a little waiting at each of a hundred objects met one after the other, and about 0.2 ms more in the four maps that lead to the shaders (nil bytes at 45 and 25).
// 4. The way to the shaders (Choice) is not walked but compared with the last one, all its words side by side. The next mesh's material, its lists and what those
//    hold are asked for a step at a time while this one is worked on. Pairs of counts up and down again (eight a mesh) go: the map and the device's holder keep
//    both shaders alive. A render state that is set already costs three loads instead of a call; pose and lights as in 82E2C1B8.
// 5. The meshes go in order, and each one's calls in the original's.
// 6. About 40 waiting steps of a mesh become 12 beside each other: half of 0.22 ms, and of the 0.2 ms in the maps.
// 7. Nothing. A material or texture set that is not made yet, and a pose with something to do, are asked by the game's own calls.
// 8. No arithmetic. Choice is static, and right in every case: every word that the way to the shaders depends on is read again from live memory before it is used; anything
//    else than last time, and the way is walked. One thread owns it (scene_parts.h).
// Registers: 82E1ECE8 and 82E1EEB8, its callers, and what they call next read none of them.
#include "scene_parts.h"

namespace n_82E1E838
{
    using namespace scene_parts;

    // The way from a material's list of shaders (+12 a map by pass; each: a map by technique, +12 a map of pixel shaders, +24 which kinds it has) to the pair of shared
    // pointers, and everything it read. A technique: a map of vertex shaders, +12 which kinds it has.
    struct alignas(64) Choice
    {
        static constexpr u32 NODES = 16, WORDS = 12;
        u32 list, pass, technique, flags;
        u32 vertex, pixel;             // where the two shared pointers lie
        u32 nodes, words;
        u32 wordAt[WORDS], wordWas[WORDS];
        u32 nodeAt[NODES], noneAt[NODES];
        uint8x16_t nodeWas[NODES];
        bool whole;
    };
    inline Choice g_choices[128];

    template<class M> inline u32 Word(M m, Choice& c, u32 at)
    {
        const u32 raw = m.Raw32(at);
        if (c.words < Choice::WORDS)
        {
            c.wordAt[c.words] = at;
            c.wordWas[c.words++] = raw;
        }
        else
        {
            c.whole = false;
        }
        return __builtin_bswap32(raw);
    }

    // A map's node for a name; its head if it has none, as the game takes it.
    template<class M> inline u32 Walk(M m, Choice& c, u32 map, u32 name, u32 none)
    {
        const u32 head = Word(m, c, map + 4);
        for (u32 node = Word(m, c, head + 4); m.U8(node + none) == 0;)
        {
            if (c.nodes < Choice::NODES)
            {
                c.nodeAt[c.nodes] = node;
                c.noneAt[c.nodes] = node + none;
                c.nodeWas[c.nodes++] = m.Raw128(node);
            }
            else
            {
                c.whole = false;
            }
            const u32 at = m.U32(node + 12);
            if (at == name)
                return node;
            node = m.U32(at < name ? node + 8 : node);
        }
        c.whole = false;
        return head;
    }

    // 82E20840: the pixel shader's kind for the flags (1 a texture's transparency, 2 and 4 the light maps), from the kinds there are (a bit each).
    inline u32 PixelKind(u32 flags, u32 has)
    {
        const u32 f = flags & 7;
        switch (f)
        {
        case 3:
            if ((has & 4) == 0)
                return has >> 1 & 1;
            return has & 8 ? 3 : 2;
        case 5:
            if ((has & 0x10) == 0)
                return has >> 1 & 1;
            return has & 0x20 ? 5 : 4;
        case 6:
            if ((has & 0x10) == 0)
                return has >> 1 & 2;
            return has & 0x40 ? 6 : 4;
        case 7:
            if ((has & 2) != 0)
            {
                if ((has & 0x20) != 0)
                    return has & 0x80 ? 7 : 5;
                return has & 8 ? 3 : 1;
            }
            if ((has & 4) == 0)
                return has >> 2 & 4;
            return has & 0x40 ? 6 : 2;
        default:
            return has >> f & 1 ? f : 0;
        }
    }

    template<class M> [[gnu::noinline, gnu::cold]] void Choose(M m, Choice& c, u32 list, u32 pass, u32 technique, u32 flags)
    {
        c.list = 0; // (no list)
        c.nodes = c.words = 0;
        c.whole = true;
        const u32 shaders = Walk(m, c, list + 12, pass, 45) + 16;
        const u32 vertices = Word(m, c, Walk(m, c, shaders, technique, 25) + 16);
        const u32 vertexKind = (flags & 1) != 0 && (Word(m, c, vertices + 12) & 2) != 0;
        c.vertex = Walk(m, c, vertices, vertexKind, 25) + 16;
        c.pixel = Walk(m, c, shaders + 12, PixelKind(flags, Word(m, c, shaders + 24)), 25) + 16;
        if (!c.whole)
            return;
        c.pass = pass;
        c.technique = technique;
        c.flags = flags & 7;
        c.list = list;
    }

    // Is the way to them still what it was?
    template<class M> inline bool Same(M m, const Choice& c, u32 list, u32 pass, u32 technique, u32 flags)
    {
        if (c.list != list || c.pass != pass || c.technique != technique || c.flags != (flags & 7)) [[unlikely]]
            return false;
        u32 other = 0;
        for (u32 i = 0; i < c.words; i++)
            other |= m.Raw32(c.wordAt[i]) ^ c.wordWas[i];
        uint8x16_t same = vdupq_n_u8(0xFF);
        for (u32 i = 0; i < c.nodes; i++)
        {
            same = vandq_u8(same, vceqq_u8(m.Raw128(c.nodeAt[i]), c.nodeWas[i]));
            other |= m.U8(c.noneAt[i]);
        }
        return other == 0 && (vgetq_lane_u64(vreinterpretq_u64_u8(same), 0) & vgetq_lane_u64(vreinterpretq_u64_u8(same), 1)) == ~0ull;
    }

    inline Choice& PlaceOf(u32 list, u32 flags) { return g_choices[((list >> 4) * 8 + (flags & 7)) * 0x9E3779B1u >> 25]; }

    // 82E16F70 and 82E17068: a shader (a shared pointer, 8 bytes) to the device, if it is another than the last (+20, +28) and none is held (+36).
    template<class M> inline void SetShaders(M m, PPCContext& ctx, u32 holder, u32 vertex, u32 pixel)
    {
        const u32 v = m.U32(vertex), p = m.U32(pixel);
        if (v == 0 || p == 0 || m.U16(holder + 36) != 0)
            return;
        if (m.U32(holder + 20) != v)
        {
            ctx.r3.u64 = holder;
            ctx.r4.u64 = vertex;
            GN_CALL(m, 82E16F70, ctx);
        }
        if (m.U32(holder + 28) != p)
        {
            ctx.r3.u64 = holder;
            ctx.r4.u64 = pixel;
            GN_CALL(m, 82E17068, ctx);
        }
    }

    // 822E6F00: a render state with its stack of values (+132 and 140 bytes a state: the value, +4 held, +8 how many).
    template<class M> inline void State(M m, PPCContext& ctx, u32 holder, u32 state, u32 value)
    {
        const u32 at = holder + state * 140 + 132;
        if (m.Raw32(at + 4) != 0 || (m.Raw32(at + 8) != 0 && m.U32(at) == value))
            return;
        ctx.r3.u64 = holder;
        ctx.r4.u64 = state;
        ctx.r5.u64 = value;
        GN_CALL(m, 822E6F00, ctx);
    }

    // 82E06C40: is a thing of the game's loaded and made?
    template<class M> inline bool Made(M m, PPCContext& ctx, u32 thing)
    {
        if ((m.U8(thing + 4) & 2) != 0) [[likely]]
            return true;
        GN_PATH("not made yet");
        ctx.r3.u64 = thing;
        GN_CALL(m, 82E06C40, ctx);
        return ctx.r3.u8 != 0;
    }

    // The next mesh, a step of its chain at each call, between the long calls of the present one. Nothing of a material is looked at before it is made.
    struct Next
    {
        u32 mesh = 0, material = 0, step = 0;
        u32 textures = 0, floats = 0, floatCount = 0;

        template<class M> void Ask(M m, u32 flags)
        {
            if (mesh == 0)
                return;
            switch (step++)
            {
            case 0:
                material = m.U32(mesh + 60);
                m.Ahead(material);
                m.Ahead(material + 64);
                break;
            case 1:
                if ((m.U8(material + 4) & 2) == 0)
                {
                    mesh = 0;
                    break;
                }
                textures = m.U32(material + 20);
                floats = m.U32(material + 32);
                floatCount = floats != 0 ? std::min((m.U32(material + 36) - floats) >> 3, 12u) : 0;
                if (const u32 shaders = m.U32(material + 12))
                {
                    m.Ahead(shaders + 12);
                    const char* const choice = reinterpret_cast<const char*>(&PlaceOf(shaders, flags));
                    for (u32 i = 0; i < 384; i += 64)
                        __builtin_prefetch(choice + i);
                }
                m.Ahead(textures + 16);
                m.Ahead(floats);
                m.Ahead(floats + 64);
                break;
            case 2:
                for (u32 i = 0; i < floatCount; i++)
                    m.Ahead(m.U32(floats + i * 8));
                if (textures != 0)
                    m.Ahead(textures = m.U32(textures + 16));
                break;
            case 3:
                for (u32 i = 0; i < floatCount; i++)
                    m.Ahead(m.U32(m.U32(floats + i * 8) + 8));
                break;
            }
        }
    };
}

template<class M> inline bool Native_82E1E838(M m, PPCContext& ctx)
{
    using namespace n_82E1E838;
    const u32 element = ctx.r3.u32, list = ctx.r4.u32, walk = ctx.r5.u32, flagsAt = ctx.r6.u32, kind = ctx.r7.u32;
    const u32 first = list != 0 ? m.U32(list + 4) : 0, count = first != 0 ? u32(i32(m.U32(list + 8) - first) >> 3) : 0;
    if (count == 0)
        return true;

    const auto meshAt = [m, first](u32 i) { return m.U32(first + i * 8); };
    const auto askMesh = [m](u32 mesh) { m.Ahead(mesh + 12); m.Ahead(mesh + 60); };
    const u32 holder = m.U32(walk), parameters = m.U32(walk + 4), instance = m.U32(element + 132);
    askMesh(meshAt(0));
    if (count > 1)
        askMesh(meshAt(1));
    m.Ahead(instance + 336);
    m.Ahead(instance + 348);
    for (u32 state : { 56, 60, 72, 76, 204, 208 })
        m.Ahead(holder + state * 140 + 132);

    const u32 device = m.U32(holder), constants = m.U32(m.U32(parameters)), pass = m.U32(walk + 16), technique = m.U32(0x83396E64);
    const u32 flags = m.U32(flagsAt), pose = m.U32(instance + 348);
    const bool usual = kind == m.U32(0x83396E5C), others = m.U32(element + 148) != 0, mine = Mine();
    if (pose != 0)
        m.Ahead(pose + 64);
    m.Ahead(m.U32(instance + 336));
    LightRegisters registers;
    Choice walked;
    const u64 stack = ctx.r1.u64;
    for (u32 i = 0; i < count; i++)
    {
        const u32 mesh = meshAt(i);
        Next next;
        if (i + 1 < count)
            next.mesh = meshAt(i + 1);
        if (i + 2 < count)
            askMesh(meshAt(i + 2));

        u32 material = m.U32(mesh + 60);
        m.Ahead(material);
        m.Ahead(material + 64);
        bool byCalls = false, bones = PoseToShader(m, ctx, pose, parameters, constants, m.U32(mesh + 28), m.U32(mesh + 24), &byCalls);
        next.Ask(m, flags);

        if (others)
        {
            GN_PATH("another material");
            if (const u32 node = Find<25>(m, m.U32(m.U32(element + 144) + 4), material))
                material = m.U32(node + 16);
        }
        if (!Made(m, ctx, material)) [[unlikely]]
            return true;

        if (const u32 shaders = m.U32(material + 12))
        {
            const u32 textures = m.U32(material + 20);
            m.Ahead(m.U32(material + 32));
            const u32 want = flags | (textures != 0 && Made(m, ctx, textures) ? m.U8(textures + 44) & 1 : 0);
            Choice& c = mine ? PlaceOf(shaders, want) : walked;
            if (!mine || !Same(m, c, shaders, pass, technique, want)) [[unlikely]]
            {
                GN_PATH("the way to the shaders walked");
                Choose(m, c, shaders, pass, technique, want);
            }
            SetShaders(m, ctx, holder, c.vertex, c.pixel);
        }
        next.Ask(m, flags);

        const u32 own = m.U8(material + 78);
        State(m, ctx, holder, 60, own != 0 || usual ? 1 : 0);
        State(m, ctx, holder, 72, own == 0 || usual ? 6 : 1);
        State(m, ctx, holder, 76, own != 0 ? 1 : 7);

        // The texture slots' numbers, in this function's frame as in the original's: all -1 before the two halves of the material.
        const u32 pixelShader = m.U32(holder + 28), vertexShader = m.U32(holder + 20), numbers = u32(stack) - 304 + 96;
        for (u32 k = 0; k < 64; k += 16)
            m.PutRaw128(numbers + k, vreinterpretq_u8_u32(vdupq_n_u32(__builtin_bswap32(0xBF800000))));
        ctx.r1.u64 = stack - 304;
        if (pixelShader != 0)
        {
            ctx.r3.u64 = pixelShader;
            ctx.r4.u64 = material;
            ctx.r5.u64 = numbers;
            GN_CALL(m, 82E1A258, ctx);
        }
        next.Ask(m, flags);
        if (vertexShader != 0)
        {
            ctx.r3.u64 = vertexShader;
            ctx.r4.u64 = material;
            ctx.r5.u64 = numbers;
            GN_CALL(m, 82E23180, ctx);
        }
        ctx.r1.u64 = stack;
        next.Ask(m, flags);
        if (byCalls) [[unlikely]]
            bones = i32(Question(m, ctx, pose, 1)) > 0;
        HasBones(m, ctx, parameters, bones);

        // Sides: what the material wants, and the two depth biases if the holder has some (+38).
        const bool both = m.U8(material + 77) != 0;
        if (m.U8(holder + 38) == 0)
        {
            State(m, ctx, holder, 56, both ? 4 : 6);
        }
        else
        {
            State(m, ctx, holder, 56, both ? 0 : 2);
            State(m, ctx, holder, 208, m.U32(holder + (both ? 48 : 40)));
            State(m, ctx, holder, 204, m.U32(holder + (both ? 52 : 44)));
        }

        if (const u32 declaration = m.U32(mesh + 48); m.U32(holder + 4) != declaration)
        {
            m.Put32(holder + 4, declaration);
            ctx.r3.u64 = device;
            ctx.r4.u64 = declaration;
            GN_CALL(m, 82BE02E0, ctx);
        }
        ctx.r3.u64 = device;
        ctx.r4.u64 = 0;
        ctx.r5.u64 = m.U32(mesh + 44);
        ctx.r6.u64 = 0;
        ctx.r7.u64 = m.U32(mesh + 20);
        ctx.r8.u64 = 1;
        GN_CALL(m, 82BDD0F8, ctx);
        ctx.r3.u64 = device;
        ctx.r4.u64 = m.U32(mesh + 40);
        GN_CALL(m, 82BDD218, ctx);
        Lights(m, ctx, instance, parameters, constants, registers);
        ctx.r3.u64 = device;
        ctx.r4.u64 = 6;
        ctx.r5.u64 = 0;
        ctx.r6.u64 = 0;
        ctx.r7.u64 = m.U32(mesh + 12);
        GN_CALL(m, 82BE5CF0, ctx);
    }
    return true;
}
