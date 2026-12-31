// Part of video.cpp. SwitchLeanShadowStreams: the shadow maps' draws from streams made for them (lean_streams.h). A mesh gets its stream
// on the render thread the first time a shadow map draws it, a part of the meshes a frame, out of the game's own copy of the buffers; till
// then, and whenever something does not fit, the draw is the game's.
// SwitchLeanPrepassStreams: the same for the draws of the depth pre-pass, SwitchLeanSceneStreams: for the scene's opaque draws, with
// everything that their vertex shader reads. A mesh whose shadow map and pre-pass read the same has one stream for both.

static GuestVertexDeclaration* CreateVertexDeclarationWithoutAddRef(GuestVertexElement* vertexElements);
static const char* ConvertDeclUsage(uint32_t usage);

// One draw's mesh. In the lists of both its buffers; it goes when one of them does.
struct LeanStream
{
    const GuestBuffer* vertexBuffer = nullptr;
    const GuestBuffer* indexBuffer = nullptr;
    GuestVertexDeclaration* gameDeclaration = nullptr;
    uint32_t offset = 0;
    uint32_t startIndex = 0;
    uint32_t indexCount = 0;
    int32_t baseVertex = 0;
    uint8_t gameStride = 0;
    uint8_t kind = 0; // LEAN_BONES, LEAN_TEXCOORD, LEAN_STRIP, LEAN_SCENE
    uint8_t stride = 0;
    uint32_t inputs = 0; // LEAN_SCENE: the locations its vertex shader reads

    std::unique_ptr<RenderBuffer> buffer; // none: the mesh cannot be taken
    GuestVertexDeclaration* declaration = nullptr;
    RenderVertexBufferView vertices{};
    RenderIndexBufferView indices{};
};

enum : uint8_t { LEAN_BONES = 1, LEAN_TEXCOORD = 2, LEAN_STRIP = 4, LEAN_SCENE = 8 };

// The game's two shadow map shaders: the vertex shader of opaque meshes (position and bones) and of those with an alpha test (and the first
// texture coordinates). Both read the bones only behind mrgHasBone, vertex boolean b0.
static constexpr uint64_t LEAN_SHADOW_SHADER = 0x8E4BB23465BD909E;
static constexpr uint64_t LEAN_SHADOW_ALPHA_SHADER = 0xDD4FA7BB53876300;

// The vertex shaders whose position-only form (SwitchDepthPrepassLeanVertices) reads the position and nothing else of a vertex, unless it
// has bones (tools/deko3d/lean_inputs.py: the attributes in the final code).
static constexpr uint64_t LEAN_PREPASS_SHADERS[] =
{
#include <gpu/lean_prepass_shaders.inl>
    UINT64_MAX
};
static_assert(std::is_sorted(std::begin(LEAN_PREPASS_SHADERS), std::end(LEAN_PREPASS_SHADERS)));

static constexpr uint32_t LEAN_BONE_INPUTS = 1u << 9 | 1u << 10; // BLENDINDICES0, BLENDWEIGHT0 (CreateVertexDeclarationWithoutAddRef)

// What a frame may read of the game's vertices for new streams, and what all streams may take.
static constexpr uint64_t LEAN_BYTES_A_FRAME = 256 << 10;
static constexpr uint64_t LEAN_BYTES_IN_ALL = 64 << 20;

static ankerl::unordered_dense::map<const GuestBuffer*, std::vector<std::unique_ptr<LeanStream>>> g_leanStreams; // by index buffer
static ankerl::unordered_dense::map<const GuestBuffer*, std::vector<const GuestBuffer*>> g_leanStreamsOfVertexBuffer; // the index buffers above
static LeanStream* g_leanDraw = nullptr;                             // the draw being prepared, if it is one
static const GuestVertexDeclaration* g_leanPipelineDeclaration = nullptr; // the bound pipeline's; none: the game's
static uint8_t g_leanPipelineStride = 0;
static bool g_leanStreamsBound = false;
static bool g_leanStreamsWritten = false; // since the GPU last forgot what it had cached
static uint32_t g_leanStreamsMade = 0;
static uint64_t g_leanBytes = 0;
static uint64_t g_leanBytesThisFrame = 0;
static uint64_t g_leanFrame = 0;

static struct
{
    uint64_t draws, sceneDraws, prepassDraws, indices, waiting; // since the last report
    uint32_t meshes, refused;                    // in all
    uint64_t gameVertices, vertices, gameBytes;
    double buildMs;
} g_leanCounters;

static uint32_t LeanElementBytes(uint32_t type)
{
    switch (type)
    {
    case D3DDECLTYPE_FLOAT1:
    case D3DDECLTYPE_D3DCOLOR:
    case D3DDECLTYPE_UBYTE4:
    case D3DDECLTYPE_UBYTE4_2:
    case D3DDECLTYPE_UBYTE4N:
    case D3DDECLTYPE_UBYTE4N_2:
    case D3DDECLTYPE_SHORT2:
    case D3DDECLTYPE_SHORT2N:
    case D3DDECLTYPE_USHORT2N:
    case D3DDECLTYPE_FLOAT16_2:
        return 4;
    case D3DDECLTYPE_FLOAT2:
    case D3DDECLTYPE_FLOAT16_4:
    case D3DDECLTYPE_SHORT4:
    case D3DDECLTYPE_SHORT4N:
    case D3DDECLTYPE_USHORT4N:
        return 8;
    case D3DDECLTYPE_FLOAT3:
        return 12;
    case D3DDECLTYPE_FLOAT4:
        return 16;
    default:
        return 0;
    }
}

// A buffer the game has written once and for all: one lock for writing, ever.
static bool LeanBufferSettled(const GuestBuffer* buffer)
{
    return buffer->mappedMemory != nullptr && !IsStreaming(buffer) && buffer->writeLocks.value.load(std::memory_order_acquire) == 1;
}

// Whether the locations `inputs` have one that the declaration gives this element of it.
static bool LeanReadsElement(const GuestVertexDeclaration& declaration, const GuestVertexElement& element, uint32_t inputs)
{
    const char* const name = ConvertDeclUsage(element.usage);
    for (uint32_t i = 0; i < declaration.inputElementCount; i++)
    {
        const RenderInputElement& input = declaration.inputElements[i];
        if (input.slotIndex == element.stream && input.alignedByteOffset == element.offset && input.semanticIndex == element.usageIndex &&
            strcmp(input.semanticName, name) == 0)
        {
            return input.location < 32 && (inputs >> input.location & 1) != 0;
        }
    }
    return false;
}

static bool LeanBuild(LeanStream& stream)
{
    lean_streams::Layout layout;
    GuestVertexElement elements[lean_streams::MAX_WORDS + 1]{};
    uint32_t elementCount = 0;
    for (uint32_t i = 0; i < stream.gameDeclaration->vertexElementCount; i++)
    {
        const GuestVertexElement& element = stream.gameDeclaration->vertexElements[i];
        if (element.stream == 0xFF || element.type == D3DDECLTYPE_UNUSED)
            break;

        const bool wanted = (stream.kind & LEAN_SCENE) != 0 ? LeanReadsElement(*stream.gameDeclaration, element, stream.inputs) :
            element.usageIndex == 0 && (element.usage == D3DDECLUSAGE_POSITION ||
            ((stream.kind & LEAN_BONES) != 0 && (element.usage == D3DDECLUSAGE_BLENDINDICES || element.usage == D3DDECLUSAGE_BLENDWEIGHT)) ||
            ((stream.kind & LEAN_TEXCOORD) != 0 && element.usage == D3DDECLUSAGE_TEXCOORD));
        if (!wanted)
            continue;

        const uint32_t bytes = LeanElementBytes(element.type);
        if (element.stream != 0 || elementCount >= lean_streams::MAX_WORDS || bytes == 0)
            return false;
        elements[elementCount] = element;
        elements[elementCount++].offset = uint16_t(layout.words * 4);
        if (!layout.Add(element.offset, bytes, stream.gameStride))
            return false;
    }
    if (elementCount == 0 || layout.words * 4 >= stream.gameStride)
        return false;
    elements[elementCount] = D3DDECL_END();

    lean_streams::Source source;
    source.vertices = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(stream.vertexBuffer->mappedMemory) + stream.offset);
    source.vertexBytes = stream.vertexBuffer->dataSize - stream.offset;
    source.stride = stream.gameStride;
    source.indices = static_cast<const uint16_t*>(stream.indexBuffer->mappedMemory) + stream.startIndex;
    source.indexCount = stream.indexCount;
    source.baseVertex = stream.baseVertex;
    source.strip = (stream.kind & LEAN_STRIP) != 0;

    static lean_streams::Mesh s_mesh;
    static lean_streams::Scratch s_scratch;
    if (!lean_streams::Build(source, layout, s_mesh, s_scratch))
        return false;

    // The game may have locked a buffer meanwhile: what was read is what the GPU has only if it has not.
    std::atomic_thread_fence(std::memory_order_acquire);
    if (!LeanBufferSettled(stream.vertexBuffer) || !LeanBufferSettled(stream.indexBuffer))
        return false;

    const uint32_t vertexBytes = uint32_t(s_mesh.vertices.size() * sizeof(uint32_t));
    const uint32_t indexBytes = uint32_t(s_mesh.indices.size() * sizeof(uint16_t));
    if (g_leanBytes + vertexBytes + indexBytes > LEAN_BYTES_IN_ALL)
        return false;

    // Of the upload kind, as the ring that the frames' own vertices are drawn from: the CPU writes it and the GPU caches it.
    auto buffer = g_device->createBuffer(RenderBufferDesc::UploadBuffer(vertexBytes + indexBytes, RenderBufferFlag::VERTEX | RenderBufferFlag::INDEX));
    uint8_t* const memory = buffer != nullptr ? static_cast<uint8_t*>(buffer->map()) : nullptr;
    if (memory == nullptr)
        return false;
    memcpy(memory, s_mesh.vertices.data(), vertexBytes);
    memcpy(memory + vertexBytes, s_mesh.indices.data(), indexBytes);
    buffer->unmap();

    // Kept for good, as every declaration (PipelineLookupEntry).
    stream.declaration = CreateVertexDeclarationWithoutAddRef(elements);
    stream.stride = uint8_t(layout.words * 4);
    stream.vertices = RenderVertexBufferView(buffer->at(0), vertexBytes);
    stream.indices = RenderIndexBufferView(buffer->at(vertexBytes), indexBytes, RenderFormat::R16_UINT);
    stream.buffer = std::move(buffer);

    g_leanStreamsWritten = true;
    g_leanStreamsMade++;
    g_leanBytes += vertexBytes + indexBytes;
    g_leanCounters.meshes++;
    g_leanCounters.vertices += s_mesh.vertexCount;
    g_leanCounters.gameVertices += s_mesh.gameVertexCount;
    g_leanCounters.gameBytes += uint64_t(s_mesh.gameVertexCount) * stream.gameStride;
    return true;
}

// The stream of that kind (LEAN_STRIP is found here) for the mesh that the game has bound. Null: there is none, or not yet.
static LeanStream* LeanStreamOfMesh(uint32_t indexCount, uint32_t startIndex, int32_t baseVertex, uint8_t kind, uint32_t inputs)
{
    if (!g_deko3d || g_pipelineState.instancing || g_pipelineState.vertexDeclaration == nullptr)
        return nullptr;

    const RenderPrimitiveTopology topology = g_pipelineState.primitiveTopology;
    if (topology != RenderPrimitiveTopology::TRIANGLE_STRIP && topology != RenderPrimitiveTopology::TRIANGLE_LIST)
        return nullptr;

    const GuestBuffer* const vertexBuffer = g_vertexStreamBuffers[0];
    const GuestBuffer* const indexBuffer = g_indexStreamBuffer;
    const uint32_t offset = g_vertexStreamOffsets[0], stride = g_pipelineState.vertexStrides[0];
    if (vertexBuffer == nullptr || indexBuffer == nullptr || stride == 0 || indexBuffer->format != RenderFormat::R16_UINT || (offset & 3) != 0 ||
        offset >= vertexBuffer->dataSize || uint64_t(startIndex) + indexCount > indexBuffer->dataSize / sizeof(uint16_t) ||
        !LeanBufferSettled(vertexBuffer) || !LeanBufferSettled(indexBuffer))
    {
        return nullptr;
    }

    if (topology == RenderPrimitiveTopology::TRIANGLE_STRIP)
        kind |= LEAN_STRIP;

    auto& streams = g_leanStreams[indexBuffer];
    for (const auto& stream : streams)
    {
        if (stream->vertexBuffer == vertexBuffer && stream->gameDeclaration == g_pipelineState.vertexDeclaration && stream->offset == offset &&
            stream->startIndex == startIndex && stream->indexCount == indexCount && stream->baseVertex == baseVertex &&
            stream->gameStride == stride && stream->kind == kind && stream->inputs == inputs)
        {
            return stream->buffer != nullptr ? stream.get() : nullptr;
        }
    }

    // A new one, if the frame has not read enough for others already (always at least one: a mesh may be larger than that).
    if (g_leanFrame != g_streamingFrame)
    {
        g_leanFrame = g_streamingFrame;
        g_leanBytesThisFrame = 0;
    }
    const uint64_t bytes = std::min<uint64_t>(vertexBuffer->dataSize - offset, uint64_t(indexCount) * stride);
    if (g_leanBytesThisFrame != 0 && g_leanBytesThisFrame + bytes > LEAN_BYTES_A_FRAME)
    {
        g_leanCounters.waiting++;
        return nullptr;
    }
    g_leanBytesThisFrame += bytes;

    const auto start = std::chrono::steady_clock::now();
    auto& stream = *streams.emplace_back(std::make_unique<LeanStream>());
    stream.vertexBuffer = vertexBuffer;
    stream.indexBuffer = indexBuffer;
    stream.gameDeclaration = g_pipelineState.vertexDeclaration;
    stream.offset = offset;
    stream.startIndex = startIndex;
    stream.indexCount = indexCount;
    stream.baseVertex = baseVertex;
    stream.gameStride = uint8_t(stride);
    stream.kind = kind;
    stream.inputs = inputs;
    g_leanStreamsOfVertexBuffer[vertexBuffer].push_back(indexBuffer);
    if (!LeanBuild(stream))
        g_leanCounters.refused++;
    g_leanCounters.buildMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return stream.buffer != nullptr ? &stream : nullptr;
}

// Whether the draw that is about to be prepared can have a stream of its own: a shadow map's or, of the scene's, an opaque one that writes
// depth (no other pipeline stands in for those: the coverage hand-over has no depth buffer, a half-size layer blends).
static LeanStream* LeanStreamOfDraw(uint32_t indexCount, uint32_t startIndex, int32_t baseVertex)
{
    const auto& state = g_pipelineState;
    const GuestShader* const shader = state.vertexShader;
    if (shader == nullptr || shader->shaderCacheEntry == nullptr)
        return nullptr;

    const uint64_t hash = shader->shaderCacheEntry->hash;
    if (hash == LEAN_SHADOW_SHADER || hash == LEAN_SHADOW_ALPHA_SHADER)
    {
        if (!g_post.leanShadows || g_prepassOpen)
            return nullptr;
        return LeanStreamOfMesh(indexCount, startIndex, baseVertex, ((g_sharedConstants.booleans & 0x1) != 0 ? LEAN_BONES : 0) |
            (hash == LEAN_SHADOW_ALPHA_SHADER ? LEAN_TEXCOORD : 0), 0);
    }

    if (!g_post.leanScene || state.renderTargetFormat == RenderFormat::UNKNOWN || state.colorWriteEnable == 0 || state.alphaBlendEnable ||
        !state.zEnable || !state.zWriteEnable)
    {
        return nullptr;
    }

    // What the shader declares is all it can read: what the stream leaves out has no part in the picture. 0: not known (yet).
    const uint32_t inputs = shader->vertexInputs.load(std::memory_order_acquire);
    return inputs != 0 ? LeanStreamOfMesh(indexCount, startIndex, baseVertex, LEAN_SCENE, inputs) : nullptr;
}

// Before the state of an indexed draw is flushed. ProcDrawIndexedPrimitive takes g_leanDraw back when it has drawn: no other draw sees one.
static void LeanBeforeDraw(uint32_t indexCount, uint32_t startIndex, int32_t baseVertex)
{
    g_leanDraw = LeanStreamOfDraw(indexCount, startIndex, baseVertex);
    if (g_leanDraw != nullptr)
    {
        ((g_leanDraw->kind & LEAN_SCENE) != 0 ? g_leanCounters.sceneDraws : g_leanCounters.draws)++;
        g_leanCounters.indices += indexCount;
    }
}

// In the flush, before the pipeline and the streams are bound: what the last draw left bound may not be this one's.
// `otherPipeline`: another pipeline than the state's draws, made for the game's streams.
static void LeanBeforeFlush(bool otherPipeline)
{
    if (otherPipeline)
        g_leanDraw = nullptr;

    const GuestVertexDeclaration* const declaration = g_leanDraw != nullptr ? g_leanDraw->declaration : nullptr;
    const uint8_t stride = g_leanDraw != nullptr ? g_leanDraw->stride : 0;
    if (declaration != g_leanPipelineDeclaration || stride != g_leanPipelineStride)
    {
        g_dirtyStates.pipelineState = true;
        g_leanPipelineDeclaration = declaration;
        g_leanPipelineStride = stride;
    }

    if (g_leanDraw == nullptr && g_leanStreamsBound)
    {
        MarkVertexStreamDirty(0);
        g_dirtyStates.indices = true;
        g_leanStreamsBound = false;
    }
}

static void LeanPutInState(const LeanStream& stream, PipelineState& state)
{
    state.vertexDeclaration = stream.declaration;
    state.vertexStrides[0] = stream.stride;
}

// The state the pipeline is made for: the game's, with the stream's declaration and stride in it.
static const PipelineState& LeanPipelineState()
{
    if (g_leanDraw == nullptr)
        return g_pipelineState;

    static PipelineState s_state;
    s_state = g_pipelineState;
    LeanPutInState(*g_leanDraw, s_state);
    return s_state;
}

// In place of the game's streams. What was new among those is bound by the next draw that is not one of these (LeanBeforeFlush).
static bool LeanBindStreams(RenderCommandList* commandList)
{
    if (g_leanDraw == nullptr)
        return false;

    // The memory of a new stream may have been another buffer's, of which the GPU still has a part in its cache.
    if (std::exchange(g_leanStreamsWritten, false))
        plume::Deko3DFlushL2(commandList);

    const RenderInputSlot slot(0, g_leanDraw->stride);
    commandList->setVertexBuffers(0, &g_leanDraw->vertices, 1, &slot);
    commandList->setIndexBuffer(&g_leanDraw->indices);
    g_leanStreamsBound = true;
    return true;
}

// SwitchLeanPrepassStreams. What the pre-pass draws the draw just made from (scene_passes.inl): the position alone, if its vertex shader is
// one that reads no more (`position`), else what the frame's list drew it from (null: the game's streams). The stream has the position's
// bits as they are in the game's, so both passes have the same depth.
static const LeanStream* LeanStreamOfPrepassDraw(uint32_t indexCount, uint32_t startIndex, int32_t baseVertex, bool& position)
{
    position = false;
    const GuestShader* const shader = g_pipelineState.vertexShader;
    if (!g_post.leanPrepass || !PrepassLeanShader(shader) || !std::binary_search(std::begin(LEAN_PREPASS_SHADERS),
        std::end(LEAN_PREPASS_SHADERS), uint64_t(shader->shaderCacheEntry->hash)))
    {
        return g_leanDraw;
    }

    // With bones only a shader known to have no inputs for them.
    const uint32_t inputs = shader->vertexInputs.load(std::memory_order_acquire);
    if ((g_sharedConstants.booleans & 0x1) != 0 && (inputs == 0 || (inputs & LEAN_BONE_INPUTS) != 0))
        return g_leanDraw;

    const LeanStream* const stream = LeanStreamOfMesh(indexCount, startIndex, baseVertex, 0, 0);
    if (stream == nullptr)
        return g_leanDraw;

    position = true;
    g_leanCounters.prepassDraws++;
    return stream;
}

static void LeanBindPrepassStream(RenderCommandList* commandList, const LeanStream& stream)
{
    // As in LeanBindStreams. This list runs before the frame's, which flushes for itself.
    static uint32_t s_flushed = 0;
    if (std::exchange(s_flushed, g_leanStreamsMade) != g_leanStreamsMade)
        plume::Deko3DFlushL2(commandList);

    const RenderInputSlot slot(0, stream.stride);
    commandList->setVertexBuffers(0, &stream.vertices, 1, &slot);
    commandList->setIndexBuffer(&stream.indices);
}

// Before the buffer is destroyed, when the GPU is done with the frames that drew it.
static void LeanForgetBuffer(const GuestBuffer* buffer)
{
    const auto remove = [](const GuestBuffer* indexBuffer, auto&& condition)
    {
        const auto found = g_leanStreams.find(indexBuffer);
        if (found == g_leanStreams.end())
            return;
        std::erase_if(found->second, [&](const std::unique_ptr<LeanStream>& stream)
        {
            if (!condition(*stream))
                return false;
            if (stream->buffer != nullptr)
                g_leanBytes -= stream->vertices.size + stream->indices.size;
            if (g_leanDraw == stream.get())
                g_leanDraw = nullptr;
            return true;
        });
        if (found->second.empty())
            g_leanStreams.erase(found);
    };

    if (const auto found = g_leanStreamsOfVertexBuffer.find(buffer); found != g_leanStreamsOfVertexBuffer.end())
    {
        for (const GuestBuffer* indexBuffer : found->second)
            remove(indexBuffer, [&](const LeanStream& stream) { return stream.vertexBuffer == buffer; });
        g_leanStreamsOfVertexBuffer.erase(found);
    }
    remove(buffer, [](const LeanStream&) { return true; });
}

static void LeanReport(std::string& report, double frames)
{
    auto& counters = g_leanCounters;
    if (!g_post.leanShadows && !g_post.leanScene && !g_post.leanPrepass && counters.meshes == 0)
        return;

    AppendFormat(report, "  lean streams: %.1f draws a frame of shadow maps and %.1f of the scene with %.0f indices, %.1f of the pre-pass, "
        "%.1f still waiting; %u meshes made in all (%u refused), %.0f KB, "
        "%.1f ms of the render thread for %.0f KB of the game's vertices, %.2f of the vertices left\n",
        double(counters.draws) / frames, double(counters.sceneDraws) / frames, double(counters.indices) / frames, double(counters.prepassDraws) / frames, double(counters.waiting) / frames, counters.meshes, counters.refused,
        double(g_leanBytes) / 1024.0, counters.buildMs, double(counters.gameBytes) / 1024.0,
        counters.gameVertices != 0 ? double(counters.vertices) / double(counters.gameVertices) : 0.0);
    counters.draws = counters.sceneDraws = counters.prepassDraws = counters.indices = counters.waiting = 0;
}
