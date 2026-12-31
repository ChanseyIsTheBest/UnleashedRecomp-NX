// Part of video.cpp, for SwitchSkipUnseenInWalk: what the material of a bundle that is left out as a whole would have left behind.
//
// A bundle's set-up (in 82E2C698 and 82E29020) goes through its material's parameters and textures and sets each that the two shaders have a
// register for under its name (82E1A258 for the pixel shader, 82E23180 for the vertex shader); beside that it sets registers and render states
// that are the same for every bundle. So a shader that reads something its own material does not have gets it from a bundle before: whichever set
// that register last. That one may be among those left out here. (Seen: c193 of a vertex shader, texture slots 1, 3 and 4.)
//
// Hence each bundle that is left out is written down, with the registers and slots that it would have written: those are pending. A bundle that is
// drawn takes its own away from them. Before its set-up, those pending that its shaders can read (all up to the highest they name, as the check
// counts) and that it does not write itself get their value after all: from the last bundle left out that would have written it, through the game's
// functions. At the walk's end, whatever comes after it may read anything:
//  - all that is still pending gets its value, the oldest first by way of the last writer;
//  - if the last bundle of all was left out, its set-up is run by itself: the render states and the registers of every bundle;
//  - if the last draw of all was left out, it is made after all: matrices, bones, vertices, indices, declaration and lights.
// So nothing after the walk can tell. A set-up that is not known in full (switches among its parameters, a texture that is not there yet, more
// bundles than there is room for) is run where it stands, and only its draws are left out; the report says why.
//
// Whole numbers (mrgTexcoordIndex, which most models have) are pending like the rest, but no draw needs them: the translated shaders have no register
// for them. They get their value at the walk's end, for the device's own copy.
//
// Most of the shadow maps' bundles have no pixel shader. The game leaves its half of the set-up out then, and so does the list; such a draw reads
// nothing of that half.
//
// What a set-up writes is kept by material and shaders. It is made again when the material's lists are others, when a buffer was made or destroyed
// (unseen_walk::NewEpoch: something was loaded) and every 64 frames; the values themselves are read when they are put there.

// Vertex and pixel shader constants, a bit each, texture slots, and whole numbers (16 of the vertex shader's, then 16 of the pixel shader's).
struct UnseenMask
{
    uint64_t registers[2][4]{};
    uint64_t slots = 0;
    uint64_t numbers = 0;

    bool Any() const
    {
        uint64_t any = slots | numbers;
        for (const auto& stage : registers)
            any |= stage[0] | stage[1] | stage[2] | stage[3];
        return any != 0;
    }
    template<typename F>
    UnseenMask With(const UnseenMask& other, F&& f) const
    {
        UnseenMask result;
        for (uint32_t stage = 0; stage < 2; stage++)
        {
            for (uint32_t i = 0; i < 4; i++)
                result.registers[stage][i] = f(registers[stage][i], other.registers[stage][i]);
        }
        result.slots = f(slots, other.slots);
        result.numbers = f(numbers, other.numbers);
        return result;
    }
    UnseenMask And(const UnseenMask& other) const { return With(other, [](uint64_t a, uint64_t b) { return a & b; }); }
    UnseenMask Or(const UnseenMask& other) const { return With(other, [](uint64_t a, uint64_t b) { return a | b; }); }
    UnseenMask Without(const UnseenMask& other) const { return With(other, [](uint64_t a, uint64_t b) { return a & ~b; }); }

    bool Has(uint32_t stage, uint32_t index) const { return (registers[stage][index >> 6] >> (index & 63) & 1) != 0; }
    void Set(uint32_t stage, uint32_t index) { registers[stage][index >> 6] |= 1ull << (index & 63); }
    void Clear(uint32_t stage, uint32_t index) { registers[stage][index >> 6] &= ~(1ull << (index & 63)); }
    void SetFirst(uint32_t stage, uint32_t count)
    {
        for (uint32_t i = 0; i < 4; i++)
            registers[stage][i] = count >= (i + 1) * 64 ? ~0ull : count > i * 64 ? (1ull << (count - i * 64)) - 1 : 0;
    }
};

// Why the set-up of a bundle that is left out is run all the same.
enum class UnseenWhy : uint8_t
{
    NO_SHADER,   // no material or vertex shader, or no room for more set-ups
    SLOT,        // a texture in a slot that is not a material's
    NO_TEXTURE,  // a texture that is not there yet
    SWITCH,      // a switch among the material's parameters
    COUNT,       // a parameter of an odd length
    STEPS,       // too many bundles left out in this walk
    REASONS
};

struct UnseenSetup
{
    static constexpr uint32_t PASSES = 6, LISTS = 10;
    static constexpr uint32_t TEXTURE = 2, NUMBERS = 3; // an item's kind; 0 and 1: the shaders' constants; NUMBERS and the one after: their whole numbers

    struct Item
    {
        uint8_t kind, first, count;
        uint32_t place, entry, name; // guest addresses: where the material's list has the parameter; the parameter; its name
        bool operator==(const Item&) const = default;
    };

    uint32_t shaders[2]{}, material = 0; // guest addresses: Hedgehog::Mirage's vertex and pixel shader (0: none), its material
    uint32_t lists[LISTS]{};             // the material's, as they were
    uint32_t epoch = 0, made = 0;
    uint32_t after[PASSES];
    bool known = false;
    UnseenWhy why{}; // if it is not known
    UnseenMask writes;
    std::vector<Item> items; // in the order of the set-up
};

struct UnseenSetups
{
    static constexpr uint32_t MOST = 0x1000, STEPS = 2048;

    struct Key
    {
        uint32_t vertexShader, pixelShader, material;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash
    {
        using is_avalanching = void;
        uint64_t operator()(const Key& key) const { return XXH3_64bits(&key, sizeof(key)); }
    };

    std::vector<UnseenSetup> list;
    ankerl::unordered_dense::map<Key, uint32_t, KeyHash> places;
    uint32_t last = UINT32_MAX;

    // This walk.
    bool open = false;
    uint32_t steps[STEPS]; // the set-ups left out, in order
    uint32_t count = 0;
    UnseenMask pending;

    // Its last bundle that the game would have set up; its last draw, if that was left out (terrain: an entry; models: a mesh and an instance).
    uint32_t bundle = 0, objects[4]{};
    UnseenMask bundleWrites;
    bool bundleLeft = false;
    uint32_t drawMesh = 0, draw = 0;
};
static_assert(std::size(decltype(g_unseenCounters)().setupsWhy) == uint32_t(UnseenWhy::REASONS));
static UnseenSetups g_unseenSetups;
static const GuestShader* g_unseenPixelShader = nullptr; // the pixel shader that the game's D3D thread set last

// What the set-up of a material with these shaders writes: read off the game's functions named above, with their helpers 82E19D58 and 82E22A40
// (float), 82E19F60 and 82E22E88 (whole numbers), 82E1A120 and 82E23048 (switches), 82E327C0 (textures).
static void UnseenMakeSetup(const uint8_t* base, UnseenSetup& setup)
{
    setup.items.clear();
    setup.writes = {};
    setup.known = setup.shaders[0] != 0 && setup.material != 0;
    setup.why = UnseenWhy::NO_SHADER;
    if (!setup.known)
        return;
    const auto unknown = [&setup](UnseenWhy why)
    {
        setup.known = false;
        setup.why = why;
    };

    // 82E18B28 and 82E9C7E8: a name's node in a sorted tree. +0, +8 less and more, +12 the name; `none`: the byte that says a node is none.
    const auto find = [base](uint32_t tree, uint32_t name, uint32_t none) -> uint32_t
    {
        const uint32_t end = UnseenWord(base, tree + 4);
        uint32_t found = end;
        for (uint32_t node = UnseenWord(base, end + 4), depth = 0; base[node + none] == 0 && depth < 64; depth++)
        {
            const bool less = UnseenWord(base, node + 12) < name;
            found = less ? found : node;
            node = UnseenWord(base, less ? node + 8 : node);
        }
        return found != end && UnseenWord(base, found + 12) <= name ? found : 0;
    };

    const uint32_t material = setup.material;
    for (uint32_t stage = 0; stage < 2; stage++)
    {
        if (setup.shaders[stage] == 0)
            continue;
        const uint32_t firstPart = UnseenWord(base, setup.shaders[stage] + 28), lastPart = firstPart != 0 ? UnseenWord(base, setup.shaders[stage] + 32) : 0;

        for (uint32_t part = firstPart; stage == 1 && part != lastPart; part += 8)
        {
            const uint32_t textures = UnseenWord(base, material + 20);
            const uint32_t first = textures != 0 ? UnseenWord(base, textures + 16) : 0, last = first != 0 ? UnseenWord(base, textures + 20) : 0;
            uint32_t taken = 0;
            for (uint32_t place = first; place != last; place += 8)
            {
                const uint32_t texture = UnseenWord(base, place), name = UnseenWord(base, texture + 44);
                const uint32_t node = find(UnseenWord(base, part) + 48, name, 33);
                uint32_t at = node != 0 ? UnseenWord(base, node + 20) : 0;
                const uint32_t end = at != 0 ? UnseenWord(base, node + 24) : 0;
                while (at != end && base[at] < 32 && (taken >> base[at] & 1) != 0)
                    at++;
                if (at == end)
                    continue;
                const uint32_t slot = base[at];
                if (slot >= 16 || slot == 10 || UnseenWord(base, texture + 12) == 0) // (10: the light map, which the terrain's entries set.)
                {
                    unknown(slot >= 16 || slot == 10 ? UnseenWhy::SLOT : UnseenWhy::NO_TEXTURE);
                    return;
                }
                taken |= 1u << slot;
                setup.writes.slots |= 1u << slot;
                setup.items.push_back({ UnseenSetup::TEXTURE, uint8_t(slot), 1, place, texture, name });
            }
        }

        // Float, whole numbers, switches.
        static constexpr uint32_t LISTS[3] = { 32, 48, 64 }, TREES[3] = { 12, 24, 36 };
        for (uint32_t type = 0; type < 3; type++)
        {
            if ((base[material + 79] >> type & 1) != 0)
                continue;
            const uint32_t first = UnseenWord(base, material + LISTS[type]), last = first != 0 ? UnseenWord(base, material + LISTS[type] + 4) : 0;
            for (uint32_t place = first; place != last; place += 8)
            {
                const uint32_t parameter = UnseenWord(base, place), name = UnseenWord(base, parameter);
                for (uint32_t part = firstPart; part != lastPart; part += 8)
                {
                    const uint32_t node = find(UnseenWord(base, part) + TREES[type], name, 21);
                    if (node == 0)
                        continue;
                    const int32_t count = std::min(int32_t(base[node + 17]), int32_t(UnseenWord(base, parameter + 4)));
                    const uint32_t index = base[node + 16];
                    if (type == 2 || count <= 0 || count > 255 || index + count > (type == 1 ? 16 : 256))
                    {
                        unknown(type == 2 ? UnseenWhy::SWITCH : UnseenWhy::COUNT);
                        return;
                    }
                    if (type == 1)
                        setup.writes.numbers |= ((1ull << count) - 1) << (index + stage * 16);
                    for (int32_t i = 0; type == 0 && i < count; i++)
                        setup.writes.Set(stage, index + i);
                    setup.items.push_back({ uint8_t(stage + (type == 1 ? UnseenSetup::NUMBERS : 0)), uint8_t(index), uint8_t(count), place, parameter, name });
                }
            }
        }
    }
}

// The set-up of a material with the shaders that are set now; null: there is no telling.
static UnseenSetup* UnseenSetupOf(const uint8_t* base, uint32_t context, uint32_t material)
{
    auto& setups = g_unseenSetups;
    const uint32_t state = UnseenWord(base, context), pass = std::min(UnseenWord(base, context + 24), UnseenSetup::PASSES - 1);
    const UnseenSetups::Key key{ UnseenWord(base, state + 20), UnseenWord(base, state + 28), material };
    if (key.vertexShader == 0 || material == 0)
        return nullptr;

    // As a frame ago, the one after the last.
    uint32_t index = setups.last < setups.list.size() ? setups.list[setups.last].after[pass] : UINT32_MAX;
    const auto is = [&key](const UnseenSetup& setup) { return setup.material == key.material && setup.shaders[0] == key.vertexShader && setup.shaders[1] == key.pixelShader; };
    bool added = false;
    if (index >= setups.list.size() || !is(setups.list[index]))
    {
        const auto found = setups.places.find(key);
        if (found != setups.places.end())
        {
            index = found->second;
        }
        else
        {
            if (setups.list.size() >= UnseenSetups::MOST)
                return nullptr; // (UnseenOpenWalk makes room.)
            index = uint32_t(setups.list.size());
            setups.places.emplace(key, index);
            auto& setup = setups.list.emplace_back();
            setup.shaders[0] = key.vertexShader;
            setup.shaders[1] = key.pixelShader;
            setup.material = material;
            std::fill(std::begin(setup.after), std::end(setup.after), UINT32_MAX);
            added = true;
        }
        if (setups.last < setups.list.size())
            setups.list[setups.last].after[pass] = index;
    }
    setups.last = index;
    UnseenSetup& setup = setups.list[index];

    const uint32_t textures = UnseenWord(base, material + 20);
    const uint32_t lists[UnseenSetup::LISTS] = { textures, textures != 0 ? UnseenWord(base, textures + 16) : 0, textures != 0 ? UnseenWord(base, textures + 20) : 0,
        UnseenWord(base, material + 32), UnseenWord(base, material + 36), UnseenWord(base, material + 48), UnseenWord(base, material + 52),
        UnseenWord(base, material + 64), UnseenWord(base, material + 68), base[material + 79] };
    const uint32_t epoch = unseen_walk::g_epoch.load(std::memory_order_acquire), frame = unseen_walk::g_frame;
    if (added || setup.epoch != epoch || memcmp(setup.lists, lists, sizeof(lists)) != 0 || (((frame + index) & (setup.known ? 63 : 7)) == 0 && setup.made != frame))
    {
        // (One that is not known may be by now: its texture has come.)
        memcpy(setup.lists, lists, sizeof(lists));
        setup.epoch = epoch;
        setup.made = frame;
        UnseenMakeSetup(base, setup);
        UnseenCount(g_unseenCounters.setupsMade);
    }
    else if (g_unseenModeNow == 2)
    {
        // The check: would it be the same if it were made now?
        static UnseenSetup s_again;
        s_again.shaders[0] = setup.shaders[0];
        s_again.shaders[1] = setup.shaders[1];
        s_again.material = material;
        UnseenMakeSetup(base, s_again);
        UnseenCount(g_unseenCounters.setupsChecked);
        if (s_again.known != setup.known || s_again.items != setup.items)
            UnseenCount(g_unseenCounters.setupsWrong);
    }
    return &setup;
}

// Some registers and slots of a set-up, set as the set-up does it: the last writer of each. Returns those that were set.
static UnseenMask UnseenPut(PPCContext& ctx, uint8_t* base, uint32_t context, const UnseenSetup& setup, UnseenMask which)
{
    const uint32_t state = UnseenWord(base, context), device = UnseenWord(base, state);
    UnseenMask done;
    for (size_t i = setup.items.size(); i-- != 0 && which.Any();)
    {
        const auto& item = setup.items[i];
        const bool texture = item.kind == UnseenSetup::TEXTURE;
        if (UnseenWord(base, item.place) != item.entry || UnseenWord(base, item.entry + (texture ? 44 : 0)) != item.name)
            continue; // (The material is another than when its bundle was met.)
        if (texture)
        {
            const uint64_t bit = 1ull << item.first;
            if ((which.slots & bit) == 0)
                continue;
            ctx.r3.u64 = state;
            ctx.r4.u64 = item.first;
            ctx.r5.u64 = item.entry;
            UnseenWatchPut(UnseenSetup::TEXTURE, item.first, true);
            sub_82E16A08(ctx, base);
            UnseenWatchPut(UnseenSetup::TEXTURE, item.first, false);
            which.slots &= ~bit;
            done.slots |= bit;
            UnseenCount(g_unseenCounters.putTextures);
            continue;
        }
        if (item.kind >= UnseenSetup::NUMBERS)
        {
            const uint32_t stage = item.kind - UnseenSetup::NUMBERS;
            for (uint32_t k = 0; k < item.count; k++)
            {
                const uint32_t index = item.first + k;
                const uint64_t bit = 1ull << (index + stage * 16);
                if ((which.numbers & bit) == 0)
                    continue;
                ctx.r3.u64 = device;
                ctx.r4.u64 = index;
                ctx.r5.u64 = UnseenWord(base, item.entry + 8) + k * 16;
                ctx.r6.u64 = 1;
                UnseenWatchPut(item.kind, index, true);
                if (stage == 0)
                    sub_82BDFD20(ctx, base);
                else
                    sub_82BDFD78(ctx, base);
                UnseenWatchPut(item.kind, index, false);
                which.numbers &= ~bit;
                done.numbers |= bit;
                UnseenCount(g_unseenCounters.putNumbers);
            }
            continue;
        }
        for (uint32_t k = 0; k < item.count; k++)
        {
            const uint32_t index = item.first + k;
            if (!which.Has(item.kind, index))
                continue;
            ctx.r3.u64 = device;
            ctx.r4.u64 = index;
            ctx.r5.u64 = UnseenWord(base, item.entry + 8) + k * 16;
            ctx.r6.u64 = 1;
            ctx.r7.u64 = (1ull << 63) >> (index >> 2);
            UnseenWatchPut(item.kind, index, true);
            if (item.kind == 0)
                sub_82BDFAA0(ctx, base);
            else
                sub_82BDFB80(ctx, base);
            UnseenWatchPut(item.kind, index, false);
            which.Clear(item.kind, index);
            done.Set(item.kind, index);
            UnseenCount(g_unseenCounters.putConstants);
        }
    }
    return done;
}

// Pending registers and slots get their value: each from the last of the set-ups left out that writes it.
static void UnseenPutPending(PPCContext& ctx, uint8_t* base, uint32_t context, UnseenMask which)
{
    auto& setups = g_unseenSetups;
    which = which.And(setups.pending);
    if (which.Any())
    {
        UnseenCount(g_unseenCounters.puts);
        setups.pending = setups.pending.Without(which);
        for (uint32_t i = setups.count; i-- != 0 && which.Any();)
        {
            const UnseenSetup& setup = setups.list[setups.steps[i]];
            if (const UnseenMask from = which.And(setup.writes); from.Any())
                which = which.Without(UnseenPut(ctx, base, context, setup, from));
        }
        if (which.Any())
            UnseenCount(g_unseenCounters.putsLost);
    }
    if (!setups.pending.Any())
        setups.count = 0;
}

// Before a bundle that the game would set up: `leave`, if nothing of it would be drawn. False: its set-up has to be run (and may be, now).
static bool UnseenBeforeSetup(PPCContext& ctx, uint8_t* base, uint32_t context, uint32_t bundle, bool leave)
{
    auto& setups = g_unseenSetups;
    if (!setups.open)
        return false;

    const UnseenSetup* const setup = UnseenSetupOf(base, context, UnseenWord(base, bundle + 16));
    const bool known = setup != nullptr && setup->known;
    if (leave && (!known || setups.count == UnseenSetups::STEPS))
    {
        UnseenCount(g_unseenCounters.setupsRun);
        UnseenCount(g_unseenCounters.setupsWhy[uint32_t(known ? UnseenWhy::STEPS : setup != nullptr ? setup->why : UnseenWhy::NO_SHADER)]);
        leave = false;
    }

    setups.bundle = bundle;
    setups.bundleLeft = leave;
    if (leave)
    {
        setups.bundleWrites = setup->writes;
        const uint32_t state = UnseenWord(base, context);
        for (uint32_t i = 0; i < 4; i++)
            setups.objects[i] = UnseenWord(base, state + 20 + i * 4);
        setups.steps[setups.count++] = uint32_t(setup - setups.list.data());
        setups.pending = setups.pending.Or(setup->writes);
        return true;
    }

    if (setups.pending.Any())
    {
        UnseenMask needed = setups.pending;
        if (known)
        {
            const ShaderCacheEntry* const entries[2] = { g_unseenShader != nullptr ? g_unseenShader->shaderCacheEntry : nullptr,
                g_unseenPixelShader != nullptr ? g_unseenPixelShader->shaderCacheEntry : nullptr };
            UnseenMask reads;
            const bool noPixelShader = g_unseenPixelShader == nullptr && UnseenWord(base, UnseenWord(base, context) + 28) == 0;
            for (uint32_t stage = 0; stage < 2; stage++)
                reads.SetFirst(stage, entries[stage] != nullptr ? entries[stage]->float4ConstantRegisters : stage == 1 && noPixelShader ? 0 : 256);
            reads.slots = (entries[0] != nullptr ? entries[0]->textureSlotsRead : 0xFFFF) | (entries[1] != nullptr ? entries[1]->textureSlotsRead : noPixelShader ? 0 : 0xFFFF);
            needed = needed.And(reads).Without(setup->writes);
        }
        if (needed.Any())
            UnseenPutPending(ctx, base, context, needed);
        if (known)
            setups.pending = setups.pending.Without(setup->writes);
        if (!setups.pending.Any())
            setups.count = 0;
    }
    return false;
}

static void UnseenOpenWalk()
{
    auto& setups = g_unseenSetups;
    if (setups.list.size() >= UnseenSetups::MOST)
    {
        setups.list.clear();
        setups.places.clear();
        setups.last = UINT32_MAX;
    }
    setups.open = true;
    g_unseenWalkNumber++;
    setups.count = 0;
    setups.pending = {};
    setups.bundle = setups.draw = setups.drawMesh = 0;
    setups.bundleLeft = false;
}

// The walk's end: see above. (Any light and light map still to be set comes before.)
static void UnseenEndWalk(PPCContext& ctx, uint8_t* base, uint32_t context, uint32_t flags, uint32_t kind, bool models)
{
    using namespace unseen_walk;
    auto& setups = g_unseenSetups;
    setups.open = false;

    UnseenPutPending(ctx, base, context, setups.bundleLeft ? setups.pending.Without(setups.bundleWrites) : setups.pending);

    // (On the guest's stack: up to +80 a callee may keep its arguments.)
    const uint64_t stack = ctx.r1.u64;
    const uint32_t frame = (uint32_t(stack) - 256) & ~0xFu, copy = frame + 96, list = copy + 48;
    const auto enter = [&]
    {
        PPC_STORE_U32(frame, uint32_t(stack));
        ctx.r1.u64 = (stack & ~0xFFFFFFFFull) | frame;
    };
    const auto leave = [&]
    {
        ctx.r1.u64 = stack;
        g_drawn = UNKNOWN;
    };

    if (setups.bundleLeft)
    {
        // The set-up of the last bundle alone: a copy of it with nothing to draw. A shader's bundles that are all on hidden layers set
        // their shaders, too: then this one's are others than those that are set.
        UnseenCount(g_unseenCounters.setupsLast);
        const uint32_t state = UnseenWord(base, context);
        uint32_t objects[4];
        for (uint32_t i = 0; i < 4; i++)
        {
            objects[i] = UnseenWord(base, state + 20 + i * 4);
            PPC_STORE_U32(state + 20 + i * 4, setups.objects[i]);
        }
        enter();
        ctx.r3.u64 = copy;
        ctx.r4.u64 = context;
        ctx.r5.u64 = flags;
        ctx.r6.u64 = kind;
        if (models)
        {
            memset(base + copy, 0, 48);
            PPC_STORE_U32(copy + 16, UnseenWord(base, setups.bundle + 16));
            UNSEEN_ORIGINAL(82E2C698)(ctx, base);
        }
        else
        {
            // (It does nothing without an entry: one, for which the answer is "not visible".)
            memcpy(base + copy, base + setups.bundle, 36);
            memcpy(base + list, base + UnseenWord(base, setups.bundle + 4), Entries::SIZE);
            PPC_STORE_U32(copy + 4, list);
            PPC_STORE_U32(copy + 8, list + Entries::SIZE);
            PPC_STORE_U16(list + 12, 1);
            g_entries.first = list;
            g_entries.bytes = Entries::SIZE;
            g_entries.check = g_entries.whole = false;
            g_entries.verdicts[0] = HIDDEN;
            UNSEEN_ORIGINAL(82E29020)(ctx, base);
            g_entries.bytes = 0;
        }
        leave();
        for (uint32_t i = 0; i < 4; i++)
            PPC_STORE_U32(state + 20 + i * 4, objects[i]);
    }

    if (setups.draw != 0)
    {
        UnseenCount(g_unseenCounters.drawsLast);
        g_drawn = UNKNOWN; // (The render thread finds it outside.)
        enter();
        ctx.r4.u64 = context;
        ctx.r5.u64 = flags;
        if (models)
        {
            memset(base + copy, 0, 48);
            PPC_STORE_U32(copy, UnseenWord(base, setups.drawMesh));
            PPC_STORE_U32(copy + 12, copy + 32);
            PPC_STORE_U32(copy + 16, copy + 48);
            PPC_STORE_U32(copy + 32, setups.draw);
            ctx.r3.u64 = copy;
            UNSEEN_ORIGINAL(82E2C1B8)(ctx, base);
        }
        else
        {
            ctx.r3.u64 = setups.draw;
            sub_82E28BE0(ctx, base);
        }
        leave();
    }

    setups.pending = {};
    setups.count = 0;
    setups.bundleLeft = false;
    setups.draw = 0;
}
