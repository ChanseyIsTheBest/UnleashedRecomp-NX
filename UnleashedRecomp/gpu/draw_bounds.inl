// Part of video.cpp. SwitchSkipUnseenShadowDraws, SwitchSkipUnseenSceneDraws: a draw whose mesh lies wholly outside the view is not recorded
// (draw_bounds.h: the test, and why the picture is the same). Here: which draws can be tested, the boxes of their meshes, made once each on
// the render thread out of the game's own copy of the buffers, a part of the meshes a frame, and the check, which draws everything and has
// the GPU count what the draws that would be left out give. Uses lean_streams.inl's LeanBufferSettled. Render thread only.
#include <gpu/draw_bounds.h>
#include <gpu/unseen_walk.h>

enum BoundsUntested : uint32_t
{
    BOUNDS_SHADER,    // its vertex shader is not in the list: wind, grass, anything that is not the matrices alone
    BOUNDS_INSTANCED,
    BOUNDS_NO_MESH,   // no index buffer, or vertices in the command itself
    BOUNDS_TOPOLOGY,  // points and lines, which have a width
    BOUNDS_BUFFER,    // written more than once, or being written
    BOUNDS_MESH,      // no box can be made: draw_bounds::Refusal says why
    BOUNDS_WAITING,   // its box comes in one of the next frames
    BOUNDS_UNTESTED_COUNT
};

struct BoundsCounters
{
    uint64_t tested, left, leftIndices, leftByDepth; // the last: outside the near or the far plane alone
    uint64_t walkSeen;                               // not tested: the game's thread has (unseen_walk.inl). The next with the check:
    uint64_t walkUnseen, walkUnseenIndices, walkUnseenInside, walkSeenOutside, unknownOutside;
    uint64_t untested[BOUNDS_UNTESTED_COUNT], untestedIndices[BOUNDS_UNTESTED_COUNT];
    uint64_t refused[draw_bounds::REFUSALS], refusedIndices[draw_bounds::REFUSALS]; // the draws of BOUNDS_MESH
};
static BoundsCounters g_boundsCounters[2]; // the shadow maps', the scene's
static double g_boundsTestMs = 0.0, g_boundsBuildMs = 0.0; // since the last report, with the profiler
static uint64_t g_boundsTests = 0;                         // that g_boundsTestMs is the time of
static uint64_t g_boundsMeshesMade = 0, g_boundsPartsMade = 0; // in all

// The meshes without a box, in all, by why.
struct BoundsRefused
{
    uint64_t meshes, vertices, indices;
    uint32_t largestVertices, largestIndices; // of the one with the most indices
};
static BoundsRefused g_boundsRefused[draw_bounds::REFUSALS];

struct BoundsShader
{
    uint64_t hash;
    uint32_t bones;
};
static constexpr BoundsShader BOUNDS_SHADERS[] =
{
#include <gpu/draw_bounds_shaders.inl>
};
static_assert(std::is_sorted(std::begin(BOUNDS_SHADERS), std::end(BOUNDS_SHADERS), [](const auto& a, const auto& b) { return a.hash < b.hash; }));

// What the box was made from. Buffers by their serial numbers: a new one at an old one's address is another one.
struct BoundsKey
{
    const GuestVertexDeclaration* declaration;
    uint32_t vertices, indices, offset, startIndex, indexCount;
    int32_t baseVertex;
    uint32_t stride;
    uint16_t bones, strip;

    bool operator==(const BoundsKey&) const = default;
};
static_assert(std::has_unique_object_representations_v<BoundsKey>);

struct BoundsKeyHash
{
    using is_avalanching = void;
    uint64_t operator()(const BoundsKey& key) const { return XXH3_64bits(&key, sizeof(key)); }
};

// A cache line, after the one with the key.
struct alignas(64) BoundsMesh
{
    static constexpr uint32_t PASSES = 4;
    uint32_t next[PASSES]{ UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX }; // the entry that was asked for after it, by the frame's passes
    uint32_t frame = 0;                                                      // the last one that asked for it
    uint16_t count = 0;                                                      // none: refused
    draw_bounds::Refusal refusal = draw_bounds::TAKEN;
    uint8_t handed = 0;                                                      // unseen_walk.inl: the game's thread has the boxes
    draw_bounds::Part one;                                                   // a mesh of one part has it here,
    std::unique_ptr<draw_bounds::Part[]> many;                               // another one here

    const draw_bounds::Part* Parts() const { return count == 1 ? &one : many.get(); }
};
static_assert(sizeof(BoundsMesh) == 64 && sizeof(std::pair<BoundsKey, BoundsMesh>) == 128);
static ankerl::unordered_dense::map<BoundsKey, BoundsMesh, BoundsKeyHash> g_boundsMeshes;

static void UnseenHandOver(const BoundsKey& key, BoundsMesh& mesh); // unseen_walk.inl

// What a frame may read of the game's vertices for new boxes, and how many meshes are kept before those of long ago go.
static constexpr uint64_t BOUNDS_BYTES_A_FRAME = 256 << 10;
static constexpr size_t BOUNDS_MESHES = 0x4000;
static constexpr uint32_t BOUNDS_FRAMES_KEPT = 1800;
static uint32_t g_boundsFrame = 0; // g_sceneFrame of the bytes
static uint64_t g_boundsBytesThisFrame = 0;

// The game draws the same meshes in the same order from frame to frame: the entry after the last one is tried before the map is asked, and
// the ones after it are fetched into the cache meanwhile. A wrong guess costs time, never a box: the key is compared.
static uint32_t g_boundsLast = UINT32_MAX;
static uint32_t g_boundsPass = 0;                       // which of the frame's depth buffers, from the first that was asked about
static const GuestSurface* g_boundsPassDepth = nullptr;
static uint32_t g_boundsPassFrame = 0;                  // g_sceneFrame of the two

static BoundsMesh* BoundsFind(const BoundsKey& key)
{
    if (g_boundsPassFrame != g_sceneFrame || g_boundsPassDepth != g_depthStencil)
    {
        g_boundsPass = g_boundsPassFrame != g_sceneFrame ? 0 : std::min(g_boundsPass + 1, BoundsMesh::PASSES - 1);
        g_boundsPassFrame = g_sceneFrame;
        g_boundsPassDepth = g_depthStencil;
    }

    const uint32_t size = uint32_t(g_boundsMeshes.size());
    if (size == 0)
        return nullptr;
    auto* const entries = &*g_boundsMeshes.begin(); // (An array; an entry that is taken out moves another one.)

    uint32_t index = g_boundsLast < size ? entries[g_boundsLast].second.next[g_boundsPass] : UINT32_MAX;
    if (index >= size || entries[index].first != key)
    {
        const auto found = g_boundsMeshes.find(key);
        if (found == g_boundsMeshes.end())
            return nullptr;
        index = uint32_t(found - g_boundsMeshes.begin());
        if (g_boundsLast < size)
            entries[g_boundsLast].second.next[g_boundsPass] = index;
    }
    g_boundsLast = index;

    if (const uint32_t next = entries[index].second.next[g_boundsPass]; next < size)
    {
        if (const uint8_t* const parts = reinterpret_cast<const uint8_t*>(entries[next].second.many.get()); parts != nullptr)
        {
            for (size_t at = 0; at < std::min<size_t>(entries[next].second.count * sizeof(draw_bounds::Part), 256); at += 64)
                __builtin_prefetch(parts + at);
        }
        if (const uint32_t after = entries[next].second.next[g_boundsPass]; after < size)
        {
            __builtin_prefetch(&entries[after].first);
            __builtin_prefetch(&entries[after].second);
        }
    }
    return &entries[index].second;
}

static std::atomic<uint32_t> g_unseenMode{ 0 }; // the game's thread (unseen_walk.inl): 0 off, 1 on, 2 the check: looked at, drawn and counted
static constexpr uint32_t UNSEEN_MODE = 3, UNSEEN_COUNTS = 4, UNSEEN_TIMES = 8;     // the mode's bits, and with them its own counters and clock (the profiler's)
static constexpr uint32_t UNSEEN_CAMERA = 16;                                       // SwitchFsr3 counts the scene's draws (UnseenCounted)
static constexpr uint32_t UNSEEN_SPARES = 32;                                       // SwitchSpareUnseenLooks
static constexpr uint32_t UNSEEN_JUDGED = 64;                                       // SwitchSkipUnseenWalkJudge

// The check (SwitchSkipUnseenCheck): two of the GPU's counters before and after each draw that would be left out, read BOUNDS_CHECKS frames
// later. (Its fence has long been waited for then; an emulator may write a counter some frames after it, and what came into a later frame's
// marks would be counted for the draws of that one: seen as soon as the camera turns, with draws counted that are in the view.)
struct BoundsCheck
{
    static constexpr uint32_t MARKS = 4096, COUNTERS = 2;
    struct Draw
    {
        uint64_t shader;
        uint32_t indices, planes;
        uint8_t scene;
    };
    std::unique_ptr<RenderQueryPool> pool;
    std::vector<Draw> draws; // draw i: marks 2 i and 2 i + 1
};
static constexpr uint32_t BOUNDS_CHECKS = 8;
static_assert(BOUNDS_CHECKS > NUM_FRAMES);
static BoundsCheck g_boundsChecks[BOUNDS_CHECKS];
static uint32_t g_boundsCheckNow = 0;
static uint64_t g_boundsCheckedDraws = 0, g_boundsCheckedSamples = 0, g_boundsWrongDraws = 0;
static uint64_t g_boundsCheckedPrimitives = 0, g_boundsPrimitiveDraws = 0;                      // of the draws whose primitives are counted
static uint64_t g_boundsUncheckedDraws = 0, g_boundsUnreadDraws[size_t(draw_bounds::Reading::BACK) + 1]{}; // past the marks; by draw_bounds::Reading

// The reports of the first `marks` marks say again that the GPU has not written them. An emulator may write a counter after the fence that the
// list ended with: what is read then would be what the slot's last frame left there, two frames old.
static void BoundsForgetMarks(BoundsCheck& check, size_t marks)
{
    // (The pool's memory is the CPU's to write too, uncached; plume hands it out to be read.)
    auto* const words = check.pool != nullptr ? const_cast<volatile uint64_t*>(plume::Deko3DQueryPoolWords(check.pool.get())) : nullptr;
    for (size_t i = 0; words != nullptr && i < marks * BoundsCheck::COUNTERS * 2; i++)
        words[i] = draw_bounds::Report::NOT_WRITTEN;
}

enum class BoundsVerdict : uint8_t
{
    Draw,
    Leave,
    Check // drawn between two marks
};

// Which of the two a draw belongs to, if its key is on: 0 a shadow map's, 1 the scene's (any other target with a depth buffer but the
// back buffer), -1 none. What a draw writes, blends or tests does not matter: it has no sample. Without a colour target only a shadow map is
// known to be read as nothing but a depth buffer.
static int32_t BoundsClass()
{
    const GuestSurface* const depth = g_pipelineState.zEnable ? g_depthStencil : nullptr;
    if ((!g_scene.skipUnseenShadows && !g_scene.skipUnseenScene) || depth == nullptr)
        return -1;

    const bool color = g_renderTarget != nullptr && g_pipelineState.colorWriteEnable != 0;
    if (scene_rules::ShadowMap(color, true, depth->width, depth->height))
        return g_scene.skipUnseenShadows ? 0 : -1;
    return g_scene.skipUnseenScene && color && g_renderTarget != g_backBuffer ? 1 : -1;
}

static void BoundsNoteUntested(int32_t what, BoundsUntested why, uint32_t indices, draw_bounds::Refusal refusal = draw_bounds::TAKEN)
{
    auto& counters = g_boundsCounters[what];
    counters.untested[why]++;
    counters.untestedIndices[why] += indices;
    if (why == BOUNDS_MESH)
    {
        counters.refused[refusal]++;
        counters.refusedIndices[refusal] += indices;
    }
}

// A draw that ProcDrawIndexedPrimitive does not make.
static void BoundsNoteOther(uint32_t vertices)
{
    if (const int32_t what = BoundsClass(); what >= 0)
        BoundsNoteUntested(what, g_pipelineState.instancing ? BOUNDS_INSTANCED : BOUNDS_NO_MESH, vertices);
}

static draw_bounds::Refusal BoundsBuild(const BoundsKey& key, const GuestBuffer* vertexBuffer, const GuestBuffer* indexBuffer,
    std::vector<draw_bounds::Part>& parts, uint32_t& vertices)
{
    vertices = 0;
    draw_bounds::Source source;
    for (uint32_t i = 0; i < key.declaration->vertexElementCount; i++)
    {
        const GuestVertexElement& element = key.declaration->vertexElements[i];
        if (element.stream == 0xFF || element.type == D3DDECLTYPE_UNUSED)
            break;
        if (element.usageIndex != 0 || (element.usage != D3DDECLUSAGE_POSITION && (key.bones == 0 ||
            (element.usage != D3DDECLUSAGE_BLENDINDICES && element.usage != D3DDECLUSAGE_BLENDWEIGHT))))
        {
            continue;
        }

        const uint32_t type = element.type;
        const bool position = element.usage == D3DDECLUSAGE_POSITION, bones = element.usage == D3DDECLUSAGE_BLENDINDICES;
        uint32_t& offset = position ? source.position : bones ? source.bones : source.weights;
        const bool known = position ? type == D3DDECLTYPE_FLOAT3 : bones ? type == D3DDECLTYPE_UBYTE4 || type == D3DDECLTYPE_UBYTE4_2 :
            type == D3DDECLTYPE_UBYTE4N || type == D3DDECLTYPE_UBYTE4N_2;
        if (element.stream != 0 || !known || offset != draw_bounds::NONE)
            return draw_bounds::TYPE;
        offset = element.offset;
    }
    if (source.position == draw_bounds::NONE || (key.bones != 0) != (source.bones != draw_bounds::NONE) ||
        (key.bones != 0) != (source.weights != draw_bounds::NONE))
    {
        return draw_bounds::TYPE;
    }

    source.vertices = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(vertexBuffer->mappedMemory) + key.offset);
    source.vertexBytes = vertexBuffer->dataSize - key.offset;
    source.stride = key.stride;
    source.indices = static_cast<const uint16_t*>(indexBuffer->mappedMemory) + key.startIndex;
    source.indexCount = key.indexCount;
    source.baseVertex = key.baseVertex;
    source.strip = key.strip != 0;

    static std::vector<uint8_t> s_seen;
    return draw_bounds::Build(source, parts, s_seen, vertices);
}

// The mesh's boxes, or null and why.
static const BoundsMesh* BoundsMeshOf(uint32_t indexCount, uint32_t startIndex, int32_t baseVertex, bool bones, BoundsUntested& why, draw_bounds::Refusal& refusal)
{
    const GuestBuffer* const vertexBuffer = g_vertexStreamBuffers[0];
    const GuestBuffer* const indexBuffer = g_indexStreamBuffer;
    const uint32_t offset = g_vertexStreamOffsets[0], stride = g_pipelineState.vertexStrides[0];

    // The game's copy is what the GPU reads: written once and for all, and what is bound is these buffers.
    why = BOUNDS_BUFFER;
    if (vertexBuffer == nullptr || indexBuffer == nullptr || !LeanBufferSettled(vertexBuffer) || !LeanBufferSettled(indexBuffer) ||
        g_vertexBufferViews[0].buffer.ref != vertexBuffer->buffer.get() || g_vertexBufferViews[0].buffer.offset != offset ||
        g_indexBufferView.buffer.ref != indexBuffer->buffer.get() || g_indexBufferView.buffer.offset != 0)
    {
        return nullptr;
    }
    why = BOUNDS_MESH;
    refusal = draw_bounds::LAYOUT;
    if (stride == 0 || indexBuffer->format != RenderFormat::R16_UINT || g_indexBufferView.format != RenderFormat::R16_UINT || (offset & 3) != 0)
        return nullptr;
    refusal = draw_bounds::RANGE;
    if (offset >= vertexBuffer->dataSize || uint64_t(startIndex) + indexCount > indexBuffer->dataSize / sizeof(uint16_t))
        return nullptr;

    BoundsKey key{};
    key.declaration = g_pipelineState.vertexDeclaration;
    key.vertices = vertexBuffer->serial;
    key.indices = indexBuffer->serial;
    key.offset = offset;
    key.startIndex = startIndex;
    key.indexCount = indexCount;
    key.baseVertex = baseVertex;
    key.stride = stride;
    key.bones = bones;
    key.strip = g_pipelineState.primitiveTopology == RenderPrimitiveTopology::TRIANGLE_STRIP;

    if (BoundsMesh* const mesh = BoundsFind(key); mesh != nullptr)
    {
        mesh->frame = g_sceneFrame;
        refusal = mesh->refusal;
        UnseenHandOver(key, *mesh);
        return mesh->count != 0 ? mesh : nullptr;
    }

    // A new one, if the frame has not read enough for others already (always at least one: a mesh may be larger than that).
    if (g_boundsFrame != g_sceneFrame)
    {
        g_boundsFrame = g_sceneFrame;
        g_boundsBytesThisFrame = 0;
    }
    const uint64_t bytes = std::min<uint64_t>(vertexBuffer->dataSize - offset, uint64_t(indexCount) * stride);
    if (g_boundsBytesThisFrame != 0 && g_boundsBytesThisFrame + bytes > BOUNDS_BYTES_A_FRAME)
    {
        why = BOUNDS_WAITING;
        return nullptr;
    }
    g_boundsBytesThisFrame += bytes;

    if (g_boundsMeshes.size() >= BOUNDS_MESHES)
    {
        std::erase_if(g_boundsMeshes, [](const auto& entry) { return g_sceneFrame - entry.second.frame > BOUNDS_FRAMES_KEPT; });
        if (g_boundsMeshes.size() >= BOUNDS_MESHES)
            g_boundsMeshes.clear();
    }

    const auto start = std::chrono::steady_clock::now();
    BoundsMesh mesh;
    mesh.frame = g_sceneFrame;
    static std::vector<draw_bounds::Part> s_parts;
    uint32_t vertices;
    mesh.refusal = refusal = BoundsBuild(key, vertexBuffer, indexBuffer, s_parts, vertices);
    if (refusal == draw_bounds::TAKEN)
    {
        mesh.count = uint16_t(s_parts.size()); // (One at least, two for each bone at most.)
        mesh.one = s_parts[0];
        if (mesh.count > 1)
        {
            mesh.many = std::make_unique<draw_bounds::Part[]>(mesh.count);
            std::copy(s_parts.begin(), s_parts.end(), mesh.many.get());
        }
    }
    g_boundsBuildMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

    // The game may have locked a buffer meanwhile: what was read is what the GPU has only if it has not.
    std::atomic_thread_fence(std::memory_order_acquire);
    if (!LeanBufferSettled(vertexBuffer) || !LeanBufferSettled(indexBuffer))
    {
        why = BOUNDS_BUFFER;
        return nullptr;
    }

    if (mesh.count != 0)
    {
        g_boundsMeshesMade++;
        g_boundsPartsMade += mesh.count;
    }
    else
    {
        auto& refused = g_boundsRefused[refusal];
        refused.meshes++;
        refused.vertices += vertices;
        refused.indices += indexCount;
        if (indexCount > refused.largestIndices)
        {
            refused.largestIndices = indexCount;
            refused.largestVertices = vertices;
        }
    }
    const auto added = g_boundsMeshes.try_emplace(key, std::move(mesh)).first;
    UnseenHandOver(key, added->second);
    return added->second.count != 0 ? &added->second : nullptr;
}

// The list's entry of the draw's vertex shader, or null. The entries of the shader cache stay for good, and draws in a row share theirs.
static const BoundsShader* BoundsShaderOf(const GuestShader* shader)
{
    static const ShaderCacheEntry* s_entry = nullptr;
    static const BoundsShader* s_listed = nullptr;
    const ShaderCacheEntry* const entry = shader != nullptr ? shader->shaderCacheEntry : nullptr;
    if (entry != s_entry)
    {
        const uint64_t hash = entry != nullptr ? entry->hash : 0;
        const auto found = std::lower_bound(std::begin(BOUNDS_SHADERS), std::end(BOUNDS_SHADERS), hash, [](const BoundsShader& a, uint64_t b) { return a.hash < b; });
        s_listed = found != std::end(BOUNDS_SHADERS) && found->hash == hash ? found : nullptr;
        s_entry = entry;
    }
    return s_listed;
}

// The planes the draw is wholly outside of, 0 when it has to be drawn (draw_bounds::Outside).
static uint32_t BoundsTest(int32_t what, uint32_t indexCount, uint32_t startIndex, int32_t baseVertex)
{
    const auto untested = [&](BoundsUntested why)
    {
        BoundsNoteUntested(what, why, indexCount);
        return 0u;
    };

    const BoundsShader* const listed = BoundsShaderOf(g_pipelineState.vertexShader);
    if (listed == nullptr || g_pipelineState.vertexDeclaration == nullptr)
        return untested(BOUNDS_SHADER);
    if (g_pipelineState.instancing)
        return untested(BOUNDS_INSTANCED);
    if (g_pipelineState.primitiveTopology != RenderPrimitiveTopology::TRIANGLE_STRIP && g_pipelineState.primitiveTopology != RenderPrimitiveTopology::TRIANGLE_LIST)
        return untested(BOUNDS_TOPOLOGY);

    const bool bones = listed->bones != 0 && (g_sharedConstants.booleans & 0x1) != 0; // (mrgHasBone, b0)
    BoundsUntested why;
    draw_bounds::Refusal refusal = draw_bounds::TAKEN;
    const BoundsMesh* const mesh = BoundsMeshOf(indexCount, startIndex, baseVertex, bones, why, refusal);
    if (mesh == nullptr)
    {
        BoundsNoteUntested(what, why, indexCount, refusal);
        return 0;
    }

    // The camera stays for many draws.
    struct Camera
    {
        uint32_t constants[8 * 4];
        float halfPixel[2];
    };
    static Camera s_camera;
    static draw_bounds::Map s_view;
    static bool s_known = false;
    Camera camera;
    memcpy(camera.constants, g_vertexShaderConstants, sizeof(camera.constants));
    camera.halfPixel[0] = g_sharedConstants.halfPixelOffsetX;
    camera.halfPixel[1] = g_sharedConstants.halfPixelOffsetY;
    const float* const constants = reinterpret_cast<const float*>(g_vertexShaderConstants);
    if (!s_known || memcmp(&camera, &s_camera, sizeof(camera)) != 0)
    {
        s_camera = camera;
        s_view = draw_bounds::View(constants, camera.halfPixel[0], camera.halfPixel[1]);
        s_known = true;
    }

    g_boundsCounters[what].tested++;
    return draw_bounds::Outside(s_view, constants, mesh->Parts(), mesh->count, bones);
}

// Before anything of an indexed draw is recorded or its state flushed: what is new stays marked as new for the next draw, as if the game had
// not made this one. (Whatever waits for a draw, a clear or a copy, goes on waiting, as it does between any two draws.)
// `walk`: what the game's thread knows of it already (unseen_walk::Verdict).
static BoundsVerdict BoundsBeforeDraw(uint32_t indexCount, uint32_t startIndex, int32_t baseVertex, uint32_t walk)
{
    const int32_t what = BoundsClass();
    if (what < 0)
        return BoundsVerdict::Draw;
    if (walk == unseen_walk::SEEN && !g_scene.skipUnseenCheck)
    {
        g_boundsCounters[what].walkSeen++;
        return BoundsVerdict::Draw;
    }

    const auto start = g_passProfilerEnabled ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const uint32_t planes = BoundsTest(what, indexCount, startIndex, baseVertex);
    if (g_passProfilerEnabled)
    {
        g_boundsTestMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        g_boundsTests++;
    }

    auto& counters = g_boundsCounters[what];
    if (g_scene.skipUnseenCheck)
    {
        counters.walkUnseen += walk == unseen_walk::UNSEEN;
        counters.walkUnseenIndices += walk == unseen_walk::UNSEEN ? indexCount : 0;
        counters.walkUnseenInside += walk == unseen_walk::UNSEEN && planes == 0;
        counters.walkSeenOutside += walk == unseen_walk::SEEN && planes != 0;
        counters.unknownOutside += walk == unseen_walk::UNKNOWN && planes != 0;
    }
    if (planes == 0 && walk != unseen_walk::UNSEEN)
        return BoundsVerdict::Draw;

    counters.left++;
    counters.leftIndices += indexCount;
    counters.leftByDepth += (planes & ~draw_bounds::DEPTH_PLANES) == 0;
    if (!g_scene.skipUnseenCheck)
    {
        g_sceneCounters.unseenDraws++;
        return BoundsVerdict::Leave;
    }

    auto& check = g_boundsChecks[g_boundsCheckNow];
    if (check.pool == nullptr)
    {
        check.pool = g_device->createQueryPool(BoundsCheck::MARKS * BoundsCheck::COUNTERS);
        BoundsForgetMarks(check, BoundsCheck::MARKS);
    }
    if (check.pool == nullptr || (check.draws.size() + 1) * 2 > BoundsCheck::MARKS)
    {
        g_boundsUncheckedDraws++;
        return BoundsVerdict::Draw;
    }

    const GuestShader* const shader = g_pipelineState.vertexShader;
    const uint64_t hash = shader != nullptr && shader->shaderCacheEntry != nullptr ? shader->shaderCacheEntry->hash : 0;
    check.draws.push_back({ hash, indexCount, planes, uint8_t(what) }); // (No planes: the game's thread alone says so.)
    return BoundsVerdict::Check;
}

// Right before and right after the draw itself.
static void BoundsMark(BoundsVerdict verdict, bool after)
{
    if (verdict != BoundsVerdict::Check)
        return;

    auto& check = g_boundsChecks[g_boundsCheckNow];
    const uint32_t mark = (uint32_t(check.draws.size() - 1) * 2 + after) * BoundsCheck::COUNTERS;
    plume::Deko3DReportCounter(g_commandLists[g_frame].get(), check.pool.get(), mark, 2); // DkCounter_SamplesPassed
    plume::Deko3DReportCounter(g_commandLists[g_frame].get(), check.pool.get(), mark + 1, 14); // DkCounter_ClipperOutputPrimitives
}

// A new frame: what the draws gave that the one BOUNDS_CHECKS before it would have left out. A pair of reports that cannot be told apart from
// one of two frames is no verdict: it is counted by itself. Any sample of a pair that can be read is.
static void BoundsBeginFrame()
{
    DrawStateBeginFrame();
    const uint32_t walk = !g_scene.skipUnseenWalk || !g_scene.skipUnseenShadows || !g_scene.skipUnseenScene ? 0 : g_scene.skipUnseenCheck ? 2 : 1;
    g_unseenMode.store(walk | (g_passProfilerEnabled && g_scene.countUnseenWalk ? UNSEEN_COUNTS : 0) | (g_passProfilerEnabled && g_scene.timeUnseenWalk ? UNSEEN_TIMES : 0) |
        (g_post.fsr3 ? UNSEEN_CAMERA : 0) | (g_scene.spareUnseenLooks ? UNSEEN_SPARES : 0) |
        (g_scene.judgeUnseenWalk ? UNSEEN_JUDGED : 0), std::memory_order_relaxed);

    using draw_bounds::Reading;
    g_boundsCheckNow = (g_boundsCheckNow + 1) % BOUNDS_CHECKS;
    auto& check = g_boundsChecks[g_boundsCheckNow];
    const volatile uint64_t* const words = check.pool != nullptr && !check.draws.empty() ? plume::Deko3DQueryPoolWords(check.pool.get()) : nullptr;
    if (words != nullptr)
    {
        const auto report = [words](size_t draw, uint32_t after, uint32_t counter)
        {
            const volatile uint64_t* const at = words + ((draw * 2 + after) * BoundsCheck::COUNTERS + counter) * 2;
            return draw_bounds::Report{ at[0], at[1] };
        };
        for (size_t i = 0; i < check.draws.size(); i++)
        {
            const auto& draw = check.draws[i];
            const draw_bounds::Report before = report(i, 0, 0), after = report(i, 1, 0);
            const Reading reading = draw_bounds::ReadingOf(before, after);
            if (reading != Reading::COUNTED)
            {
                if (g_boundsUnreadDraws[size_t(reading)]++ < 4)
                {
                    fprintf(stderr, "[bounds] not counted (%s): draw %zu of %zu, samples %lld at %lld before it, %lld at %lld after it\n",
                        reading == Reading::MISSING ? "not written" : reading == Reading::EARLIER ? "of an earlier frame" : "the counter went back", i + 1,
                        check.draws.size(), (long long)before.value, (long long)before.time, (long long)after.value, (long long)after.time);
                }
                continue;
            }

            const uint64_t samples = after.value - before.value;
            g_boundsCheckedDraws++;
            g_boundsCheckedSamples += samples;
            // (Not every emulator counts primitives.)
            const draw_bounds::Report first = report(i, 0, 1), last = report(i, 1, 1);
            const bool known = draw_bounds::ReadingOf(first, last) == Reading::COUNTED;
            g_boundsPrimitiveDraws += known;
            g_boundsCheckedPrimitives += known ? last.value - first.value : 0;
            if (samples != 0 && g_boundsWrongDraws++ < 32)
            {
                fprintf(stderr, "[bounds] WRONG: a draw of %s with %u indices, vs %016llX, outside planes %02X, passed %llu samples (%lld primitives)\n",
                    draw.scene != 0 ? "the scene" : "a shadow map", draw.indices, (unsigned long long)draw.shader, draw.planes,
                    (unsigned long long)samples, known ? (long long)(last.value - first.value) : -1ll);
            }
        }
        BoundsForgetMarks(check, check.draws.size() * 2);
    }
    check.draws.clear();
}

static void UnseenReport(std::string& report, double frames); // unseen_walk.inl

static void BoundsReport(std::string& report, double frames)
{
    DrawStateReport(report);
    static constexpr const char* NAMES[] = { "shadow maps", "scene" };
    static constexpr const char* WHY[BOUNDS_UNTESTED_COUNT] = { "by another vertex shader", "instanced", "without a mesh in buffers", "of points or lines",
        "in buffers written again", "with a mesh that has no box", "whose box is still to come" };
    static constexpr const char* REFUSED[draw_bounds::REFUSALS] = { "", "types or streams", "stride or 32-bit indices", "indices past the buffer's end",
        "a strip's end in a list", "an index outside the vertices", "a position that is no number", "a weight on a bone past the palette", "weights of more than 1" };

    UnseenReport(report, frames);
    bool any = false;
    for (uint32_t i = 0; i < 2; i++)
    {
        const auto& c = g_boundsCounters[i];
        const uint64_t untested = std::accumulate(std::begin(c.untested), std::end(c.untested), uint64_t(0));
        const uint64_t untestedIndices = std::accumulate(std::begin(c.untestedIndices), std::end(c.untestedIndices), uint64_t(0));
        if (c.tested == 0 && untested == 0)
            continue;

        any = true;
        AppendFormat(report, "  draws outside the view, %s: %.1f tested a frame, %.1f %s with %.0f indices (%.1f by the near or the far plane alone); not "
            "testable: %.1f with %.0f indices", NAMES[i], double(c.tested) / frames, double(c.left) / frames, g_scene.skipUnseenCheck ? "would be left out" : "left out",
            double(c.leftIndices) / frames, double(c.leftByDepth) / frames, double(untested) / frames, double(untestedIndices) / frames);
        for (uint32_t why = 0; why < BOUNDS_UNTESTED_COUNT; why++)
        {
            if (c.untested[why] != 0)
                AppendFormat(report, ", %.1f %s (%.0f indices)", double(c.untested[why]) / frames, WHY[why], double(c.untestedIndices[why]) / frames);
        }
        report += "\n";
    }
    if (any)
    {
        // A look at the clock is in each test's time: what a thousand of them take, once.
        static const double s_clockMs = []
        {
            const auto start = std::chrono::steady_clock::now();
            auto end = start;
            for (uint32_t i = 0; i < 1000; i++)
                end = std::chrono::steady_clock::now();
            return std::chrono::duration<double, std::milli>(end - start).count() / 1000.0;
        }();
        AppendFormat(report, "  draws outside the view: %.3f ms of the render thread a frame for %.1f tests, %.3f of it for new boxes, about %.3f for looking at the "
            "clock; %llu meshes have boxes, %.2f each\n", g_boundsTestMs / frames, double(g_boundsTests) / frames, g_boundsBuildMs / frames,
            s_clockMs * double(g_boundsTests) / frames, (unsigned long long)g_boundsMeshesMade, double(g_boundsPartsMade) / double(std::max<uint64_t>(g_boundsMeshesMade, 1)));
        for (uint32_t why = 0; why < draw_bounds::REFUSALS; why++)
        {
            const auto& r = g_boundsRefused[why];
            const auto& shadow = g_boundsCounters[0];
            const auto& scene = g_boundsCounters[1];
            if (r.meshes == 0 && shadow.refused[why] == 0 && scene.refused[why] == 0)
                continue;
            AppendFormat(report, "  draws outside the view, no box for %s: %llu meshes with %llu vertices and %llu indices (the largest %u and %u); a frame %.1f draws with "
                "%.0f indices of shadow maps, %.1f with %.0f of the scene\n", REFUSED[why], (unsigned long long)r.meshes, (unsigned long long)r.vertices,
                (unsigned long long)r.indices, r.largestVertices, r.largestIndices, double(shadow.refused[why]) / frames, double(shadow.refusedIndices[why]) / frames,
                double(scene.refused[why]) / frames, double(scene.refusedIndices[why]) / frames);
        }
    }
    const uint64_t missing = g_boundsUnreadDraws[size_t(draw_bounds::Reading::MISSING)], earlier = g_boundsUnreadDraws[size_t(draw_bounds::Reading::EARLIER)],
        back = g_boundsUnreadDraws[size_t(draw_bounds::Reading::BACK)];
    if (g_boundsCheckedDraws + g_boundsUncheckedDraws + missing + earlier + back != 0)
    {
        AppendFormat(report, "  draws outside the view, CHECK: %s: %llu draws that would be left out passed %llu samples (%llu of them any); ",
            g_boundsCheckedSamples != 0 ? "WRONG" : g_boundsCheckedDraws != 0 ? "right" : "nothing counted", (unsigned long long)g_boundsCheckedDraws,
            (unsigned long long)g_boundsCheckedSamples, (unsigned long long)g_boundsWrongDraws);
        if (g_boundsPrimitiveDraws != 0)
            AppendFormat(report, "%llu primitives after clipping of %llu of them", (unsigned long long)g_boundsCheckedPrimitives, (unsigned long long)g_boundsPrimitiveDraws);
        else
            report += "primitives are not counted here";
        AppendFormat(report, "; not counted: %llu not written yet, %llu of an earlier frame, %llu where the counter went back, %llu past the marks\n",
            (unsigned long long)missing, (unsigned long long)earlier, (unsigned long long)back, (unsigned long long)g_boundsUncheckedDraws);
    }
    g_boundsCounters[0] = g_boundsCounters[1] = {};
    g_boundsTestMs = g_boundsBuildMs = 0.0;
    g_boundsTests = 0;
    g_boundsCheckedDraws = g_boundsCheckedSamples = g_boundsWrongDraws = g_boundsCheckedPrimitives = g_boundsPrimitiveDraws = g_boundsUncheckedDraws = 0;
    std::fill(std::begin(g_boundsUnreadDraws), std::end(g_boundsUnreadDraws), uint64_t(0));
}
