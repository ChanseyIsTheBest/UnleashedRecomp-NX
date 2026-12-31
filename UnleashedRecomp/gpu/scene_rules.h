#pragma once

// The scene's passes and draws on the Switch: when each change of gpu/scene_passes.inl may act, in one place and without the
// renderer's state, so that tools/deko3d/scene_rules_test.py can hold the same rules against a small model of the GPU.
//
// Credits: the ideas come from renut-ultimate (GPL-3.0), the ports named at each rule, and from this port's own logs.
#include <cstdint>

namespace scene_rules
{
    // ---- SwitchDepthPrepass (this port's own; the base has none, its port 100 is about the positions it needs).
    //
    // From the first joining draw after the scene's depth clear on, the draws that join are recorded a second time, depth only,
    // into a command list the GPU runs first. The frame's own list does not change by a word: same draws, same order, same tests.
    // What it may leave out is then left out by the GPU: a pixel behind the depth the joined draws will end up with.
    //
    // Why the picture is the same. Let P be the nearest depth the joined draws have at a sample. The runs with and without a pre-pass
    // differ at a sample only while the joined draw that has P is still to come and neither run holds a depth nearer than P. That draw passes in
    // both then (its test lets an equal depth pass: >= with a reversed buffer, <= with a usual one), replaces every channel and writes
    // P: the runs are equal from there on. In between:
    // - a draw that writes depth and replaces the colour, whatever its test, its shader's depth and its discards: nearer than P it passes in
    //   both runs or in neither, and makes them equal if it passes; else both depths stay no nearer than P;
    // - a draw that writes no depth may do anything to the colour of that target: where the runs differ it is overwritten.
    // One that writes depth and leaves some of the old colour ends the group: it could keep the joined draw from passing over it.
    // When the pre-pass is closed every joined draw has been made, so no sample differs any more: whatever comes after (a copy of the
    // target, another target, a clear) sees the same images. tools/deko3d/scene_rules_test.py tries it on random lists of draws.
    enum class PrepassRole : uint8_t
    {
        Joins, // recorded into the pre-pass too
        Stays, // only in the frame's own list; the pre-pass stays open
        Breaks // nothing joins from this draw on
    };

    struct PrepassDraw
    {
        bool sameColor;       // draws into the group's colour surface
        bool sameDepth;       // and tests against its depth surface
        bool noDepthBuffer;   // or has no depth buffer at all
        bool writesDepth;     // depth test and depth writes on
        bool groupTest;       // its depth test is the group's
        bool replacesColor;   // every channel written, nothing of the old colour kept
        bool plainPixels;     // its pixel shader is known: it writes no depth, no memory, and discards by the alpha test alone
        bool alphaTested;     // alpha test or alpha to coverage: which samples it writes is known only after its shader
        bool readsInVertex;   // its vertex shader reads textures, whose barriers are in the frame's own list
        bool fromBuffers;     // vertices of vertex buffers (not a DrawPrimitiveUP)
    };

    constexpr PrepassRole PrepassRoleOf(const PrepassDraw& draw)
    {
        if (!draw.sameColor || !(draw.sameDepth || draw.noDepthBuffer))
            return PrepassRole::Breaks;
        if (!draw.writesDepth || draw.noDepthBuffer)
            return PrepassRole::Stays;
        if (!draw.replacesColor)
            return PrepassRole::Breaks;
        if (!draw.groupTest || !draw.plainPixels || draw.alphaTested || draw.readsInVertex || !draw.fromBuffers)
            return PrepassRole::Stays;
        return PrepassRole::Joins;
    }

    // The scene's own pass, not a small picture beside it: at least half of the pixels the game draws its scene with.
    constexpr bool PrepassPassLargeEnough(uint32_t width, uint32_t height, uint32_t sceneWidth, uint32_t sceneHeight)
    {
        return width != 0 && height != 0 && uint64_t(width) * height * 2 >= uint64_t(sceneWidth) * sceneHeight;
    }

    // SwitchDepthPrepassMaxIndices: a mesh of many vertices costs its vertices twice and hides no more than a coarse one.
    constexpr bool PrepassDrawWorthIt(uint32_t indices, int32_t maxIndices)
    {
        return maxIndices <= 0 || indices <= uint32_t(maxIndices);
    }

    // SwitchDepthPrepassPixelsPerIndex: the draws that hide much for their vertices, measured by the game itself. `pixels`: what the draw
    // passed in the scene's pass of an earlier frame, whether or not it was in that frame's pre-pass: what it hides is no more than that.
    // `before`: the same of the draws made before it in this frame: it can hide no more than they drew (the scene's first wall hides nothing;
    // whatever comes behind it later fails against it as ever). A draw that was in keeps its place down to half of the limit, so that it
    // does not come and go. A draw costs its indices and as much as 150 more (the hub's shadow maps on the console: 5.6 ns a vertex, 0.65 us
    // a draw). A draw that is left out is only made later, in the frame's own list, with the same test.
    constexpr uint32_t PREPASS_DRAW_COST = 150;

    constexpr bool PrepassDrawHides(uint64_t pixels, uint64_t before, uint64_t indices, uint32_t pixelsPerIndex, bool wasIn)
    {
        const uint64_t hides = pixels < before ? pixels : before;
        return hides != 0 && hides * (wasIn ? 2 : 1) >= (indices + PREPASS_DRAW_COST) * pixelsPerIndex;
    }

    // When a frame's draws are measured: every so many frames, and soon when many of the last frame's draws were not known.
    constexpr uint32_t PREPASS_MEASURE_EVERY = 30, PREPASS_MEASURE_SOON = 4;

    constexpr bool PrepassMeasuresFrame(uint32_t framesSince, uint32_t draws, uint32_t unknown)
    {
        return framesSince >= PREPASS_MEASURE_EVERY || (framesSince >= PREPASS_MEASURE_SOON && unknown > 8 && unknown * 16 > draws);
    }

    // SwitchDepthPrepassWholePass: a draw that stays out may open the group too, if it writes depth as the group will: what is drawn before the
    // first joining draw is then tested against the joined draws' depth as well (at the hub the alpha-tested draws come first).
    constexpr bool PrepassMayBeginWith(const PrepassDraw& draw, PrepassRole role)
    {
        return role == PrepassRole::Stays && draw.sameColor && draw.sameDepth && draw.writesDepth && draw.groupTest;
    }

    // ---- SwitchSceneR11G11B10 (the base's port 75, renut_format_7e3_rg11b10). The scene's RGBA16F targets and the single-level textures
    // they are resolved into, by the same rule, so that a resolve still finds two images made alike. Not exact.
    constexpr bool SmallSceneFormat(bool rgba16f, bool target, bool flat, uint32_t width, uint32_t height, uint32_t sceneWidth,
        uint32_t sceneHeight)
    {
        return rgba16f && target && flat && PrepassPassLargeEnough(width, height, sceneWidth, sceneHeight);
    }

    // ---- SwitchShadowCullIndices (the base's banjo_renut_shadow_cull_indices): a small caster in a shadow map, a square depth buffer drawn
    // without a colour target. Not exact.
    constexpr bool ShadowMap(bool colorTarget, bool depthBuffer, uint32_t width, uint32_t height)
    {
        return !colorTarget && depthBuffer && width == height && width >= 256;
    }

    constexpr bool SmallShadowCaster(bool shadowMap, uint32_t indices, int32_t maxIndices)
    {
        return shadowMap && maxIndices > 0 && indices <= uint32_t(maxIndices);
    }

    // ---- SwitchReflectionHalfRate (after the base's pgr3_cube_half_rate). Not exact.
    constexpr bool ReflectionTarget(bool rgba8, bool depthBuffer, bool sameSize, bool clearsBoth, uint32_t width, uint32_t height,
        uint32_t sceneWidth, uint32_t sceneHeight)
    {
        return rgba8 && depthBuffer && sameSize && clearsBoth && uint64_t(width) * height * 2 <= uint64_t(sceneWidth) * sceneHeight &&
            uint64_t(width) * height * 32 >= uint64_t(sceneWidth) * sceneHeight;
    }

    // One such picture, by the frames its clears came in. Two clears in a frame: two reflections share it, and it is drawn every time.
    struct ReflectionRate
    {
        uint32_t clearFrame = 0; // the frame of its last clear (frames count from 1)
        uint32_t drawnFrame = 0; // the last frame it was drawn in
        bool shared = false;

        // At a clear of it in `frame`: whether the clear and the draws after it are left out.
        constexpr bool Skips(uint32_t frame)
        {
            if (clearFrame == frame)
                shared = true;
            const bool skip = !shared && drawnFrame != 0 && drawnFrame + 1 == frame;
            clearFrame = frame;
            if (!skip)
                drawnFrame = frame;
            return skip;
        }
    };

    // ---- SwitchHalfSizeLayers (the base's half_layer_rule.h, ports 1767 and 1953, from svr2007-nx, seaman-271). Not exact.
    // A layer drawn over the scene: scene = scene * k + c, with k = 1 (additive) or 1 - a (drawn over), and c the shader's colour times its
    // source factor. n layers: scene * (k1 k2 .. kn) + C, and C is what the same layers leave in a target that began black. So the small
    // target's colour is blended as the scene's would be, its alpha (begun at 1) holds k1 k2 .. kn, and one pass writes
    // scene * alpha + colour.
    struct LayerDraw
    {
        bool listed;           // its pixel shader is
        bool adds;             // blended, source plus destination, the source factor no reader of the scene
        bool keepsOrCovers;    // the destination factor is one, or one minus the source's alpha
        bool writesColor;      // red, green and blue
        bool triangles;
        bool testsDepth;       // against a depth buffer of the target's size
        bool writesDepth;
        bool plainTarget;      // one sample, 8 or 16 bits a channel with an alpha (it holds what is left of the scene), large enough
    };

    constexpr bool HalfSizeLayer(const LayerDraw& draw)
    {
        return draw.listed && draw.adds && draw.keepsOrCovers && draw.writesColor && draw.triangles && draw.testsDepth && !draw.writesDepth &&
            draw.plainTarget;
    }

    constexpr uint32_t Half(uint32_t size)
    {
        return (size + 1) / 2;
    }

    // When it is worth the two passes it costs: while a frame draws many layers, and for a while after the last such frame, so that a scene
    // does not change to and fro. A frame that needs a third pass draws the rest of its layers whole; where the draws between them come and
    // go, the same layer was small in one frame and whole in the next ("it made entrance fog blink"). So from the first such frame on they
    // are all whole, until the frames of many layers are over (port 1953).
    class HalfLayerGate
    {
    public:
        static constexpr uint32_t HOLD_FRAMES = 90;
        static constexpr uint32_t PASSES_PER_FRAME = 2; // another draw between two layers ends a pass

        // A layer is drawn in `frame` (any number that grows): asked before MayOpen.
        constexpr void Layer(uint32_t frame, uint32_t many)
        {
            if (frame != frame_)
            {
                const uint32_t passed = frame - frame_;
                const uint32_t before = passed == 1 ? layers_ : 0;
                hold_ = before >= many ? HOLD_FRAMES : hold_ > passed ? hold_ - passed : 0;
                if (hold_ == 0 || passed > HOLD_FRAMES)
                    whole_ = false;
                frame_ = frame;
                layers_ = passes_ = 0;
            }
            layers_++;
        }

        // For a layer with no pass open.
        constexpr bool MayOpen()
        {
            whole_ |= passes_ >= PASSES_PER_FRAME;
            return hold_ != 0 && !whole_;
        }

        constexpr void Opened()
        {
            passes_++;
        }

    private:
        uint32_t frame_ = 0;
        uint32_t layers_ = 0, passes_ = 0, hold_ = 0;
        bool whole_ = false;
    };

    // ---- SwitchEarlyDepthShaders (the base's port 751): the depth test before a listed shader in a draw that writes depth.
    constexpr bool EarlyDepthDraw(bool listed, bool testsDepth, bool writesDepth, bool alphaTested, bool stencil)
    {
        return listed && testsDepth && writesDepth && !alphaTested && !stencil;
    }

    // ---- SwitchDepthReadsBeforeClears (after the base's port 1256, render/zcull_clear_rule.h, and this port's
    // SwitchEagerDepthTransitions).
    //
    // A depth buffer left with pending resolves (the shadow maps) is sampled from its own image. Moving it to the layout for reading
    // decompresses it, for which it is bound as the depth target, and deko3d drops the Zcull data of the target bound before. Made at
    // the scene's first draw that samples it, that is after the scene's clear: the scene then has no Zcull data at all. Made just before
    // the clear, the clear gives the scene its data and nothing takes them away.
    struct WaitingDepth
    {
        bool cleared;         // it is the buffer being cleared
        bool depthFormat;     // a depth buffer
        bool singleSampled;
        bool pendingResolves; // some texture still reads it
        bool attachment;      // in a depth target's layout
    };

    constexpr bool ReadBeforeClear(const WaitingDepth& surface)
    {
        return !surface.cleared && surface.depthFormat && surface.singleSampled && surface.pendingResolves && surface.attachment;
    }

    // ---- Checks, made by the compiler.
    static_assert([]
        {
            ReflectionRate rate;
            // Drawn in the first frame, kept in the second, and so on; drawn after a frame without it; once shared, always drawn.
            if (rate.Skips(1) || !rate.Skips(2) || rate.Skips(3) || !rate.Skips(4) || rate.Skips(6) || !rate.Skips(7))
                return false;
            return !rate.Skips(7) && !rate.Skips(8) && !rate.Skips(9) && !rate.Skips(10);
        }());
    static_assert([]
        {
            HalfLayerGate gate;
            const auto frame = [&](uint32_t number, uint32_t layers, uint32_t passes) // how many passes opened, of `passes` wanted
                {
                    uint32_t opened = 0;
                    for (uint32_t i = 0; i < layers; i++)
                    {
                        gate.Layer(number, 8);
                        if (i < passes && gate.MayOpen())
                        {
                            gate.Opened();
                            opened++;
                        }
                    }
                    return opened;
                };
            // Many layers open it a frame later; it holds 90 frames; a third pass closes it until the many layers are over.
            if (frame(1, 9, 1) != 0 || frame(2, 9, 1) != 1 || frame(3, 1, 1) != 1 || frame(60, 1, 1) != 1 || frame(200, 1, 1) != 0)
                return false;
            return frame(201, 9, 0) == 0 && frame(202, 9, 3) == 2 && frame(203, 9, 1) == 0 && frame(400, 9, 1) == 0 && frame(401, 9, 1) == 1;
        }());
    static_assert(PrepassDrawHides(700, 9000, 200, 2, false) && !PrepassDrawHides(699, 9000, 200, 2, false) && PrepassDrawHides(350, 9000, 200, 2, true) &&
        !PrepassDrawHides(349, 9000, 200, 2, true) && !PrepassDrawHides(9000, 100, 200, 2, false) && !PrepassDrawHides(0, 0, 0, 0, true));
    static_assert(PrepassMeasuresFrame(30, 600, 0) && !PrepassMeasuresFrame(29, 600, 30) && PrepassMeasuresFrame(4, 600, 40) &&
        !PrepassMeasuresFrame(3, 600, 600) && !PrepassMeasuresFrame(10, 10, 8));
    static_assert(ShadowMap(false, true, 1024, 1024) && !ShadowMap(true, true, 1024, 1024) && !ShadowMap(false, true, 1280, 720));
    static_assert(SmallShadowCaster(true, 40, 40) && !SmallShadowCaster(true, 41, 40) && !SmallShadowCaster(true, 1, 0));
    static_assert(ReflectionTarget(true, true, true, true, 640, 360, 1280, 720) && !ReflectionTarget(true, true, true, true, 1280, 720, 1280, 720));
}
