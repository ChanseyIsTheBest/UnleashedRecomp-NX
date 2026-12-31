// A test of gpu/post_held_draws.inl (SwitchPostLastCopy, SwitchPostToneMapTiles), on a PC. The file is compiled as it is into a small model of the
// render thread and the GPU: an image is a hash of what was drawn into it, a draw hashes what it reads through its descriptors. Random frames like
// the hub's, with draws, resolves, clears, updates and releases thrown in between, must show the same pictures, and every texture read must be the
// same, as when each command is carried out at once. It also finds images that are read in a wrong layout.
//
//   cl /std:c++20 /EHsc /O1 "/DINL=\"<path>/UnleashedRecomp/gpu/post_held_draws.inl\"" held_draws_test.cpp
//   held_draws_test [first seed] [seeds] [disturbances, 0 to 30] [1 the last copy, 2 the tone map, 3 both, 0 neither] [t: say every command]
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
namespace ankerl::unordered_dense { template<class K> using set = std::unordered_set<K>; template<class K, class V> using map = std::unordered_map<K, V>; }
using XXH64_hash_t = uint64_t;
static bool g_covers = true;      // the rasterizer covers the edge pixels
static uint64_t mix(uint64_t a, uint64_t b) { a ^= b + 0x9E3779B97F4A7C15ull + (a << 6) + (a >> 2); a *= 0xff51afd7ed558ccdull; return a ^ (a >> 33); }
static int g_only = 3; static bool g_flips = true; static int g_errors = 0; static bool g_trace = false;
static uint64_t g_seed; static int g_frameNo;
static void Fail(const char* what) { if (g_errors++ < 12) printf("seed %llu frame %d: %s\n", (unsigned long long)g_seed, g_frameNo, what); }

enum class RenderTextureLayout { UNKNOWN, SHADER_READ, COLOR_WRITE, DEPTH_WRITE, COPY_DEST, PRESENT };
enum class RenderFormat { UNKNOWN, R8G8B8A8_UNORM, R16G16B16A16_FLOAT, D32_FLOAT };
enum class RenderSampleCount { COUNT_1 = 1 };
enum class RenderTextureViewDimension { TEXTURE_2D };
enum class RenderFilter { NEAREST, LINEAR };
enum class RenderColorWriteEnable { ALL = 15, ALPHA = 8 };
static constexpr RenderFormat BACKBUFFER_FORMAT = RenderFormat::R8G8B8A8_UNORM;
enum : uint32_t { SPEC_CONSTANT_ALPHA_TEST = 1, SPEC_CONSTANT_ALPHA_TO_COVERAGE = 2 };
enum : uint32_t { D3DCLEAR_TARGET = 1, D3DCLEAR_ZBUFFER = 2 };
enum { D3DPT_QUADLIST = 13, D3DPT_TRIANGLEFAN = 5, D3DPT_TRIANGLESTRIP = 6 };
enum : uint32_t { SHADER_FLAG_PIXEL_COPY = 1, SHADER_FLAG_POSITION_PASS_THROUGH = 2, SHADER_FLAG_TEXCOORD_PASS_THROUGH = 4, SHADER_FLAG_COPY_SLOT_SHIFT = 8, SHADER_FLAG_COPY_SLOT_MASK = 15 };
enum { PREPASS_CLOSE_STATE };
struct RenderTextureViewDesc { RenderTextureViewDimension dimension{}; RenderFormat format{}; uint32_t mipLevels = 0; };
struct RenderTextureView {};
struct Pic { uint64_t body = 0, edge = 0; bool operator==(const Pic& o) const { return body == o.body && (!g_covers || edge == o.edge); } };
struct RenderTexture { Pic pic; RenderTextureLayout gpu = RenderTextureLayout::UNKNOWN; bool alive = true;
    std::unique_ptr<RenderTextureView> createTextureView(const RenderTextureViewDesc&) const { return std::make_unique<RenderTextureView>(); } };
struct RenderFramebuffer { RenderTexture* image = nullptr; uint32_t w = 0, h = 0; };
enum class ResourceType { Texture, VolumeTexture, RenderTarget, DepthStencil, VertexShader, PixelShader, VertexDeclaration };
struct GuestResource { ResourceType type; GuestResource(ResourceType t) : type(t) {} };
struct GuestBaseTexture : GuestResource { std::unique_ptr<RenderTexture> textureHolder; RenderTexture* texture = nullptr; std::unique_ptr<RenderTextureView> textureView;
    uint32_t width = 0, height = 0; RenderFormat format{}; uint32_t descriptorIndex = 0; RenderTextureLayout layout{}; using GuestResource::GuestResource; };
struct GuestSurface;
struct GuestTexture : GuestBaseTexture { GuestTexture() : GuestBaseTexture(ResourceType::Texture) {} std::unique_ptr<GuestTexture> recreatedCubeMapTexture; GuestSurface* sourceSurface = nullptr; bool pendingCarried = false; };
struct GuestSurface : GuestBaseTexture { GuestSurface(ResourceType t) : GuestBaseTexture(t) {} std::unordered_map<const RenderTexture*, std::unique_ptr<RenderFramebuffer>> framebuffers; RenderSampleCount sampleCount = RenderSampleCount::COUNT_1; ankerl::unordered_dense::set<GuestTexture*> destinationTextures; };
struct ShaderCacheEntry { XXH64_hash_t hash; uint32_t flags; uint32_t textureSlotsRead; };
struct GuestShader : GuestResource { ShaderCacheEntry* shaderCacheEntry = nullptr; GuestShader() : GuestResource(ResourceType::PixelShader) {} };
struct GuestVertexDeclaration : GuestResource { GuestVertexDeclaration() : GuestResource(ResourceType::VertexDeclaration) {} };
struct GuestBuffer {}; struct LeanStream {};
struct PipelineState { GuestShader* vertexShader = nullptr; GuestShader* pixelShader = nullptr; GuestVertexDeclaration* vertexDeclaration = nullptr; bool instancing = false, zEnable = false, alphaBlendEnable = false;
    uint32_t colorWriteEnable = 15; RenderSampleCount sampleCount = RenderSampleCount::COUNT_1; bool enableAlphaToCoverage = false; uint32_t specConstants = 0; };
struct SharedConstants { uint32_t texture2DIndices[16]{}; float halfPixelOffsetX = 0; };
struct RenderViewport { float x = 0, y = 0, w = 0, h = 0, a = 0, b = 1; RenderViewport() {} RenderViewport(float x, float y, float w, float h, float a = 0, float b = 1) : x(x), y(y), w(w), h(h), a(a), b(b) {} };
struct RenderRect { int32_t left = 0, top = 0, right = 0, bottom = 0; RenderRect() {} RenderRect(int32_t l, int32_t t, int32_t r, int32_t b) : left(l), top(t), right(r), bottom(b) {} };
struct EdgePixels { RenderRect rects[4]; uint32_t count = 0; };
struct RenderColor { uint64_t v = 0; };
struct PendingEdgePixels { enum class Mode { NONE, COPY, CLEAR }; Mode mode = Mode::NONE; EdgePixels edges; uint32_t sourceDescriptor = 0; RenderFormat format{}; RenderColor color; };
struct CurrentDrawVertices { const uint8_t* data = nullptr; uint32_t count = 0, stride = 0, primitiveType = 0; };
struct Ref { const void* p = nullptr; }; struct RenderVertexBufferView { Ref buffer; uint32_t size = 0; }; struct RenderInputSlot { uint32_t stride = 0; }; struct RenderIndexBufferView { int id = 0; };
struct RenderSamplerDesc { RenderFilter minFilter{}, magFilter{}; bool anisotropyEnabled = false; };
struct DirtyStates { bool renderTargetAndDepthStencil, shared, pipelineState, vs, ps, vb, viewport; DirtyStates(bool v) : renderTargetAndDepthStencil(v), shared(v), pipelineState(v), vs(v), ps(v), vb(v), viewport(v) {} };

static PipelineState g_pipelineState; static SharedConstants g_sharedConstants; static uint32_t g_vertexShaderConstants[4], g_pixelShaderConstants[4];
static GuestTexture* g_textures[16]; static RenderSamplerDesc g_samplerDescs[16]; static RenderViewport g_viewport; static bool g_scissorTestEnable; static RenderRect g_scissorRect;
static GuestSurface* g_renderTarget; static GuestSurface* g_depthStencil; static GuestSurface* g_backBuffer; static RenderFramebuffer* g_framebuffer;
static RenderVertexBufferView g_vertexBufferViews[16]; static RenderInputSlot g_inputSlots[16]; static GuestBuffer* g_vertexStreamBuffers[16]; static RenderIndexBufferView g_indexBufferView;
static CurrentDrawVertices g_currentDrawVertices; static PendingEdgePixels g_pendingEdgePixels; static LeanStream* g_leanDraw; static DirtyStates g_dirtyStates(true);
static struct { bool live = false, shifted = false; } g_temporal; static struct { bool pending = false; GuestSurface* surface = nullptr; uint64_t color = 0; } g_deferredClear; static struct { bool pending = false; } g_coverageFixup; static struct { bool waits = false; } g_waitingGlow;
struct PostSwitches { bool lastCopy = false, toneMapHeld = false, toneMapTiles64 = false, toneMapTiles128 = false; }; static PostSwitches g_post;
static bool g_swapChainValid = true, g_sceneCopyIsFiltered = false, g_keepResolvesPending = true, g_lazyResolves = true, g_commandListOpen = false, g_singleCopyTriangle = true; static uint32_t g_deadCopyWaitBudgetUs = 0, g_backBufferIndex = 0;
static constexpr uint32_t DEAD_COPY_WAIT_MAX_US = 1000, NUM_FRAMES = 2; static uint32_t g_frame = 0;
struct SwapChain { std::vector<std::unique_ptr<RenderTexture>> images; uint32_t w = 0, h = 0; RenderTexture* getTexture(uint32_t i) { return images[i].get(); } uint32_t getWidth() { return w; } uint32_t getHeight() { return h; } }; static SwapChain swapChainObject; static SwapChain* g_swapChain = &swapChainObject;

// Descriptors.
static std::vector<RenderTexture*> g_descriptors(1); static std::vector<uint32_t> g_freeDescriptors;
static struct { uint32_t allocate() { if (!g_freeDescriptors.empty()) { uint32_t d = g_freeDescriptors.back(); g_freeDescriptors.pop_back(); return d; } g_descriptors.push_back(nullptr); return uint32_t(g_descriptors.size() - 1); } void free(uint32_t d) { g_descriptors[d] = nullptr; g_freeDescriptors.push_back(d); } } g_textureDescriptorAllocator;
static int g_textureDescriptorSet;
static void SetTextureDescriptor(int, uint32_t i, const RenderTexture* t, uint32_t, uint32_t, RenderTextureLayout, const RenderTextureView* = nullptr, uint32_t = 0) { g_descriptors[i] = const_cast<RenderTexture*>(t); }
static std::vector<std::unique_ptr<RenderTextureView>> g_handOverViews[NUM_FRAMES]; static std::vector<uint32_t> g_handOverDescriptors[NUM_FRAMES]; static std::vector<std::unique_ptr<RenderTexture>> g_dead[NUM_FRAMES];

// The GPU.
struct RenderPipeline { bool copy = false; };
struct RenderBlendDesc { static int Copy() { return 0; } };
struct RenderGraphicsPipelineDesc { void* pipelineLayout; void* vertexShader; void* pixelShader; RenderFormat renderTargetFormat[8]; int renderTargetBlend[8]; int renderTargetCount; };
static struct Device { std::unique_ptr<RenderPipeline> createGraphicsPipeline(const RenderGraphicsPipelineDesc&) { auto p = std::make_unique<RenderPipeline>(); p->copy = true; return p; } } deviceObject; static Device* g_device = &deviceObject;
static std::unique_ptr<int> g_pipelineLayout, g_copyShader, g_copyColorShader; static std::unordered_map<RenderFormat, std::unique_ptr<RenderPipeline>> g_edgeCopyPipelines;
static struct Bound { bool copy = false; uint64_t shader = 0; uint32_t slots = 0; bool blend = false, alphaOnly = false, wholeQuad = false; uint32_t words[16]{}; uint32_t vc[4]{}, pc[4]{}; uint64_t vertices = 0; RenderFramebuffer* fb = nullptr; uint32_t copyFrom = 0; } g_bound;
static uint64_t g_gpuDraws = 0;
static Pic Read(uint32_t d) { RenderTexture* t = d < g_descriptors.size() ? g_descriptors[d] : nullptr; if (!t) { Fail("a descriptor of nothing is read"); return {}; } if (!t->alive) Fail("a dead image is read"); if (t->gpu != RenderTextureLayout::SHADER_READ) Fail("an image is read in another layout"); return t->pic; }
static Pic Shade(const Pic& old, uint64_t shader, bool blend, bool alphaOnly, bool whole, const std::vector<Pic>& in, const uint32_t* vc, const uint32_t* pc, uint64_t vertices)
{
    uint64_t b = mix(shader, vertices), e = b;
    for (int i = 0; i < 4; i++) { b = mix(b, vc[i]); b = mix(b, pc[i]); } e = mix(b, 77);
    for (auto& p : in) { b = mix(b, p.body); e = mix(e, p.edge); }
    if (shader == 100 && in.size() == 1) { b = in[0].body; e = in[0].edge; } // the copy
    if (blend || alphaOnly || !whole) { b = mix(b, old.body); e = mix(e, old.edge); }
    return { b, g_covers || !(vertices >> 8 & 1) ? e : old.edge };
}
struct CommandList {
    void setPipeline(RenderPipeline* p) { g_bound.copy = p->copy; } void setViewports(const RenderViewport&) {} void setScissors(const RenderRect&) {}
    void setGraphicsPushConstants(int, const void* d, int, int) { g_bound.copyFrom = *static_cast<const uint32_t*>(d); }
    void setFramebuffer(RenderFramebuffer* f) { g_bound.fb = f; }
    void draw() { g_gpuDraws++; auto* fb = g_bound.fb; if (!fb) return Fail("a draw without a target"); auto* t = fb->image; if (!t->alive) return Fail("a dead image is drawn into"); if (t->gpu != RenderTextureLayout::COLOR_WRITE) Fail("a target is drawn into in another layout");
        if (g_bound.copy) { t->pic = Read(g_bound.copyFrom); return; }
        std::vector<Pic> in; for (int i = 0; i < 16; i++) if (g_bound.slots >> i & 1) in.push_back(Read(g_bound.words[i]));
        t->pic = Shade(t->pic, g_bound.shader, g_bound.blend, g_bound.alphaOnly, g_bound.wholeQuad, in, g_bound.vc, g_bound.pc, g_bound.vertices); }
    void drawInstanced(uint32_t, uint32_t, uint32_t, uint32_t) { draw(); } void drawIndexedInstanced(uint32_t, uint32_t, uint32_t, int32_t, uint32_t) { draw(); }
    void clearColor(uint64_t c) { auto* t = g_bound.fb->image; if (t->gpu != RenderTextureLayout::COLOR_WRITE) Fail("a clear in another layout"); t->pic = { mix(c, 5), mix(c, 6) }; }
};
static std::unique_ptr<CommandList> g_commandLists[NUM_FRAMES] = { std::make_unique<CommandList>(), std::make_unique<CommandList>() };
namespace plume { static void Deko3DTileThisPass(CommandList*, uint32_t) {} }
namespace deko3d_port::smooth { static void ForgetTargets() {} }
static std::vector<std::unique_ptr<std::vector<uint8_t>>> g_uploads;
struct AllocBuffer { const void* p; Ref at(size_t) const { return { p }; } }; struct Alloc { AllocBuffer b; const AllocBuffer* buffer = &b; size_t offset = 0; Alloc(const void* p) : b{ p } {} Alloc(const Alloc& o) : b(o.b) {} };
struct Uploader { template<bool> Alloc allocate(const uint32_t* d, size_t n, size_t) { g_uploads.push_back(std::make_unique<std::vector<uint8_t>>((const uint8_t*)d, (const uint8_t*)d + n)); return Alloc(g_uploads.back()->data()); } }; static Uploader g_uploadAllocators[NUM_FRAMES];
static struct { uint32_t prepare(uint32_t) { g_indexBufferView.id = -1; return 6; } } g_quadIndexData, g_triangleFanIndexData; static struct { bool triangleFan = true; } g_capabilities;
static struct { uint32_t held[2][4]; bool changed[2] = { true, true }; void Changed(int b, uint32_t, uint32_t) { changed[b] = true; } } g_pushedConstants;

static std::unordered_map<RenderTexture*, RenderTextureLayout> g_barrierMap;
static void AddBarrier(GuestBaseTexture* t, RenderTextureLayout l) { if (t && t->layout != l) { g_barrierMap[t->texture] = l; t->layout = l; } }
static void FlushBarriers() { for (auto& [t, l] : g_barrierMap) t->gpu = l; g_barrierMap.clear(); }
static void SetFramebuffer(GuestSurface* rt, GuestSurface*, bool forClear) { if (!forClear && !g_dirtyStates.renderTargetAndDepthStencil) return; auto& f = rt->framebuffers[rt->texture]; if (!f) { f = std::make_unique<RenderFramebuffer>(); f->image = rt->texture; } if (g_framebuffer != f.get()) { g_commandLists[g_frame]->setFramebuffer(f.get()); g_framebuffer = f.get(); } g_dirtyStates.renderTargetAndDepthStencil = forClear; }
static void PrepassClose(int) {} static void HalfLayersClose() {} static void PassProfilerCountDraw() {} struct DrawNow { const char* kind = ""; uint32_t count = 0; }; static DrawNow g_drawNow; static void FrameLogDraw(const char*, uint32_t, const char*) {} static void FrameLogDeadCopy(GuestSurface*, GuestTexture*) {}
static void RestoreStateAfterOwnPass() { g_dirtyStates = DirtyStates(true); }
static uint32_t TextureSlotsRead(const GuestShader* s) { return s && s->shaderCacheEntry ? s->shaderCacheEntry->textureSlotsRead : 0xFFFF; }
static XXH64_hash_t GameShaderHash(const GuestShader* s) { return s && s->shaderCacheEntry ? s->shaderCacheEntry->hash : 0; }
static uint32_t FormatChannelMask(RenderFormat f) { return f == RenderFormat::D32_FLOAT ? 0 : 15; } static bool BlendIgnoresDestination(const PipelineState&, RenderFormat) { return false; } static void SanitizePipelineState(PipelineState&) {}
static bool CanKeepResolvePending(const GuestSurface* s) { return s != g_backBuffer && s->textureHolder != nullptr; }
// Vertices: byte 0: 1 = the whole target, byte 1: 1 = with edge pixels.
static bool GetFullScreenCoverage(const GuestSurface* s, EdgePixels& e) { const int n = int(s->width); e.rects[0] = g_covers ? (g_seed % 5 ? RenderRect(0, 0, 1, n) : RenderRect(1, 0, n, 1)) : RenderRect(n - 1, 0, n, n); if (!g_currentDrawVertices.data) { Fail("coverage asked without vertices"); return false; } e.count = g_currentDrawVertices.data[1]; return g_currentDrawVertices.data[0] == 1; }
static bool IsExactFullScreenDraw(const PipelineState&, const GuestSurface* s, EdgePixels& e) { return GetFullScreenCoverage(s, e); }
static bool MapsOwnTexels(const uint8_t* v, uint32_t, uint32_t, const GuestSurface*, const GuestSurface*, double) { return v[2] == 0; }
static void SetSurface(uint32_t i, GuestSurface* s) { AddBarrier(s, RenderTextureLayout::SHADER_READ); if (g_sharedConstants.texture2DIndices[i] != s->descriptorIndex) { g_sharedConstants.texture2DIndices[i] = s->descriptorIndex; g_dirtyStates.shared = true; } }
static void SetTextureInRenderThread(uint32_t i, GuestTexture* t) { AddBarrier(t, RenderTextureLayout::SHADER_READ); uint32_t d = t ? t->descriptorIndex : 0; if (g_sharedConstants.texture2DIndices[i] != d) { g_sharedConstants.texture2DIndices[i] = d; g_dirtyStates.shared = true; } }
template<class... A> static void AppendFormat(std::string&, const char*, A...) {}
enum class TextureFuture { READ, DEAD, UNKNOWN }; static TextureFuture ScanTextureFuture(const GuestTexture* t, uint32_t& waitUs);
static void FlushRenderStateForRenderThread();
static std::map<uint64_t, ShaderCacheEntry*> g_entries; static ShaderCacheEntry* FindShaderCacheEntry(XXH64_hash_t h) { return g_entries.count(h) ? g_entries[h] : nullptr; }
#define fprintf(...) (void)0
#include INL
#undef fprintf

static bool CanHandOver(const GuestSurface* s, const GuestTexture* t) { return CanKeepResolvePending(s) && !LastCopyHasSwapImage(s) && t->width == s->width && t->height == s->height && t->format == s->format; }
static uint32_t HandOver(GuestSurface* s, GuestTexture* t) {
    const uint32_t old = s->descriptorIndex; g_handOverDescriptors[g_frame].push_back(s->descriptorIndex); g_handOverDescriptors[g_frame].push_back(t->descriptorIndex);
    std::swap(s->textureHolder, t->textureHolder); std::swap(s->texture, t->texture); std::swap(s->layout, t->layout);
    t->descriptorIndex = g_textureDescriptorAllocator.allocate(); SetTextureDescriptor(0, t->descriptorIndex, t->texture, 0, 0, RenderTextureLayout::SHADER_READ);
    s->descriptorIndex = g_textureDescriptorAllocator.allocate(); SetTextureDescriptor(0, s->descriptorIndex, s->texture, 0, 0, RenderTextureLayout::SHADER_READ);
    t->sourceSurface = nullptr; t->pendingCarried = false; s->destinationTextures.erase(t); for (uint32_t i = 0; i < 16; i++) if (g_textures[i] == t) SetTextureInRenderThread(i, t); g_dirtyStates.renderTargetAndDepthStencil = true; return old; }
static void CopyResolves(GuestSurface* s) { if (!s || s->destinationTextures.empty()) return; AddBarrier(s, RenderTextureLayout::SHADER_READ); for (auto* t : s->destinationTextures) AddBarrier(t, RenderTextureLayout::COLOR_WRITE); FlushBarriers();
    static std::map<RenderTexture*, std::unique_ptr<RenderFramebuffer>> fbs; static RenderPipeline copy{ true };
    for (auto* t : s->destinationTextures) { auto& f = fbs[t->texture]; if (!f) { f = std::make_unique<RenderFramebuffer>(); f->image = t->texture; } auto& c = g_commandLists[g_frame]; c->setFramebuffer(f.get()); g_framebuffer = f.get(); c->setPipeline(&copy); c->setGraphicsPushConstants(0, &s->descriptorIndex, 0, 4); c->drawInstanced(3, 1, 0, 0); g_dirtyStates.renderTargetAndDepthStencil = g_dirtyStates.pipelineState = true; t->sourceSurface = nullptr; for (uint32_t i = 0; i < 16; i++) if (g_textures[i] == t) SetTextureInRenderThread(i, t); }
    s->destinationTextures.clear(); }
static bool g_dropDead = false;
static void FlushRenderStateForRenderThread() {
    auto* rt = g_pipelineState.colorWriteEnable ? g_renderTarget : nullptr; auto* ds = g_pipelineState.zEnable ? g_depthStencil : nullptr;
    ToneMapBeforeDraw(rt, ds); LastCopyBeforeDraw(rt, ds);
    if (g_deferredClear.pending) { auto* s = g_deferredClear.surface; EdgePixels e; e.count = 0; g_deferredClear.pending = false; if (s == rt && g_currentDrawVertices.data && !g_pipelineState.alphaBlendEnable && g_pipelineState.colorWriteEnable == 15 && GetFullScreenCoverage(rt, e)) { if (e.count) { g_pendingEdgePixels.mode = PendingEdgePixels::Mode::CLEAR; g_pendingEdgePixels.color.v = g_deferredClear.color; } } else { AddBarrier(s, RenderTextureLayout::COLOR_WRITE); FlushBarriers(); SetFramebuffer(s, nullptr, true); g_commandLists[g_frame]->clearColor(g_deferredClear.color); } }
    if (g_dropDead && rt) { std::vector<GuestTexture*> dead; for (auto* t : rt->destinationTextures) { uint32_t w = 0; if (ScanTextureFuture(t, w) == TextureFuture::DEAD) dead.push_back(t); } for (auto* t : dead) { t->sourceSurface = nullptr; rt->destinationTextures.erase(t); } }
    if (rt && rt->destinationTextures.size() == 1 && !g_pipelineState.alphaBlendEnable && g_pipelineState.colorWriteEnable == 15 && g_currentDrawVertices.data) { EdgePixels e; auto* t = *rt->destinationTextures.begin(); if (CanHandOver(rt, t) && GetFullScreenCoverage(rt, e)) { uint32_t d = HandOver(rt, t); AddBarrier(t, RenderTextureLayout::SHADER_READ); if (e.count) { g_pendingEdgePixels.mode = PendingEdgePixels::Mode::COPY; g_pendingEdgePixels.edges = e; g_pendingEdgePixels.sourceDescriptor = d; } } }
    CopyResolves(rt);
    LastCopyAtDraw(rt, ds);
    AddBarrier(rt, RenderTextureLayout::COLOR_WRITE); FlushBarriers(); SetFramebuffer(rt, ds, false);
    if (g_pendingEdgePixels.mode == PendingEdgePixels::Mode::COPY) { g_bound.fb->image->pic.edge = Read(g_pendingEdgePixels.sourceDescriptor).edge; }
    if (g_pendingEdgePixels.mode == PendingEdgePixels::Mode::CLEAR) g_bound.fb->image->pic.edge = mix(g_pendingEdgePixels.color.v, 6);
    g_pendingEdgePixels.mode = PendingEdgePixels::Mode::NONE;
    if (g_dirtyStates.pipelineState) { g_bound.copy = false; g_bound.shader = GameShaderHash(g_pipelineState.pixelShader); g_bound.slots = TextureSlotsRead(g_pipelineState.pixelShader); g_bound.blend = g_pipelineState.alphaBlendEnable; g_bound.alphaOnly = g_pipelineState.colorWriteEnable != 15; }
    g_bound.copy = false;
    if (g_dirtyStates.shared) memcpy(g_bound.words, g_sharedConstants.texture2DIndices, 64);
    if (g_dirtyStates.vs) memcpy(g_bound.vc, g_vertexShaderConstants, 16); if (g_dirtyStates.ps) memcpy(g_bound.pc, g_pixelShaderConstants, 16);
    if (g_dirtyStates.vb) { memcpy(&g_bound.vertices, g_vertexBufferViews[0].buffer.p, 8); g_bound.wholeQuad = (g_bound.vertices & 0xFF) == 1; }
    g_dirtyStates = DirtyStates(false); }

// ---- The game, as a list of commands; and what it should see.
enum Type { SET_TEXTURE, SET_TARGET, DRAW, RESOLVE, CLEAR, UPDATE, DESTRUCT, CONSTANT, BLEND, MASK, SHADER, DEPTH, PRESENT, INDEXED };
struct Cmd { Type type; int a = 0, b = 0; uint64_t c = 0; };
static std::vector<Cmd> g_cmds; static size_t g_at, g_window;
static std::vector<std::unique_ptr<GuestTexture>> tex; static std::vector<std::unique_ptr<GuestSurface>> surf; static std::vector<std::unique_ptr<GuestShader>> shaders;
static std::vector<Pic> refTex, refSurf; static Pic refBack; static bool refBackKnown;
static TextureFuture ScanTextureFuture(const GuestTexture* t, uint32_t&) {
    uint32_t bound = 0; for (int i = 0; i < 16; i++) if (g_textures[i] == t) bound |= 1u << i; if (bound) return TextureFuture::READ; int target = -1; for (size_t i = 0; i < surf.size(); i++) if (g_renderTarget == surf[i].get()) target = int(i);
    for (size_t k = g_at + 1; k < g_cmds.size() && k <= g_at + g_window; k++) { auto& c = g_cmds[k]; const GuestTexture* x = c.type == SET_TEXTURE ? (c.b < 0 ? nullptr : tex[c.b].get()) : nullptr;
        if (c.type == SET_TEXTURE) { if (x == t) bound |= 1u << c.a; else bound &= ~(1u << c.a); } else if (c.type == DRAW || c.type == INDEXED) { if (bound) return TextureFuture::READ; }
        else if (c.type == SET_TARGET) target = c.a; else if (c.type == PRESENT) { bound = 0; target = -1; } else if (c.type == RESOLVE && tex[c.a].get() == t && target >= 0) return TextureFuture::DEAD; else if (c.type == DESTRUCT && tex[c.a].get() == t && !bound) return TextureFuture::DEAD; else if (c.type == UPDATE && tex[c.a].get() == t) return TextureFuture::READ; }
    return TextureFuture::UNKNOWN; }
static GuestTexture* MakeTexture(uint32_t w, RenderFormat f) { auto t = std::make_unique<GuestTexture>(); t->textureHolder = std::make_unique<RenderTexture>(); t->texture = t->textureHolder.get(); t->width = t->height = w; t->format = f; t->descriptorIndex = g_textureDescriptorAllocator.allocate(); SetTextureDescriptor(0, t->descriptorIndex, t->texture, 0, 0, RenderTextureLayout::SHADER_READ); tex.push_back(std::move(t)); return tex.back().get(); }
static GuestSurface* MakeSurface(uint32_t w, RenderFormat f) { auto t = std::make_unique<GuestSurface>(ResourceType::RenderTarget); t->textureHolder = std::make_unique<RenderTexture>(); t->texture = t->textureHolder.get(); t->width = t->height = w; t->format = f; t->descriptorIndex = g_textureDescriptorAllocator.allocate(); SetTextureDescriptor(0, t->descriptorIndex, t->texture, 0, 0, RenderTextureLayout::SHADER_READ); surf.push_back(std::move(t)); return surf.back().get(); }
static void BeginFrame() { for (uint32_t d : g_handOverDescriptors[g_frame]) g_textureDescriptorAllocator.free(d); g_handOverDescriptors[g_frame].clear(); g_handOverViews[g_frame].clear(); g_dead[g_frame].clear(); if (g_uploads.size() > 5000) g_uploads.erase(g_uploads.begin(), g_uploads.begin() + 2500);
    g_backBufferIndex = (g_backBufferIndex + 1) % 3; g_backBuffer->texture = g_swapChain->getTexture(g_backBufferIndex); g_backBuffer->layout = RenderTextureLayout::UNKNOWN; g_backBuffer->texture->gpu = RenderTextureLayout::UNKNOWN; g_backBuffer->texture->pic = { 0xDEAD, 0xDEAD };
    memset(g_textures, 0, sizeof g_textures); memset(g_sharedConstants.texture2DIndices, 0, 64); g_renderTarget = g_backBuffer; g_framebuffer = nullptr; g_dirtyStates = DirtyStates(true); g_deadCopyWaitBudgetUs = 2000; g_commandListOpen = true; g_bound = {}; LastCopyBeginFrame();
    static std::mt19937 flip; if (g_frameNo == 0) flip.seed(unsigned(g_seed)); if (g_seed % 2) g_lastCopy.debt = 0; if (g_seed % 3 == 0 && g_flips) { if (flip() % 4 == 0) g_post.lastCopy = (g_only & 1) && flip() % 2; if (flip() % 4 == 0) { g_post.toneMapHeld = (g_only & 2) && flip() % 2; g_post.toneMapTiles64 = g_post.toneMapHeld && flip() % 2; } } }
static uint64_t g_presents, g_compared, g_lateDraws;
static Pic refRead(int slot, std::array<int, 16>& s) { return s[slot] < 0 ? Pic{} : refTex[s[slot]]; }
static void Run() {
    std::array<int, 16> slots; slots.fill(-1); int target = -1; refBack = { 0xDEAD, 0xDEAD }; refBackKnown = false; g_frameNo = 0; g_pipelineState = {}; g_pipelineState.pixelShader = shaders[0].get(); g_pipelineState.vertexShader = shaders.back().get();
    BeginFrame();
    for (g_at = 0; g_at < g_cmds.size(); g_at++) { auto& c = g_cmds[g_at]; auto& ps = g_pipelineState;
        // (Commands that keep a deferred clear are the state's; the others make it first, but for a draw.)
        auto issue = [&] { if (g_deferredClear.pending) { g_deferredClear.pending = false; AddBarrier(g_deferredClear.surface, RenderTextureLayout::COLOR_WRITE); FlushBarriers(); SetFramebuffer(g_deferredClear.surface, nullptr, true); g_commandLists[g_frame]->clearColor(g_deferredClear.color); } };
        if (g_trace) { static const char* N[] = { "tex", "target", "DRAW", "resolve", "clear", "update", "destruct", "const", "blend", "mask", "shader", "depth", "PRESENT", "INDEXED" }; if (c.type != CONSTANT) printf("f%d %s %d %d  [%d]\n", g_frameNo, N[c.type], c.a, c.b, int(g_lastCopy.state)); }
        switch (c.type) {
        case SET_TEXTURE: { auto* t = c.b < 0 ? nullptr : tex[c.b].get(); slots[c.a] = c.b; if (t && t->sourceSurface) { SetSurface(c.a, t->sourceSurface); } else SetTextureInRenderThread(c.a, t); g_textures[c.a] = t; break; }
        case SET_TARGET: issue(); target = c.a; g_renderTarget = c.a < 0 ? g_backBuffer : surf[c.a].get(); g_dirtyStates.renderTargetAndDepthStencil = true; break;
        case SHADER: ps.pixelShader = shaders[c.a].get(); g_dirtyStates.pipelineState = true; break; case BLEND: ps.alphaBlendEnable = c.a; g_dirtyStates.pipelineState = true; break; case MASK: ps.colorWriteEnable = c.a; g_dirtyStates.pipelineState = true; break;
        case CONSTANT: (c.a < 4 ? g_vertexShaderConstants : g_pixelShaderConstants)[c.a & 3] = uint32_t(c.c); (c.a < 4 ? g_dirtyStates.vs : g_dirtyStates.ps) = true; break;
        case RESOLVE: { if (target < 0) break; issue(); auto* s = surf[target].get(); auto* t = tex[c.a].get(); HeldDrawsBeforeResolve(s); if (t->sourceSurface) t->sourceSurface->destinationTextures.erase(t); t->sourceSurface = s; s->destinationTextures.insert(t); for (int i = 0; i < 16; i++) if (g_textures[i] == t) SetSurface(i, s); refTex[c.a] = refSurf[target]; break; }
        case CLEAR: { HeldDrawsBeforeClear(c.b); auto* s = g_renderTarget; if (g_deferredClear.pending && (g_deferredClear.surface != s || !(c.b & D3DCLEAR_TARGET))) issue(); g_deferredClear.pending = false; if (!(c.b & D3DCLEAR_TARGET)) { AddBarrier(s, RenderTextureLayout::COLOR_WRITE); FlushBarriers(); SetFramebuffer(s, nullptr, true); break; } CopyResolves(s); Pic p{ mix(c.c, 5), mix(c.c, 6) }; if (target < 0) { refBack = p; refBackKnown = true; } else refSurf[target] = p;
            if (c.a && target >= 0) { AddBarrier(s, RenderTextureLayout::COLOR_WRITE); g_deferredClear.pending = true; g_deferredClear.surface = s; g_deferredClear.color = c.c; } else { AddBarrier(s, RenderTextureLayout::COLOR_WRITE); FlushBarriers(); SetFramebuffer(s, nullptr, true); g_commandLists[g_frame]->clearColor(c.c); } break; }
        case UPDATE: { issue(); auto* t = tex[c.a].get(); HeldDrawsBeforeUpdate(t); if (t->sourceSurface) CopyResolves(t->sourceSurface); AddBarrier(t, RenderTextureLayout::COPY_DEST); FlushBarriers(); t->texture->pic = { mix(c.c, 1), mix(c.c, 2) }; refTex[c.a] = t->texture->pic; if (true) for (int i = 0; i < 16; i++) if (g_textures[i] == t) SetTextureInRenderThread(i, t); break; }
        case DESTRUCT: { issue(); auto* t = tex[c.a].get(); bool bound = false; for (int i = 0; i < 16; i++) bound |= g_textures[i] == t; if (bound) break; HeldDrawsBeforeDestruct(t); if (t->sourceSurface) { t->sourceSurface->destinationTextures.erase(t); t->sourceSurface = nullptr; }
            // Its image goes; the same object comes back as a new texture.
            g_dead[g_frame].push_back(std::move(t->textureHolder)); g_dead[g_frame].back()->alive = true; g_handOverDescriptors[g_frame].push_back(t->descriptorIndex); t->textureHolder = std::make_unique<RenderTexture>(); t->texture = t->textureHolder.get(); t->layout = RenderTextureLayout::UNKNOWN; t->descriptorIndex = g_textureDescriptorAllocator.allocate(); SetTextureDescriptor(0, t->descriptorIndex, t->texture, 0, 0, RenderTextureLayout::SHADER_READ); refTex[c.a] = {}; break; }
        // (b: tested against a depth buffer, as what the game draws over its finished picture.)
        case INDEXED: case DRAW: { static GuestSurface depth(ResourceType::DepthStencil); static RenderTexture depthImage; depth.texture = &depthImage; ps.zEnable = c.b != 0; g_depthStencil = c.b != 0 ? &depth : nullptr; static uint8_t v[32]; memset(v, 0, 32); v[0] = c.a & 1; v[1] = c.a >> 1 & 1; v[2] = c.a >> 2 & 1; v[3] = uint8_t(c.c); auto a = g_uploadAllocators[g_frame].allocate<true>((uint32_t*)v, 32, 4); g_vertexBufferViews[0].buffer = a.buffer->at(0); g_vertexBufferViews[0].size = 32; g_inputSlots[0].stride = 8; g_dirtyStates.vb = true;
            const uint32_t read = TextureSlotsRead(ps.pixelShader); bool ok = true; for (int i = 0; i < 16; i++) if ((read >> i & 1) && slots[i] < 0) ok = false; if (!ok) break;
            // (A draw that reads a texture resolved from its own target reads the resolve.)
            std::vector<Pic> in; for (int i = 0; i < 16; i++) if (read >> i & 1) in.push_back(refRead(i, slots)); uint64_t vh; memcpy(&vh, v, 8);
            Pic& r = target < 0 ? refBack : refSurf[target]; const bool opaque = !ps.alphaBlendEnable && ps.colorWriteEnable == 15 && v[0]; const bool copyShift = GameShaderHash(ps.pixelShader) == 100 && v[2]; (void)copyShift;
            r = Shade(r, GameShaderHash(ps.pixelShader), ps.alphaBlendEnable, ps.colorWriteEnable != 15, v[0], in, g_vertexShaderConstants, g_pixelShaderConstants, vh); if (target < 0 && opaque) refBackKnown = true;
            if (c.type == DRAW) { g_currentDrawVertices = { v, 4, 8, D3DPT_TRIANGLESTRIP }; if (HoldsToneMap()) { g_currentDrawVertices.data = nullptr; break; } if (LastCopyIsLeftOut()) { g_currentDrawVertices.data = nullptr; break; } }
            else g_currentDrawVertices.data = nullptr;
            FlushRenderStateForRenderThread(); { int k = 0; for (int i = 0; i < 16; i++) if (read >> i & 1) { auto* d = g_descriptors[g_sharedConstants.texture2DIndices[i]]; if (d->pic.body != in[k].body) Fail("a texture has another picture"); else if (d->pic.edge != in[k].edge) Fail("a texture has other edge pixels"); k++; } }
            if (c.type == DRAW) LastCopyKeepDraw(); g_currentDrawVertices.data = nullptr; g_commandLists[g_frame]->drawInstanced(4, 1, 0, 0); if (g_trace) { RenderTexture* im = target < 0 ? g_backBuffer->texture : surf[target]->texture; if (im->pic.body != r.body || (g_covers && im->pic.edge != r.edge)) { printf("DIFF target %d body %d edge %d opaque %d covers %d;", target, im->pic.body != r.body, im->pic.edge != r.edge, opaque, g_covers); int k = 0; for (int i = 0; i < 16; i++) if (read >> i & 1) { auto* d = g_descriptors[g_sharedConstants.texture2DIndices[i]]; printf(" slot %d tex %d body %d edge %d", i, slots[i], d->pic.body != in[k].body, d->pic.edge != in[k].edge); k++; } puts(""); } } break; }
        case PRESENT: { issue(); HeldDrawsBeforeOverlay(); AddBarrier(g_backBuffer, RenderTextureLayout::PRESENT); FlushBarriers(); g_presents++; if (refBackKnown) { g_compared++; if (!(g_backBuffer->texture->pic == refBack)) Fail("another picture is shown"); }
            if (g_lastCopy.state == LastCopy::State::ATTACHED) Fail("attached over a present"); g_commandListOpen = false; g_frame ^= 1; g_frameNo++; BeginFrame(); slots.fill(-1); target = -1; refBack = { 0xDEAD, 0xDEAD }; refBackKnown = false; break; }
        default: break; } } }

int main(int argc, char** argv) {
    const uint64_t first = argc > 1 ? strtoull(argv[1], 0, 10) : 1, count = argc > 2 ? strtoull(argv[2], 0, 10) : 1000; const int noise = argc > 3 ? atoi(argv[3]) : 2; const int only = argc > 4 ? atoi(argv[4]) : 3; const bool trace = argc > 5; g_only = only;
    uint64_t left = 0, back = 0, remade = 0, proven = 0, held = 0, tiled = 0, draws = 0;
    for (g_seed = first; g_seed < first + count; g_seed++) {
        std::mt19937_64 rng(g_seed); auto R = [&](int n) { return int(rng() % n); };
        tex.clear(); surf.clear(); shaders.clear(); g_entries.clear(); g_descriptors.assign(1, nullptr); g_freeDescriptors.clear(); g_lastCopy = {}; g_heldToneMap = {}; g_barrierMap.clear(); g_deferredClear = {}; g_frame = 0; for (auto& v : g_handOverDescriptors) v.clear(); for (auto& v : g_dead) v.clear();
        g_covers = R(4) != 0; g_dropDead = R(2); g_window = R(5) == 0 ? R(60) : 400; g_post.lastCopy = R(5) != 0; g_post.toneMapHeld = R(3) != 0; g_post.toneMapTiles64 = g_post.toneMapHeld && R(2);
        if (!(only & 1)) g_post.lastCopy = false; if (!(only & 2)) g_post.toneMapHeld = g_post.toneMapTiles64 = false; g_trace = trace;
        g_swapChain->images.clear(); for (int i = 0; i < 3; i++) g_swapChain->images.push_back(std::make_unique<RenderTexture>()); g_swapChain->w = g_swapChain->h = 4; static GuestSurface back0(ResourceType::RenderTarget); back0.framebuffers.clear(); back0.width = back0.height = 4; back0.format = BACKBUFFER_FORMAT; back0.destinationTextures.clear(); g_backBuffer = &back0;
        // Surfaces: 0 HDR, 1 exposure, 2 S, 3 glow, 4 half A, 5 half B. Textures: 0 HDR, 1 exposure, 2 T1, 3 U, 4 glow, 5 half, 6 file, 7 spare of S's size.
        for (auto [w, f] : { std::pair{ 4, RenderFormat::R16G16B16A16_FLOAT }, { 1, RenderFormat::R16G16B16A16_FLOAT }, { 4, RenderFormat::R8G8B8A8_UNORM }, { 2, RenderFormat::R8G8B8A8_UNORM }, { 2, RenderFormat::R8G8B8A8_UNORM }, { 2, RenderFormat::R8G8B8A8_UNORM } }) MakeSurface(w, f);
        for (auto [w, f] : { std::pair{ 4, RenderFormat::R16G16B16A16_FLOAT }, { 1, RenderFormat::R16G16B16A16_FLOAT }, { 4, RenderFormat::R8G8B8A8_UNORM }, { 4, RenderFormat::R8G8B8A8_UNORM }, { 2, RenderFormat::R8G8B8A8_UNORM }, { 2, RenderFormat::R8G8B8A8_UNORM }, { 1, RenderFormat::R8G8B8A8_UNORM }, { 4, RenderFormat::R8G8B8A8_UNORM } }) MakeTexture(w, f);
        refTex.assign(tex.size(), {}); refSurf.assign(surf.size(), {});
        // Shaders: 0 one slot, 1 two slots, 2 the copy, 3 the tone map (0, 1), 4 none, last: the vertex shader.
        static ShaderCacheEntry entries[6]; entries[0] = { 10, 0, 1 }; entries[1] = { 11, 0, 3 }; entries[2] = { 100, SHADER_FLAG_PIXEL_COPY, 1 }; entries[3] = { 0x132D2F2079D74CB3, 0, 3 }; entries[4] = { 14, 0, 0 }; entries[5] = { 15, SHADER_FLAG_POSITION_PASS_THROUGH | SHADER_FLAG_TEXCOORD_PASS_THROUGH, 0 };
        for (auto& e : entries) { shaders.push_back(std::make_unique<GuestShader>()); shaders.back()->shaderCacheEntry = &e; g_entries[e.hash] = &e; }
        g_cmds.clear(); auto E = [&](Type t, int a = 0, int b = 0, uint64_t c = 0) { g_cmds.push_back({ t, a, b, c }); };
        const int edges = R(2) * 2; auto noisy = [&] { for (int n = R(100) < noise ? 1 + R(3) : 0; n > 0; n--) switch (R(9)) {
            case 0: E(SET_TEXTURE, R(3), R(8)); break; case 1: E(RESOLVE, R(8)); break; case 2: E(CLEAR, R(2), 1 + R(3), rng()); break; case 3: E(UPDATE, R(8), 0, rng()); break; case 4: E(DESTRUCT, R(8)); break;
            case 5: { int t = R(7) - 1; E(SET_TARGET, t); E(SHADER, R(5)); E(BLEND, R(2)); E(MASK, 15); E(SET_TEXTURE, 0, R(8)); E(SET_TEXTURE, 1, R(8)); E(R(3) ? DRAW : INDEXED, R(8), 0, R(9)); break; } case 6: E(CONSTANT, R(8), 0, rng()); break; case 7: E(SET_TARGET, R(7) - 1); break; case 8: E(PRESENT); break; } };
        auto D = [&](int target, int shader, int t0, int t1, bool blend = false, int mask = 15) { noisy(); E(SET_TARGET, target); E(SHADER, shader); E(BLEND, blend); E(MASK, mask); if (t0 >= 0) E(SET_TEXTURE, 0, t0); if (t1 >= 0) E(SET_TEXTURE, 1, t1); E(CONSTANT, R(8), 0, rng()); if (R(100) >= noise) E(DRAW, 1 | edges, 0, R(3)); };
        E(UPDATE, 6, 0, rng());
        const int late = R(4) == 0 ? 1 + R(3) : 0; // Of three frames, those with things drawn over the finished picture.
        auto L = [&] { if (R(3) < late) for (int n = 1 + R(2); n > 0; n--) { E(SET_TARGET, 2); E(SHADER, R(2) ? 0 : 4); E(BLEND, R(2)); E(MASK, 15); E(SET_TEXTURE, 0, 6); E(R(4) ? INDEXED : DRAW, R(2) ? 0 : 1 | edges, 1, R(9)); g_lateDraws++; } };
        for (int f = 0; f < 24; f++) { const bool hub = R(12) != 0, blur = R(20) != 0;
            if (hub) { E(SET_TARGET, 0); E(CLEAR, 0, 3, rng()); D(0, 0, 6, -1, true); E(RESOLVE, 0); D(1, 0, 0, -1); E(RESOLVE, 1); D(2, 3, 0, 1); E(RESOLVE, 2); D(3, 0, 0, -1); E(RESOLVE, 4); D(3, 1, 4, 1); E(RESOLVE, 4); D(2, 0, 4, -1, true); D(2, 0, 0, -1, false, 8); E(RESOLVE, 2);
                D(4, 0, 2, -1); E(RESOLVE, 5); D(4, 0, 5, -1); E(RESOLVE, 5); D(2, 1, 2, 5); if (!blur) L(); E(RESOLVE, 3);
                if (blur) { D(5, 0, 3, -1); E(RESOLVE, 5); D(5, 0, 5, -1); E(RESOLVE, 5); D(5, 1, 5, 6); E(RESOLVE, 5); D(2, 0, 5, -1, true); L(); E(RESOLVE, 3); } }
            else if (R(2)) { E(SET_TARGET, 2); E(RESOLVE, 3); }
            D(-1, 2, 3, -1); for (int k = R(4); k > 0; k--) D(-1, 0, 6, -1, true); if (R(15) == 0) D(-1, 0, 3, -1, true); if (R(25) == 0) D(-1, 1, 6, 2, true); E(PRESENT); }
        // At the end everything is looked at.
        for (int t = 0; t < 8; t++) { E(SET_TARGET, -1); E(SHADER, 0); E(BLEND, 0); E(MASK, 15); E(SET_TEXTURE, 0, t); E(DRAW, 1 | edges, 0, 1); E(PRESENT); }
        for (int s = 0; s < 6; s++) { static const int same[] = { 0, 1, 2, 4, 5, 5 }; E(SET_TARGET, s); E(RESOLVE, same[s]); E(SET_TARGET, -1); E(SHADER, 0); E(BLEND, 0); E(MASK, 15); E(SET_TEXTURE, 0, same[s]); E(DRAW, 1 | edges, 0, 1); E(PRESENT); }
        // (A swap to another size of textures by the noise's resolves is not the game's: the model's images have none.)
        Run(); left += g_lastCopy.leftOut; back += g_lastCopy.givenBack; remade += g_lastCopy.remade; proven += g_lastCopy.proven; held += g_heldToneMap.held; tiled += g_heldToneMap.tiled; }
    printf("%llu runs, %llu presents, %llu compared; left out %llu (proven %llu), copied back %llu, made again %llu; held %llu, tiled %llu; late draws %llu; errors %d\n", (unsigned long long)count, (unsigned long long)g_presents, (unsigned long long)g_compared, (unsigned long long)left, (unsigned long long)proven, (unsigned long long)back, (unsigned long long)remade, (unsigned long long)held, (unsigned long long)tiled, (unsigned long long)g_lateDraws, g_errors);
    return g_errors != 0; }
