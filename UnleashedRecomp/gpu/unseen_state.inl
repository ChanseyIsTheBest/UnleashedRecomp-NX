// Part of video.cpp, for the check of SwitchSkipUnseenInWalk (SwitchSkipUnseenCheck): does a draw that is made need something that only a draw
// that would be left out has set? Then the picture would be another one. The check draws everything; beside that, this keeps what the device
// would hold if the left-out draws had never been: a value written for one of those counts as `now` alone, any other also as `real`. Before each
// draw that is made, whatever kind of draw it is, all that its shaders can read must be the same in both. Of the device this covers the float and
// bool constants, textures, sampler and render states, both shaders, the declaration, streams and indices. The engine's own notes of what it set
// last (the declaration and the light map of the terrain's walk, whether there are bones, the render states of 822E6F00) go with the device:
// leaving out the writer of a value leaves out its note, so after left-out draws the notes that they changed are made to forget. A shader's count
// of registers goes up to the highest that it names, and all below counts as read. But not all of a palette: c28 on is read by index in 143 vertex
// shaders, if b0 says that there are bones, up to the last bone that the mesh has; no other names a register there but one. Nothing is left open:
// what is reported would be drawn with a value that the game would not have there. One difference is not a fault, and is counted and listed for itself:
// the position and range of a local light whose colour is black both ways. (A left-out draw set the light, the next one put it off. All 455 pixel
// shaders with local lights multiply all that they make of the two, each step clamped to a number, by the colour.) The game's D3D thread only.
// Costs a lot; for the emulator.
#include <gpu/draw_bounds.h>
struct UnseenState
{
    enum Kind : uint32_t
    {
        VERTEX_CONSTANT,
        PIXEL_CONSTANT,
        BOOLS,
        TEXTURE,
        SAMPLER,
        RENDER_STATE,
        VERTEX_SHADER,
        PIXEL_SHADER,
        DECLARATION,
        STREAM,
        INDICES,
        BLACK_LIGHT, // (no fault)
        KINDS
    };
    static constexpr const char* NAMES[KINDS] = { "vertex constant", "pixel constant", "bools", "texture", "sampler", "render state", "vertex shader",
        "pixel shader", "declaration", "stream", "indices", "black light's" };
    static constexpr uint32_t STATES = 0x200;
    // The velocity map's vertex shader has two palettes: the bones, and at c103 those of the frame before. The shaders' other constants are from c178.
    static constexpr uint32_t PALETTE_BEFORE = 103, PALETTE_END = 178;
    static constexpr uint64_t PALETTES = 0x4620B236DC38100C, NO_PALETTE = 0xF573A4B1B34B1BE0, VELOCITY = 0x99DC3F27E402700D;

    struct Device
    {
        uint32_t constants[2][256][4];
        uint32_t bools[2];
        uint32_t samplers[16][6];
        uint64_t textures[16];
        uint64_t streams[16];
        uint32_t states[STATES];
        const GuestShader* shaders[2];
        uint64_t declaration, indices;
    };
    Device now{}, real{};
    bool started = false, skipping = false;
    uint32_t paletteEnds[2]{}; // the register after the bones, and after those of the frame before, uploaded since the last draw; 0: not that way
    uint8_t samplerNotes[2][16][2]{}; // now, real: two bytes the device keeps of each sampler (+11924, +12002), which its functions go by
    uint64_t draws = 0, skipped = 0, different = 0, black = 0, velocity = 0, velocityAfter = 0, puts = 0, putsWrong = 0;
    bool lastSkipped = false;
    uint32_t presents = 0;

    struct Finding
    {
        uint64_t count = 0;
        uint32_t now = 0, real = 0;
        uint64_t other = 0; // the other shader
        bool walk = false;  // of the two walks
    };
    std::map<std::tuple<uint32_t, uint32_t, uint64_t>, Finding> findings; // kind, number, shader

    // The engine's own memory of the walk: what a stretch of left-out draws has changed in it. (Reported only: gpu/unseen_walk.inl says what each is.)
    static constexpr uint32_t NOTES = 4, FLAGS = 1, RENDERER = 2, HOLDER = 3, NOTE_BYTES = 320;
    static constexpr const char* NOTE_NAMES[NOTES] = { "the walk's context", "its flags", "the renderer", "the device's holder" };
    uint32_t notes[NOTES]{}; // guest addresses
    uint8_t before[NOTES][NOTE_BYTES];
    // The render states that a bundle sets: 822E6F00 keeps the last value of each in the holder.
    static constexpr uint32_t FILTERED[] = { 56, 60, 72, 76, 204, 208 };
    uint32_t filtered[std::size(FILTERED)]{};
    std::map<std::pair<uint32_t, uint32_t>, std::array<uint64_t, 3>> changed; // which, offset: how often; the last word before and after
};
static std::unique_ptr<UnseenState> g_unseenState;
static GuestDevice* g_unseenDevice = nullptr;

static void UnseenNote(UnseenState::Kind kind, uint32_t index, uint32_t now, uint32_t real, bool pixel)
{
    auto& state = *g_unseenState;
    const auto hash = [&](uint32_t stage) { return state.now.shaders[stage] != nullptr && state.now.shaders[stage]->shaderCacheEntry != nullptr ? state.now.shaders[stage]->shaderCacheEntry->hash : 0; };
    auto& finding = state.findings[{ kind, index, hash(pixel) }];
    finding.count++;
    finding.now = now;
    finding.real = real;
    finding.other = hash(!pixel);
    finding.walk = unseen_walk::g_drawn != unseen_walk::UNKNOWN;
}

// The constants, bools and samplers are the game's to write, in many places. Whether a word was written again with the value it had cannot be
// seen from the value, and just that is the usual case after a draw that was left out (the bones of the same instance, once for each of its
// meshes). So the words that only left-out draws have set hold UNSEEN_MARK between draws: what still has it at the next draw was not written.
static constexpr uint32_t UNSEEN_MARK = 0xADDBBA7F; // (Big endian: a not-a-number that nothing computes.)

template<typename F>
static void UnseenEachWord(GuestDevice* device, F&& f) // (the last: marked between draws)
{
    auto& now = g_unseenState->now;
    auto& real = g_unseenState->real;
    static_assert(sizeof(GuestSamplerState) == 24);
    f(now.constants[0][0], real.constants[0][0], device->vertexShaderFloatConstants, sizeof(now.constants[0]) / 4, true);
    f(now.constants[1][0], real.constants[1][0], device->pixelShaderFloatConstants, sizeof(now.constants[1]) / 4, true);
    f(&now.bools[0], &real.bools[0], &device->vertexShaderBoolConstants[0], 1, false);
    f(&now.bools[1], &real.bools[1], &device->pixelShaderBoolConstants[0], 1, false);
    f(now.samplers[0], real.samplers[0], device->samplerStates, sizeof(now.samplers) / 4, false);
}

// Takes over what was written since the last look, and gives the device its words back (a draw follows, or a change of who writes).
static void UnseenLookAtDevice(GuestDevice* device)
{
    UnseenEachWord(device, [skipping = g_unseenState->skipping](uint32_t* now, uint32_t* real, void* words, size_t count, bool marked)
    {
        auto* const bytes = static_cast<uint8_t*>(words);
        for (size_t i = 0; i < count; i++)
        {
            uint32_t word;
            memcpy(&word, bytes + i * 4, 4);
            if (marked && word == UNSEEN_MARK)
            {
                memcpy(bytes + i * 4, &now[i], 4);
                continue;
            }
            if (!marked && word == now[i])
                continue;
            // (Marked, without its mark and with the same value: written again, or never by a left-out draw alone.)
            now[i] = word;
            if (!skipping)
                real[i] = word;
        }
    });

    // b0, whether there are bones, written with the value it had: by 822C6518 alone, which leaves its note, and the device's "bools are new".
    auto& state = *g_unseenState;
    const uint32_t bones = __builtin_bswap32(1), renderer = state.notes[UnseenState::RENDERER];
    if (!state.skipping && ((state.now.bools[0] ^ state.real.bools[0]) & bones) != 0 && (device->dirtyFlags[4].get() & 0x100000000000000ull) != 0 &&
        renderer != 0 && *(static_cast<const uint8_t*>(g_memory.Translate(renderer)) + 270) != 0xFF)
    {
        state.real.bools[0] = (state.real.bools[0] & ~bones) | (state.now.bools[0] & bones);
    }
}

// After a draw: the marks. Not on bools and samplers, of which the game changes bits of a word: those are told by their value.
static void UnseenMarkDevice(GuestDevice* device)
{
    UnseenEachWord(device, [](uint32_t* now, uint32_t* real, void* words, size_t count, bool marked)
    {
        if (!marked || memcmp(now, real, count * 4) == 0)
            return;
        auto* const bytes = static_cast<uint8_t*>(words);
        for (size_t i = 0; i < count; i++)
        {
            if (now[i] != real[i])
                memcpy(bytes + i * 4, &UNSEEN_MARK, 4);
        }
    });
}

// 82E18118: the bones of the draw to come, from this register up to that one.
void unseen_walk::WatchPalette(uint32_t first, uint32_t end)
{
    if (g_unseenState != nullptr && IsPresentThread())
        g_unseenState->paletteEnds[first == UnseenState::PALETTE_BEFORE] = end;
}

// A sampler's state: bits of its words, some of them worked out from others and from the device's own notes. So the device's function is run
// twice: on what there would be without the draws left out, and on what there is.
static constexpr uint32_t UNSEEN_SAMPLER_FUNCTIONS = PPC_CODE_BASE + PPC_CODE_SIZE + 0x100; // (Past those for render states: CreateDevice.)
static uint32_t g_unseenSamplerGuest[0x14]; // the device's own, as it has them
static_assert(sizeof(g_unseenSamplerGuest) == sizeof(GuestDevice::setSamplerStateFunctions));

template<uint32_t TYPE>
static void UnseenSetSampler(PPCContext& __restrict ctx, uint8_t* base)
{
    PPCFunc* const set = g_memory.FindFunction(__builtin_bswap32(g_unseenSamplerGuest[TYPE]));
    auto* const state = g_unseenState.get();
    const uint32_t index = ctx.r4.u32;
    auto* const bytes = base + ctx.r3.u32;
    auto* const device = reinterpret_cast<GuestDevice*>(bytes);
    if (state == nullptr || !state->started || device != g_unseenDevice || index >= 16 || !IsPresentThread())
    {
        set(ctx, base);
        return;
    }

    uint32_t (&now)[6] = state->now.samplers[index];
    uint32_t (&real)[6] = state->real.samplers[index];
    static_assert(sizeof(now) == sizeof(device->samplerStates[0]));
    uint8_t* const notes[2] = { bytes + 11924 + index, bytes + 12002 + index };
    const auto load = [&](uint32_t (&words)[6], uint8_t (&kept)[2])
    {
        memcpy(words, &device->samplerStates[index], sizeof(words));
        kept[0] = *notes[0];
        kept[1] = *notes[1];
    };
    const auto store = [&](const uint32_t (&words)[6], const uint8_t (&kept)[2])
    {
        memcpy(&device->samplerStates[index], words, sizeof(words));
        *notes[0] = kept[0];
        *notes[1] = kept[1];
    };

    // (Written since by another way than these functions: as the constants, by its value.)
    uint32_t words[6];
    memcpy(words, &device->samplerStates[index], sizeof(words));
    for (uint32_t i = 0; i < 6; i++)
    {
        if (words[i] != now[i] && !state->skipping)
            real[i] = words[i];
        now[i] = words[i];
    }

    if (!state->skipping)
    {
        const uint64_t arguments[3] = { ctx.r3.u64, ctx.r4.u64, ctx.r5.u64 };
        load(now, state->samplerNotes[0][index]);
        store(real, state->samplerNotes[1][index]);
        set(ctx, base);
        load(real, state->samplerNotes[1][index]);
        store(now, state->samplerNotes[0][index]);
        ctx.r3.u64 = arguments[0];
        ctx.r4.u64 = arguments[1];
        ctx.r5.u64 = arguments[2];
    }
    set(ctx, base);
    load(now, state->samplerNotes[0][index]);
}

static void UnseenSamplerFunctions(GuestDevice* device, bool on)
{
    [&]<size_t... TYPES>(std::index_sequence<TYPES...>)
    {
        const auto each = [&](size_t type, PPCFunc* function)
        {
            const uint32_t address = UNSEEN_SAMPLER_FUNCTIONS + uint32_t(type) * 4;
            if (on)
            {
                g_memory.InsertFunction(address, function);
                g_unseenSamplerGuest[type] = std::exchange(device->setSamplerStateFunctions[type], __builtin_bswap32(address));
            }
            else
            {
                device->setSamplerStateFunctions[type] = g_unseenSamplerGuest[type];
            }
        };
        (each(TYPES, UnseenSetSampler<uint32_t(TYPES)>), ...);
    }(std::make_index_sequence<std::size(g_unseenSamplerGuest)>());
}

// Round a value that is set after all (gpu/unseen_setup.inl): the check has drawn everything, so the device has it already.
static void UnseenWatchPut(uint32_t kind, uint32_t index, bool before)
{
    if (!unseen_walk::g_watch || g_unseenState == nullptr || g_unseenDevice == nullptr)
        return;
    auto& state = *g_unseenState;
    UnseenLookAtDevice(g_unseenDevice);
    struct Value
    {
        uint64_t texture;
        uint32_t words[6];
    } value{};
    if (kind < 2)
    {
        memcpy(value.words, state.now.constants[kind][index], 16);
    }
    else if (kind > 2) // (whole numbers: 82BDFD20 and 82BDFD78 keep them in a word each; the device's own copy is all there is)
    {
        value.words[0] = reinterpret_cast<const be<uint32_t>*>(g_unseenDevice)[(kind == 3 ? 2536 : 2552) + index];
    }
    else
    {
        value.texture = state.now.textures[index];
        memcpy(value.words, state.now.samplers[index], sizeof(value.words));
    }
    UnseenMarkDevice(g_unseenDevice);

    static Value s_before;
    if (before)
    {
        s_before = value;
        return;
    }
    state.puts++;
    state.putsWrong += memcmp(&s_before, &value, sizeof(value)) != 0;
}

// The same for local lights from the `first` on: position and range, and the colour if `all`. (The renderer knows their registers.)
static void UnseenWatchLights(const uint8_t* renderer, uint32_t first, bool all, bool before)
{
    if (!unseen_walk::g_watch || g_unseenState == nullptr || g_unseenDevice == nullptr)
        return;
    auto& state = *g_unseenState;
    using Values = std::array<std::array<uint32_t, 4>, unseen_walk::LIGHTS * 3>;
    Values values{};
    UnseenLookAtDevice(g_unseenDevice);
    for (uint32_t i = first; i < unseen_walk::LIGHTS; i++)
    {
        const uint32_t colour = renderer[unseen_walk::LIGHT_REGISTERS + i * 2];
        for (uint32_t k = 0; k < 3 && colour != 0 && colour < 223; k++)
        {
            if (k != 1 || all)
                memcpy(&values[i * 3 + k], state.now.constants[1][colour - 1 + k], 16);
        }
    }
    UnseenMarkDevice(g_unseenDevice);

    static Values s_before;
    if (before)
    {
        s_before = values;
        return;
    }
    state.puts += (unseen_walk::LIGHTS - first) * (all ? 3 : 2);
    for (size_t i = 0; i < values.size(); i++)
        state.putsWrong += values[i] != s_before[i];
}

template<typename T>
static void UnseenWatch(T UnseenState::Device::* member, T value)
{
    if (!IsPresentThread() || g_unseenState == nullptr)
        return;
    g_unseenState->now.*member = value;
    if (!g_unseenState->skipping)
        g_unseenState->real.*member = value;
}

template<typename T, size_t COUNT>
static void UnseenWatch(T (UnseenState::Device::* member)[COUNT], uint32_t index, T value)
{
    if (!IsPresentThread() || g_unseenState == nullptr || index >= COUNT)
        return;
    (g_unseenState->now.*member)[index] = value;
    if (!g_unseenState->skipping)
        (g_unseenState->real.*member)[index] = value;
}

// The bundle that comes: the walk's context and flags.
void unseen_walk::WatchWalk(uint32_t context, uint32_t flags)
{
    if (g_unseenState == nullptr || g_unseenState->skipping)
        return;
    const auto word = [](uint32_t address) { return __builtin_bswap32(*static_cast<const uint32_t*>(g_memory.Translate(address))); };
    const uint32_t notes[UnseenState::NOTES] = { context, flags, word(context + 4), word(context) };
    memcpy(g_unseenState->notes, notes, sizeof(notes));
}

// From here on what is written is (or is not) for draws that would be left out. What is on its way in the device goes out first.
void unseen_walk::Skipping(bool on)
{
    if (g_unseenState == nullptr || g_unseenState->skipping == on)
        return;
    if (g_unseenDevice != nullptr)
        UnseenLookAtDevice(g_unseenDevice);
    g_unseenState->skipping = on;
    if (g_unseenDevice != nullptr)
        UnseenMarkDevice(g_unseenDevice);

    auto& state = *g_unseenState;
    for (uint32_t which = 0; which < UnseenState::NOTES; which++)
    {
        if (state.notes[which] == 0)
            continue;
        const auto* const bytes = static_cast<const uint8_t*>(g_memory.Translate(state.notes[which]));
        for (uint32_t at = 0; !on && at < UnseenState::NOTE_BYTES; at += 4)
        {
            uint32_t was, is;
            memcpy(&was, state.before[which] + at, 4);
            memcpy(&is, bytes + at, 4);
            if (was != is)
            {
                auto& change = state.changed[{ which, at }];
                change = { change[0] + 1, __builtin_bswap32(was), __builtin_bswap32(is) };
            }
        }
        if (on)
            memcpy(state.before[which], bytes, UnseenState::NOTE_BYTES);
    }

    // What the engine remembers of the last draw would be another thing without such a draw, so that the next one sets it: here it has to do so,
    // too. (The light map, whether there are bones, the declaration: no value that there is.) A light that it has put off is still on without it.
    const auto forget = [&](uint32_t which, uint32_t at, uint32_t bytes, int value)
    {
        auto* const note = state.notes[which] != 0 ? static_cast<uint8_t*>(g_memory.Translate(state.notes[which])) + at : nullptr;
        if (note != nullptr && memcmp(note, state.before[which] + at, bytes) != 0)
            memset(note, value, bytes);
    };
    if (const uint32_t holder = state.notes[UnseenState::HOLDER]; holder != 0)
    {
        for (uint32_t i = 0; i < std::size(UnseenState::FILTERED); i++)
        {
            auto* const last = static_cast<uint8_t*>(g_memory.Translate(holder)) + UnseenState::FILTERED[i] * 140 + 132;
            if (on)
                memcpy(&state.filtered[i], last, 4);
            else if (memcmp(&state.filtered[i], last, 4) != 0)
                memset(last, 0xFF, 4);
        }
    }
    if (!on)
    {
        forget(UnseenState::FLAGS, 4, 4, 0);
        forget(UnseenState::RENDERER, 270, 1, 0xFF);
        forget(UnseenState::HOLDER, 4, 4, 0);
    }
    if (!on && state.notes[UnseenState::RENDERER] != 0)
    {
        auto* const off = static_cast<uint8_t*>(g_memory.Translate(state.notes[UnseenState::RENDERER])) + LIGHTS_OFF;
        for (uint32_t i = 0; i < LIGHTS; i++)
            off[i] = state.before[UnseenState::RENDERER][LIGHTS_OFF + i] == 0 ? 0 : off[i];
    }
}

// Whether a pixel shader constant is the position or range of a light (the registers before and after its colour) that is black with the left-out draws
// and without them.
static bool UnseenBlackLight(const UnseenState& state, uint32_t index)
{
    if (state.notes[UnseenState::RENDERER] == 0)
        return false;
    const auto* const registers = static_cast<const uint8_t*>(g_memory.Translate(state.notes[UnseenState::RENDERER])) + unseen_walk::LIGHT_REGISTERS;
    for (uint32_t i = 0; i < unseen_walk::LIGHTS; i++)
    {
        const uint32_t colour = registers[i * 2];
        if (colour == 0 || colour >= 223 || (index != colour - 1 && index != colour + 1))
            continue;
        const auto black = [colour](const UnseenState::Device& device)
        {
            const uint32_t* const words = device.constants[1][colour];
            return ((words[0] | words[1] | words[2]) & 0xFFFFFF7Fu) == 0; // (big-endian; -0 is black, too)
        };
        return black(state.now) && black(state.real);
    }
    return false;
}

// Before a draw.
static void UnseenWatchDraw(GuestDevice* device, bool indexed, bool ownVertices)
{
    auto& state = *g_unseenState;
    if (g_unseenDevice != device)
    {
        if (g_unseenDevice != nullptr)
            UnseenSamplerFunctions(g_unseenDevice, false);
        UnseenSamplerFunctions(device, true);
        g_unseenDevice = device;
    }
    UnseenLookAtDevice(device);
    if (!state.started)
    {
        // What was set before the watch began: known by the next frame or not at all.
        state.started = true;
        state.real = state.now;
        for (uint32_t i = 0; i < 16; i++)
        {
            for (auto& kept : state.samplerNotes)
            {
                kept[i][0] = reinterpret_cast<const uint8_t*>(device)[11924 + i];
                kept[i][1] = reinterpret_cast<const uint8_t*>(device)[12002 + i];
            }
        }
    }
    const uint32_t paletteEnds[2] = { std::exchange(state.paletteEnds[0], 0), std::exchange(state.paletteEnds[1], 0) };
    const bool afterSkipped = std::exchange(state.lastSkipped, state.skipping);
    if (state.skipping)
    {
        state.skipped++;
        return;
    }
    state.draws++;
    if (const GuestShader* const shader = state.now.shaders[0]; shader != nullptr && shader->shaderCacheEntry != nullptr &&
        (shader->shaderCacheEntry->hash == UnseenState::PALETTES || shader->shaderCacheEntry->hash == UnseenState::VELOCITY))
    {
        state.velocity++;
        state.velocityAfter += afterSkipped;
    }

    const auto& now = state.now;
    const auto& real = state.real;
    uint32_t slots = 0;
    bool any = false, black = false;
    for (uint32_t stage = 0; stage < 2; stage++)
    {
        const GuestShader* const shader = now.shaders[stage];
        if (shader != real.shaders[stage])
        {
            UnseenNote(stage == 0 ? UnseenState::VERTEX_SHADER : UnseenState::PIXEL_SHADER, 0, 0, 0, stage);
            any = true;
        }
        if (shader == nullptr || shader->shaderCacheEntry == nullptr)
            continue;
        slots |= shader->shaderCacheEntry->textureSlotsRead;
        const uint32_t registers = std::min(shader->shaderCacheEntry->float4ConstantRegisters, stage == 0 ? 256u : 224u);
        // What of the palettes is not read: all without bones, else what is past the mesh's own. How many it has is known from 82E18118; the
        // velocity map's draws upload theirs one by one (82E17B90), from the first on: up to the first that was not written again. (One bone at least.)
        uint32_t unread[2][2]{};
        const uint64_t hash = shader->shaderCacheEntry->hash;
        for (uint32_t i = 0; stage == 0 && hash != UnseenState::NO_PALETTE && i < (hash == UnseenState::PALETTES ? 2u : 1u); i++)
        {
            const uint32_t first = i == 0 ? draw_bounds::PALETTE : UnseenState::PALETTE_BEFORE;
            const uint32_t end = i == 0 && hash == UnseenState::PALETTES ? UnseenState::PALETTE_BEFORE : UnseenState::PALETTE_END;
            uint32_t own = first;
            if ((__builtin_bswap32(now.bools[0]) & 1) != 0)
            {
                own = paletteEnds[i];
                if (own == 0)
                {
                    for (own = first; own < end && memcmp(now.constants[0][own], real.constants[0][own], 16) == 0; own++) {}
                    own = own == first ? first + 3 : first + (own - first + 2) / 3 * 3;
                }
            }
            unread[i][0] = own;
            unread[i][1] = end;
        }
        const auto read = [&unread](uint32_t i) { return (i < unread[0][0] || i >= unread[0][1]) && (i < unread[1][0] || i >= unread[1][1]); };
        if (memcmp(now.constants[stage], real.constants[stage], registers * 16) != 0)
        {
            for (uint32_t i = 0; i < registers; i++)
            {
                if (read(i) && memcmp(now.constants[stage][i], real.constants[stage][i], 16) != 0)
                {
                    const bool light = stage == 1 && UnseenBlackLight(state, i);
                    UnseenNote(light ? UnseenState::BLACK_LIGHT : stage == 0 ? UnseenState::VERTEX_CONSTANT : UnseenState::PIXEL_CONSTANT, i,
                        __builtin_bswap32(now.constants[stage][i][0]), __builtin_bswap32(real.constants[stage][i][0]), stage);
                    (light ? black : any) = true;
                }
            }
        }
        if (now.bools[stage] != real.bools[stage])
        {
            UnseenNote(UnseenState::BOOLS, stage, __builtin_bswap32(now.bools[stage]), __builtin_bswap32(real.bools[stage]), stage);
            any = true;
        }
    }
    for (uint32_t i = 0; i < 16; i++)
    {
        if ((slots >> i & 1) != 0 && now.textures[i] != real.textures[i])
        {
            UnseenNote(UnseenState::TEXTURE, i, uint32_t(now.textures[i]), uint32_t(real.textures[i]), true);
            any = true;
        }
        if ((slots >> i & 1) != 0 && memcmp(now.samplers[i], real.samplers[i], sizeof(now.samplers[i])) != 0)
        {
            uint32_t word = 0;
            while (now.samplers[i][word] == real.samplers[i][word])
                word++;
            UnseenNote(UnseenState::SAMPLER, i * 16 + word, __builtin_bswap32(now.samplers[i][word]), __builtin_bswap32(real.samplers[i][word]), true);
            any = true;
        }
        if (now.streams[i] != real.streams[i] && !ownVertices)
        {
            UnseenNote(UnseenState::STREAM, i, uint32_t(now.streams[i]), uint32_t(real.streams[i]), false);
            any = true;
        }
    }
    if (memcmp(now.states, real.states, sizeof(now.states)) != 0)
    {
        for (uint32_t i = 0; i < UnseenState::STATES; i++)
        {
            if (now.states[i] != real.states[i])
            {
                UnseenNote(UnseenState::RENDER_STATE, i, now.states[i], real.states[i], true);
                any = true;
            }
        }
    }
    if (now.declaration != real.declaration)
    {
        UnseenNote(UnseenState::DECLARATION, 0, 0, 0, false);
        any = true;
    }
    if (indexed && now.indices != real.indices) // (A draw with its own vertices has no streams.)
    {
        UnseenNote(UnseenState::INDICES, 0, 0, 0, false);
        any = true;
    }
    state.different += any;
    state.black += black && !any;
}

// Round each of the device's draws.
struct UnseenDrawWatch
{
    GuestDevice* const device;
    UnseenDrawWatch(GuestDevice* drawing, bool indexed, bool ownVertices = false) : device(unseen_walk::g_watch && g_unseenState != nullptr && IsPresentThread() ? drawing : nullptr)
    {
        if (device != nullptr) [[unlikely]]
            UnseenWatchDraw(device, indexed, ownVertices);
    }
    ~UnseenDrawWatch()
    {
        if (device != nullptr) [[unlikely]]
            UnseenMarkDevice(device);
    }
};

static void UnseenWatchReport();

// In Present: begins and ends with the check, and says what it found every 600 frames and at its end.
static void UnseenWatchPresent(bool on)
{
    if (on != (g_unseenState != nullptr))
    {
        if (!on && g_unseenDevice != nullptr)
        {
            UnseenLookAtDevice(g_unseenDevice); // (Its words back, and its functions.)
            UnseenSamplerFunctions(std::exchange(g_unseenDevice, nullptr), false);
        }
        if (!on)
            UnseenWatchReport();
        g_unseenState = on ? std::make_unique<UnseenState>() : nullptr;
        unseen_walk::g_watch = on;
        return;
    }
    if (on && ++g_unseenState->presents % 600 == 0)
        UnseenWatchReport();
}

static void UnseenWatchReport()
{
    auto& state = *g_unseenState;
    fprintf(stderr, "[walk] CHECK of the state: %llu draws would be left out; of the %llu others %llu can read something that only a left-out draw set:%s\n",
        (unsigned long long)state.skipped, (unsigned long long)state.draws, (unsigned long long)state.different, state.different == 0 ? " none" : "");
    fprintf(stderr, "[walk]   %llu of them were the velocity map's, %llu directly after a draw left out; %llu values of materials set after all, %llu of them WRONG\n",
        (unsigned long long)state.velocity, (unsigned long long)state.velocityAfter, (unsigned long long)state.puts, (unsigned long long)state.putsWrong);
    fprintf(stderr, "[walk]   %llu more differ only in the position or range of a light that is black both ways: no fault\n", (unsigned long long)state.black);
    std::vector<std::pair<std::tuple<uint32_t, uint32_t, uint64_t>, UnseenState::Finding>> found(state.findings.begin(), state.findings.end());
    // (Registers in a row that as many draws of a shader found are one line.)
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b)
    {
        const auto key = [](const auto& f) { return std::make_tuple(std::get<0>(f.first) <= UnseenState::PIXEL_CONSTANT, std::get<0>(f.first), std::get<2>(f.first), ~f.second.count, std::get<1>(f.first)); };
        return key(a) < key(b);
    });
    uint32_t lines = 0;
    for (size_t i = 0; i < found.size() && lines < 100; lines++)
    {
        const auto& [key, finding] = found[i];
        size_t last = i;
        while (last + 1 < found.size() && std::get<0>(found[last + 1].first) == std::get<0>(key) && std::get<2>(found[last + 1].first) == std::get<2>(key) &&
            found[last + 1].second.count == finding.count && std::get<1>(found[last + 1].first) == std::get<1>(found[last].first) + 1)
        {
            last++;
        }
        fprintf(stderr, "[walk]   %-15s %3u to %3u  shader %016llX (with %016llX)%s  %7llu draws, last %08X for %08X\n", UnseenState::NAMES[std::get<0>(key)], std::get<1>(key),
            std::get<1>(found[last].first), (unsigned long long)std::get<2>(key), (unsigned long long)finding.other, finding.walk ? "  walk" : " other",
            (unsigned long long)finding.count, finding.now, finding.real);
        i = last + 1;
    }
    for (const auto& [key, change] : state.changed)
    {
        fprintf(stderr, "[walk]   a left-out stretch changed %s +%u: %llu times, last %08X to %08X\n", UnseenState::NOTE_NAMES[key.first], key.second, (unsigned long long)change[0],
            uint32_t(change[1]), uint32_t(change[2]));
    }
    state.changed.clear();
    state.findings.clear();
    state.draws = state.skipped = state.different = state.black = state.velocity = state.velocityAfter = state.puts = state.putsWrong = 0;
}
