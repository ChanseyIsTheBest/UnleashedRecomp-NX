// Frame generation (SwitchFrameGeneration; gpu/lsfg, the renut ultimate base's LSFG). A part of video.cpp.
//
// While it is on, a frame's last picture goes into one of two targets of our own in place of a swap chain's image (OutputTexture; whatever draws
// that picture: the game itself, the held last copy, the brightness pass over the intermediary texture). After the frame's lists the
// picture is handed over (FrameGenerationSubmit): the generator's chain runs on our queue behind them, and LSFG's own thread, which has a queue of
// its own, shows the generated picture and ours. Only that thread takes swap images then: before we do again, or before the swap chain is made
// anew, FrameGenerationDrain has it finish. With the option off nothing here is made or called: one comparison a frame.
//
// The base's rules (its present.cpp): the targets have the output's size, are not compressed, and are used in turns. Where the generator works at
// that size they are its own two inputs; where it works at a smaller one (docked) they are kept for two frames, and shown from.

struct FrameGeneration
{
    enum class Target
    {
        HISTORY, // The generator's input.
        KEPT, // Copied into its input, and shown.
        COPIED // Copied for both (the options for the other two are off).
    };

    bool on = false; // The option at the last look.
    bool planned = false; // It can run, from what is known before the frame.
    bool vsync = true;
    bool frame = false; // This frame's picture goes to it.
    bool handedOver = false; // Frames went to it since the last FrameGenerationDrain: the swap chain is its thread's.
    uint32_t turn = 0;
    Target target = Target::COPIED;
    std::unique_ptr<RenderTexture> textures[2];
    uint32_t width = 0;
    uint32_t height = 0;
    std::chrono::steady_clock::time_point retry{}; // Not before this again: there was no memory for the textures.
};
static FrameGeneration g_frameGeneration;

namespace lsfg_present = renut::gpu::lsfg_present;

// SwitchLsfgSceneOnly (scene_only.inl): the interface is kept out of the generator's pictures, and laid over what is shown. Movies and pictures of the
// interface alone are shown as they are.

// What a draw of the interface's leaves of what is below it, by its blend: PipelineState::interfaceLayer.
enum class InterfaceLayer : uint8_t
{
    None, // The game's own pipeline.
    LeavesOneMinusAlpha,
    LeavesAll,
    LeavesNothing,
    LeavesAlpha
};

struct SceneOnly
{
    struct Rect
    {
        int32_t left, top, right, bottom;
    };
    static constexpr uint32_t MOST_RECTS = lsfg_present::FrameImages::kMostRects;

    // Kept from frame to frame.
    bool prepared = false; // Everything below is there, for the size of FrameGeneration's textures.
    bool refused = false;
    std::chrono::steady_clock::time_point retry{};
    std::unique_ptr<RenderTexture> pictures[2]; // The scene with the interface, by FrameGeneration::turn.
    std::unique_ptr<RenderTexture> inputs[2]; // Docked: the scene at the generator's size.
    uint32_t width = 0, height = 0, inputWidth = 0, inputHeight = 0;
    uint32_t slots[5]{}; // In the texture table: FrameGeneration's two, `pictures`, the test's.
    std::unique_ptr<RenderPipeline> start, startAlpha;
    std::unique_ptr<RenderPipeline> imGui, imGuiAdditive;
    const GuestShader* csdVertexShaders[2]{}; // The game's interface's.
    const GuestShader* movieVertexShader = nullptr;

    // The frame being recorded.
    bool watch = false; // It goes to the generator, with the option on.
    bool expected = false; // The interface is to be kept apart from the scene's copy on.
    bool armed = false; // That copy has not come.
    bool apart = false; // It has: the back buffer is the picture with the interface.
    bool mixed = false; // The generator gets the whole picture.
    bool movie = false;
    bool scene = false; // At the end: there is something to generate from.
    bool whole = false; // The rectangles are the whole screen.
    bool fedInput = false;
    bool throughIntermediary = false;
    InterfaceLayer layer = InterfaceLayer::None;
    Rect rects[MOST_RECTS]{};
    uint32_t rectCount = 0;
    uint32_t draws = 0;
    uint32_t leastDraws = 0; // With a depth buffer: fewer are no scene.
    uint64_t depthDraws = 0; // The counter at the frame's beginning.
    RenderTexture* target = nullptr; // The generator's picture.
    UploadAllocation late{}; // The rectangles, written at the frame's end.
    GammaPassConstants gamma{};

    uint64_t frame = 0;
    uint64_t notBefore = 0; // The frame until which the whole picture goes to the generator.
};
static SceneOnly g_sceneOnly;

static void SceneOnlyForget();
static bool SceneOnlyPrepare(uint32_t width, uint32_t height);
static void SceneOnlyBeginFrame();
static void SceneOnlyCannot(const char* reason);
static bool SceneOnlyTakesCopy();
static void SceneOnlySceneDrawn(const GuestTexture* scene);
static void SceneOnlyMovieDraw();
static void SceneOnlyImGuiDraw(const ImDrawList& list, const ImDrawCmd& cmd, const ImGuiPushConstants& constants);
static bool SceneOnlyImGuiAgain();
static void SceneOnlyEndFrame();
static void SceneOnlyImages(lsfg_present::FrameImages& images);

static plume::Deko3DSwapChain* FrameGenerationSwapChain()
{
    return static_cast<plume::Deko3DSwapChain*>(g_swapChain.get());
}

static void FrameGenerationDrain()
{
    if (g_frameGeneration.handedOver)
    {
        lsfg_present::Drain();
        g_frameGeneration.handedOver = false;
    }
}

// The frame before is presented; first thing before the swap chain is looked at for the next one. True while the swap chain is LSFG's.
static bool FrameGenerationBeforeSwapChain()
{
    auto& generation = g_frameGeneration;
    generation.frame = false;
    const bool on = Config::SwitchFrameGeneration != EFrameGeneration::Off;
    if (!on && !generation.on)
        return false;

    // Asked once more when it has just been turned off: it forgets then what failed, and lets go of the frame rate.
    const bool vsync = Config::VSync;
    generation.planned = lsfg_present::Planned(g_swapChain->getWidth(), g_swapChain->getHeight(), g_swapChain->getTextureCount()) != 0;
    if (!generation.planned || !g_swapChainValid || g_swapChain->needsResize() || vsync != generation.vsync)
        FrameGenerationDrain();

    generation.on = on;
    generation.vsync = vsync;
    return generation.handedOver;
}

// The swap chain is valid. True: the next frame's picture goes to the generator, and no swap image is to be taken.
static bool FrameGenerationTakesFrame()
{
    auto& generation = g_frameGeneration;
    if (!generation.on || !generation.planned)
        return false;

    const uint32_t width = g_swapChain->getWidth();
    const uint32_t height = g_swapChain->getHeight();
    if (generation.textures[0] == nullptr || generation.width != width || generation.height != height)
    {
        FrameGenerationDrain();
        const auto now = std::chrono::steady_clock::now();
        if (now < generation.retry)
            return false;

        if (generation.textures[0] != nullptr)
        {
            Video::WaitForGPU();
            lsfg_present::ImagesGo();
            g_backBuffer->framebuffers.clear();
            LastCopyForgetSwapImages();
            SceneOnlyForget();
        }

        bool made = true;
        for (auto& texture : generation.textures)
        {
            texture.reset();
            texture = g_device->createTexture(RenderTextureDesc::Texture2D(width, height, 1, BACKBUFFER_FORMAT,
                RenderTextureFlag::RENDER_TARGET | RenderTextureFlag::NO_COMPRESSION));
            made &= texture != nullptr && static_cast<plume::Deko3DTexture*>(texture.get())->valid;
        }
        if (!made)
        {
            for (auto& texture : generation.textures)
                texture.reset();
            generation.retry = now + std::chrono::seconds(10);
            fprintf(stderr, "[lsfg] no memory for two pictures of %ux%u: the usual present, and another try in 10 s\n", width, height);
            return false;
        }
        generation.width = width;
        generation.height = height;
    }

    generation.turn ^= 1;
    if (lsfg_present::HistoryTargets(width, height, FrameGenerationSwapChain()->textures[0]->format) && lsfg_present::DrawIntoHistoryNow())
        generation.target = FrameGeneration::Target::HISTORY;
    else
        generation.target = lsfg_present::DrawIntoSlotNow() ? FrameGeneration::Target::KEPT : FrameGeneration::Target::COPIED;
    g_sceneOnly.prepared = g_post.sceneOnly && SceneOnlyPrepare(width, height);
    generation.frame = true;
    return true;
}

// Before the frame's lists are submitted: LSFG's thread may still show this frame's target from two frames ago.
static void FrameGenerationBeforeSubmit()
{
    const auto& generation = g_frameGeneration;
    if (generation.target != FrameGeneration::Target::COPIED)
        lsfg_present::BeforeDraw(generation.target == FrameGeneration::Target::HISTORY ? generation.turn : 2 + generation.turn);
}

// SwitchLsfgDumpFrames: the frame's number if what is shown of it is to be saved, else 0.
static uint32_t FrameGenerationSaves()
{
    if (Config::SwitchLsfgDumpFrames.Value.empty()) [[likely]]
        return 0;
    const uint32_t frame = uint32_t(FrameDumpNumber());
    const char* at = Config::SwitchLsfgDumpFrames.Value.c_str();
    uint32_t first, last;
    int read;
    while (sscanf(at, " %u-%u%n", &first, &last, &read) == 2)
    {
        if (frame >= first && frame <= last)
            return frame;
        at += read;
    }
    return 0;
}

// After them, on the same thread.
static void FrameGenerationSubmit()
{
    auto& generation = g_frameGeneration;
    const auto image = [&](uint32_t index) { return &static_cast<const plume::Deko3DTexture*>(generation.textures[index].get())->image; };

    lsfg_present::FrameImages images;
    if (generation.target == FrameGeneration::Target::HISTORY)
    {
        images.history[0] = image(0);
        images.history[1] = image(1);
        images.drawn = int(generation.turn);
    }
    else if (generation.target == FrameGeneration::Target::KEPT)
    {
        images.kept = int(2 + generation.turn);
    }
    if (g_sceneOnly.watch)
        SceneOnlyImages(images);
    images.save = FrameGenerationSaves();
    generation.handedOver = true;
    lsfg_present::SubmitFrame(FrameGenerationSwapChain(), *image(generation.turn), images);
}
