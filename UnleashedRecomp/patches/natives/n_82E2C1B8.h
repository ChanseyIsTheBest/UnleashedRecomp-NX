// GUEST_NATIVE(82E2C1B8, "a model's mesh drawn for each of its instances", "r3 r4 r5 r6 r7 r8 r9 r10 f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12 f13 v0 v1 v2 v3 v4 v5 v6 v7 v8 v9 v10 v11 v12 v13")
// HOOKED IN gpu/unseen_walk.inl
// 1. r3 = the mesh's list (+0 the mesh, +12..+16 its instances, 16 bytes each), r4 = the walk's state (+0 the device's holder, +4 the shaders' parameters), r5 = flags (4: no
//    lights). Declaration, vertices and indices are set once; then each instance's light field (8 corners at +176 become 6 sides), its two matrices (+16, +80; an identity if
//    +364 is set), its bones (the pose at +348), its first four lights (+336..+340) go to the constants, and it is drawn.
// 2. Mostly one or a few instances, one or two thirds with lights, few with bones.
// 3. Waiting for memory: the instance's six lines, then its list of lights, then each light; the light field alone is 0.1 ms in 82E17E60. And a search of the "global" map for
//    each light of each draw (82E198A0 to 82E18B28).
// 4. The mesh, the instance and the next two are asked for before the renderer's calls and worked on after them, chains a step a pass; 82E17E60, 82E17AF0, 82E17CB0, 82E18420,
//    82E1C3D8, 82E198A0, 82E19308 and the pose's three functions are written in, straight into the device (no stack between); the four lights' registers are found
//    once a call, together (scene_parts.h). Nothing is worked out for a shader without a light field.
// 5. Instances are drawn in their order; within one, only the last value of a register counts.
// 6. Of 117 hot lines six hold half of the samples, all loads that come too early: 0.4 ms with 82E17E60, half expected.
// 7. Nothing. A pose of another class, or one with something left to do, is asked by the game's own calls (path "pose by calls").
// 8. The light field's sums in the original's order, four at a time as there. Its colour for no light is copied as it is (82E17DE0 is called).
// Registers: 82E2C698, its only caller, and what it calls next read none of them.
#include "scene_parts.h"

namespace n_82E2C1B8
{
    using namespace scene_parts;

    template<class M> inline void Copy4(M m, u32 to, u32 from)
    {
        const uint8x16_t a = m.Raw128(from), b = m.Raw128(from + 16), c = m.Raw128(from + 32), d = m.Raw128(from + 48);
        m.PutRaw128(to, a), m.PutRaw128(to + 16, b), m.PutRaw128(to + 32, c), m.PutRaw128(to + 48, d);
    }

    // The sides of the box are the means of their four corners (82E17E60; the quarter is the game's constant at 8209903C).
    template<class M> inline void LightField(M m, u32 to, u32 from)
    {
        float32x4_t c[8];
        for (u32 i = 0; i < 8; i++)
            c[i] = m.V4(from + i * 16);
        const float32x4_t k = vdupq_n_f32(0.25f);
        const float32x4_t c01 = vaddq_f32(c[0], c[1]), c23 = vaddq_f32(c[2], c[3]), c45 = vaddq_f32(c[4], c[5]), c67 = vaddq_f32(c[6], c[7]);
        const float32x4_t even = vaddq_f32(vaddq_f32(vaddq_f32(c[0], c[2]), c[4]), c[6]), odd = vaddq_f32(vaddq_f32(vaddq_f32(c[1], c[3]), c[5]), c[7]);
        m.PutV4(to, vmulq_f32(k, even));
        m.PutV4(to + 16, vmulq_f32(k, odd));
        m.PutV4(to + 32, vmulq_f32(k, vaddq_f32(c01, c45)));
        m.PutV4(to + 48, vmulq_f32(k, vaddq_f32(c23, c67)));
        m.PutV4(to + 64, vmulq_f32(k, vaddq_f32(c01, c23)));
        m.PutV4(to + 80, vmulq_f32(k, vaddq_f32(c45, c67)));
    }

    // An instance's lines: matrices, light field, lights, pose. Then what those lead to.
    template<class M> inline void Ask(M m, u32 instance)
    {
        for (u32 at = 16; at < 304; at += 64)
            m.Ahead(instance + at);
        m.Ahead(instance + 303);
        m.Ahead(instance + 336);
        m.Ahead(instance + 364);
    }
    template<class M> inline void AskMore(M m, u32 instance)
    {
        m.Ahead(m.U32(instance + 336));
        if (const u32 pose = m.U32(instance + 348)) [[unlikely]]
        {
            m.Ahead(pose);
            m.Ahead(pose + 64);
            m.Ahead(pose + 224);
        }
    }
}

template<class M> inline bool Native_82E2C1B8(M m, PPCContext& ctx)
{
    using namespace n_82E2C1B8;
    const u32 list = ctx.r3.u32, walk = ctx.r4.u32, flags = ctx.r5.u32;
    const u32 mesh = m.U32(list), first = m.U32(list + 12), holder = m.U32(walk), parameters = m.U32(walk + 4);
    m.Ahead(mesh + 12);
    m.Ahead(mesh + 48);
    m.Ahead(holder);
    m.Ahead(parameters + 228);
    const u32 count = first != 0 ? u32(i32(m.U32(list + 16) - first) >> 4) : 0;
    const auto instance = [m, first](u32 i) { return m.U32(first + i * 16); };
    if (count != 0)
        Ask(m, instance(0));
    if (count > 1)
        Ask(m, instance(1));

    const u32 device = m.U32(holder), declaration = m.U32(mesh + 48);
    if (m.U32(holder + 4) != declaration)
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
    if (count != 0)
        AskMore(m, instance(0));
    ctx.r3.u64 = device;
    ctx.r4.u64 = m.U32(mesh + 40);
    GN_CALL(m, 82BDD218, ctx);
    if (count == 0)
        return true;

    const u32 triangles = m.U32(mesh + 12), boneCount = m.U32(mesh + 24), boneList = m.U32(mesh + 28);
    const u32 constants = m.U32(m.U32(parameters)); // (the device again, by way of the parameters)
    const u32 fieldAt = m.U8(parameters + 254), worldAt = m.U8(parameters + 228), beforeAt = m.U8(parameters + 271) != 0 ? m.U8(parameters + 238) : 255;
    const bool lit = (m.U32(flags) & 4) == 0;
    LightRegisters registers;
    for (u32 i = 0; i < count; i++)
    {
        const u32 it = instance(i);
        if (i + 1 < count)
            AskMore(m, instance(i + 1));
        if (i + 2 < count)
            Ask(m, instance(i + 2));
        const bool still = m.Raw32(it + 364) != 0;
        u64 vertexDirty = 0, pixelDirty = 0;
        if (fieldAt != 255)
        {
            LightField(m, PixelRegister(constants, fieldAt), it + 176);
            pixelDirty = Dirty(fieldAt, 6);
        }
        if (worldAt != 255)
        {
            Copy4(m, VertexRegister(constants, worldAt), still ? 0x833971A0 : it + 16);
            vertexDirty = Dirty(worldAt, 4);
        }
        if (beforeAt != 255)
        {
            Copy4(m, VertexRegister(constants, beforeAt), still ? 0x833971A0 : it + 80);
            vertexDirty |= Dirty(beforeAt, 4);
        }
        if (vertexDirty != 0)
            Or64(m, constants, vertexDirty);

        if (pixelDirty != 0)
            Or64(m, constants + 8, pixelDirty);

        HasBones(m, ctx, parameters, PoseToShader(m, ctx, m.U32(it + 348), parameters, constants, boneList, boneCount));
        if (lit)
            Lights(m, ctx, it, parameters, constants, registers);

        ctx.r3.u64 = device;
        ctx.r4.u64 = 6;
        ctx.r5.u64 = 0;
        ctx.r6.u64 = 0;
        ctx.r7.u64 = triangles;
        GN_CALL(m, 82BE5CF0, ctx);
    }
    return true;
}
