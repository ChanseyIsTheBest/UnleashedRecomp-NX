#pragma once

// Shared by n_82E1A258.h, n_82E2C1B8.h and n_82E1E838.h (guest_native.h is included before): a shader's registers by name, the device's constants and their dirty bits, an
// instance's pose and lights.
//
// A std::map's node: +0 less, +4 up, +8 more, +12 the name, then the value; a byte behind it says that it is none (only the head, which ends every way down). The map
// has its head at +4 and its size at +8; the head's +4 is the root. Names are addresses of the game's interned texts.

namespace scene_parts
{
    using namespace guest_native;

    constexpr u32 NONE = 21; // a map to registers: +16 the first, +17 how many

    template<u32 None = NONE, class M> inline u32 Find(M m, u32 node, u32 name)
    {
        while (m.U8(node + None) == 0)
        {
            const u32 at = m.U32(node + 12);
            if (at == name)
                return node;
            node = m.U32(at < name ? node + 8 : node);
        }
        return 0;
    }

    // The searches of one list of names in one tree: where each ended, and all nodes on the ways there with their first four words as they were. It is static, and right
    // in every case: nothing of it is used before every word that the searches depend on was read again from the live tree and found the same, so memory that was freed,
    // used again or changed is only searched anew. One thread owns it; any other searches.
    struct Paths
    {
        static constexpr u32 NAMES = 16, NODES = 48;
        u32 head, count, nodes;
        u32 root;                // (in the game's byte order, as the names)
        u32 names[NAMES];
        u32 found[NAMES];
        u32 at[NODES];
        uint8x16_t was[NODES];
    };
    inline Paths g_paths[64], g_vertexPaths[64];
    inline u64 g_owner = 0;      // the owner's thread-local region, which no two living threads share

    inline bool Mine()
    {
        u64 self;
        __asm__("mrs %0, tpidrro_el0" : "=r"(self));
        const u64 owner = __atomic_load_n(&g_owner, __ATOMIC_RELAXED);
        if (owner == self) [[likely]]
            return true;
        u64 nobody = 0;
        return owner == 0 && __atomic_compare_exchange_n(&g_owner, &nobody, self, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
    }

    template<class M> [[gnu::noinline, gnu::cold]] void Search(M m, Paths& p, u32 head, const u32* names, u32 count, u32* found)
    {
        p.head = 0; // (no map has it)
        p.root = m.Raw32(head + 4);
        u32 nodes = 0;
        bool whole = count <= Paths::NAMES;
        for (u32 i = 0; i < count; i++)
        {
            const u32 name = __builtin_bswap32(names[i]);
            u32 node = __builtin_bswap32(p.root);
            found[i] = 0;
            while (m.U8(node + NONE) == 0)
            {
                u32 k = 0;
                while (k < nodes && p.at[k] != node)
                    k++;
                if (k == nodes && nodes < Paths::NODES)
                {
                    p.at[nodes] = node;
                    p.was[nodes++] = m.Raw128(node);
                }
                else if (k == nodes)
                {
                    whole = false;
                }
                const u32 at = m.U32(node + 12);
                if (at == name)
                {
                    found[i] = node;
                    break;
                }
                node = m.U32(at < name ? node + 8 : node);
            }
            whole &= found[i] != 0 || node == head;
        }
        if (!whole || nodes == 0)
            return;
        if (nodes & 1)
        {
            p.at[nodes] = p.at[nodes - 1]; // (NODES is even)
            p.was[nodes] = p.was[nodes - 1];
            nodes++;
        }
        for (u32 i = 0; i < Paths::NAMES; i++)
        {
            p.names[i] = i < count ? names[i] : 0;
            p.found[i] = i < count ? found[i] : 0;
        }
        p.count = count;
        p.nodes = nodes;
        p.head = head;
    }

    // The nodes of `count` names (in the game's byte order, zeros up to the next four; found: room up to the next four, 0: the tree has none).
    template<class M> inline void FindAll(M m, u32 head, const u32* names, u32 count, u32* found, Paths (&paths)[64] = g_paths)
    {
        if (!Mine()) [[unlikely]]
        {
            GN_PATH("another thread");
            for (u32 i = 0; i < count; i++)
                found[i] = Find(m, m.U32(head + 4), __builtin_bswap32(names[i]));
            return;
        }
        uint32x4_t sum = vdupq_n_u32(0);
        for (u32 i = 0; i < count; i += 4)
            sum = vaddq_u32(sum, vld1q_u32(names + i));
        Paths& p = paths[((vaddvq_u32(sum) + head + names[0] * 5) * 0x9E3779B1u) >> 26];
        if (p.head == head && p.count == count) [[likely]]
        {
            uint8x16_t a = vdupq_n_u8(0xFF), b = a;
            for (u32 i = 0; i < count; i += 4)
                a = vandq_u8(a, vreinterpretq_u8_u32(vceqq_u32(vld1q_u32(names + i), vld1q_u32(p.names + i))));
            u32 none = m.Raw32(head + 4) ^ p.root;
            for (u32 i = 0; i < p.nodes; i += 2)
            {
                const u32 x = p.at[i], y = p.at[i + 1];
                a = vandq_u8(a, vceqq_u8(m.Raw128(x), p.was[i]));
                b = vandq_u8(b, vceqq_u8(m.Raw128(y), p.was[i + 1]));
                none |= m.U8(x + NONE) | m.U8(y + NONE);
            }
            a = vandq_u8(a, b);
            const u64 same = vgetq_lane_u64(vreinterpretq_u64_u8(a), 0) & vgetq_lane_u64(vreinterpretq_u64_u8(a), 1);
            if (same == ~0ull && none == 0 && m.U8(head + NONE) != 0) [[likely]]
            {
                for (u32 i = 0; i < count; i += 4)
                    vst1q_u32(found + i, vld1q_u32(p.found + i));
                return;
            }
        }
        GN_PATH("searched anew");
        Search(m, p, head, names, count, found);
    }

    // The dirty bits of registers first to first + count - 1 (count over 0), a bit for four of them from the top.
    inline u64 Dirty(u32 first, u32 count) { return u64(INT64_MIN >> (((first + count - 1) >> 2) - (first >> 2))) >> (first >> 2); }

    // Where a float register lies in the device: the vertex shader's from +1920, the pixel shader's from +6016. Their dirty words: +0 and +8.
    inline u32 VertexRegister(u32 device, u32 index) { return (device + ((index + 120) << 4)) & ~15u; }
    inline u32 PixelRegister(u32 device, u32 index) { return (device + ((index + 376) << 4)) & ~15u; }

    template<class M> inline void Or64(M m, u32 at, u64 bits) { m.Put64(at, m.U64(at) | bits); }

    // ---- A pose.

    // What a pose answers to the three questions: how many bones, their matrices, those of the frame before.
    struct Bones { i32 count; u32 now, before; };

    // SWA::CAnimationPose (82BBB910, 82BBB950, 82BB4A28) with nothing left to do before it answers: 82BBB378 and 82BBAFB0 would only look.
    template<class M> inline bool Ready(M m, u32 pose, Bones& bones)
    {
        if (m.Raw32(pose) != __builtin_bswap32(0x820CB294u))
            return false;
        const u32 skeleton = m.U32(pose + 36), other = m.U32(pose + 52), waiting = m.U32(pose + 92);
        if (skeleton == 0 || (m.U8(skeleton + 4) & 2) == 0 || m.Raw32(pose + 44) == 0 || (m.U8(pose + 32) != 0 && m.U32(waiting) != waiting))
            return false;
        if (other != 0 && ((m.U8(other + 4) & 2) == 0 || m.Raw32(pose + 60) == 0 || m.Raw32(pose + 224) != m.Raw32(pose + 228) || m.Raw32(pose + 240) != m.Raw32(pose + 244)))
            return false;
        bones.count = i32(m.U32(pose + 76));
        bones.now = m.U32(pose + 80);
        const u32 before = m.U32(pose + 84);
        bones.before = before != 0 ? before : bones.now;
        return true;
    }

    // 82E18420: a mesh's bones (which: a byte each) from a pose's matrices. first: the register, 255 for none.
    template<class M> inline void Palette(M m, PPCContext& ctx, u32 device, u32 first, u32 matrices, u32 which, u32 count)
    {
        if (first == 255 || matrices == 0)
            return;
        ctx.r3.u64 = device;
        ctx.r4.u64 = first;
        ctx.r5.u64 = matrices;
        ctx.r6.u64 = which;
        ctx.r7.u64 = count;
        GN_CALL(m, 82E18118, ctx);
    }

    template<class M> [[gnu::noinline, gnu::cold]] u32 Question(M m, PPCContext& ctx, u32 pose, u32 which)
    {
        ctx.r3.u64 = pose;
        GN_INDIRECT(m, m.U32(m.U32(pose) + which * 4), ctx);
        return ctx.r3.u32;
    }

    // The shaders' switch for bones, if it is another than the last draw's (822C6518).
    template<class M> [[gnu::noinline, gnu::cold]] void BonesSwitch(M m, PPCContext& ctx, u32 parameters, bool bones)
    {
        GN_PATH("bones on or off");
        ctx.r3.u64 = parameters;
        ctx.r4.u64 = bones;
        GN_CALL(m, 822C6518, ctx);
    }
    template<class M> inline void HasBones(M m, PPCContext& ctx, u32 parameters, bool bones)
    {
        if (m.U8(parameters + 270) != bones)
            BonesSwitch(m, ctx, parameters, bones);
    }

    // The bones of one mesh for an instance's pose, its matrices now and, where the shader wants them, those of the frame before. Returns whether there are any.
    template<class M> inline bool PoseToShader(M m, PPCContext& ctx, u32 pose, u32 parameters, u32 device, u32 which, u32 count, bool* byCalls = nullptr)
    {
        if (pose == 0)
            return false;
        const u32 first = m.U8(parameters + 232), firstBefore = m.U8(parameters + 271) != 0 ? m.U8(parameters + 240) : 255;
        Bones bones;
        if (Ready(m, pose, bones)) [[likely]]
        {
            if (bones.count <= 0)
                return false;
            Palette(m, ctx, device, first, bones.now, which, count);
            Palette(m, ctx, device, firstBefore, bones.before, which, count);
            return true;
        }
        GN_PATH("pose by calls");
        if (byCalls != nullptr)
            *byCalls = true;
        if (i32(Question(m, ctx, pose, 1)) <= 0)
            return false;
        Palette(m, ctx, device, first, Question(m, ctx, pose, 2), which, count);
        Palette(m, ctx, device, firstBefore, Question(m, ctx, pose, 3), which, count);
        return true;
    }

    // ---- Lights.

    // The first registers of the four lights, by the names that lie in the shaders' parameters (+104): the same for all draws with one tree of names.
    struct LightRegisters
    {
        u32 tree = 0;
        alignas(16) u32 found[4];
    };

    template<class M> [[gnu::noinline, gnu::cold]] void NoLight(M m, PPCContext& ctx, u32 parameters, u32 i)
    {
        m.Put8(parameters + 266 + i, 1);
        ctx.r3.u64 = parameters;
        ctx.r4.u64 = i;
        GN_CALL(m, 82E17DE0, ctx);
    }

    // 82E1C3D8 with 82E198A0 and 82E19308: an instance's first four lights (place, colour, range: a register each) to the pixel shader; those it has not are put out once.
    template<class M> inline void Lights(M m, PPCContext& ctx, u32 instance, u32 parameters, u32 device, LightRegisters& registers)
    {
        const u32 first = m.U32(instance + 336), lights = first != 0 ? u32(i32(m.U32(instance + 340) - first) >> 3) : 0;
        if (lights == 0)
            return;
        u32 light[4];
        const u32 shown = lights < 4 ? lights : 4;
        for (u32 k = 0; k < shown; k++)
        {
            light[k] = m.U32(first + k * 8);
            m.Ahead(light[k] + 16);
            m.Ahead(light[k] + 79);
        }
        if (const u32 tree = m.U32(m.U32(parameters + 16) + 16); registers.tree != tree)
        {
            alignas(16) u32 names[4];
            vst1q_u32(names, vreinterpretq_u32_u8(m.Raw128(parameters + 104)));
            FindAll(m, tree, names, 4, registers.found);
            registers.tree = tree;
        }
        u64 dirty = 0;
        for (u32 k = 0; k < shown; k++)
        {
            if (const u32 node = registers.found[k])
            {
                const u32 index = m.U8(node + 16), to = PixelRegister(device, index);
                const uint8x16_t place = m.Raw128(light[k] + 16), colour = m.Raw128(light[k] + 48), range = m.Raw128(light[k] + 64);
                m.PutRaw128(to, place), m.PutRaw128(to + 16, colour), m.PutRaw128(to + 32, range);
                dirty |= Dirty(index, 3);
            }
            m.Put8(parameters + 266 + k, 0);
        }
        if (dirty != 0)
            Or64(m, device + 8, dirty);
        for (u32 k = shown; k < 4; k++)
            if (m.U8(parameters + 266 + k) == 0)
                NoLight(m, ctx, parameters, k);
    }
}
