// Part of video.cpp. SwitchSkipUnseenInWalk: a mesh outside the view is left out where the game's thread meets it, before that thread sets a
// material, looks for lights, uploads constants and sends a draw that the render thread would only drop (draw_bounds.inl). Two walks of the
// game draw nearly everything with bounds that can be told (82E1F418 to 82E33000, Hedgehog::Mirage):
//
//   82E29328 a shader's terrain bundles -> 82E29020 a bundle: one material, entries of 24 bytes (an instance, a matrix, a mesh)
//            -> 82E26498 is the entry visible in this pass? -> 82E28BE0 draw it
//   82E2C9A8 a shader's model bundles -> 82E2C698 a bundle: one material, meshes -> 82E2C1B8 a mesh for each of its instances
//
// Here 82E29020 and 82E2C698 first look at all that they would draw. Nothing in the view: they are not run, and their material is not set
// either (as when the game finds a bundle's layers hidden). Else 82E26498 has the answers for the entries, and 82E2C1B8 gets the instances
// that are left. What such a draw leaves behind for the next one is told in "Lights" and "The light map" below, what a material does in
// unseen_setup.inl, with the end of a walk (82E294A8, 82E2CBB8); all else each draw and each bundle sets anew.
//
// The box of a mesh is the render thread's, made from the game's own vertices when it first tests the mesh (BoundsMeshOf), and handed over
// here. The matrices are those that the walk is about to upload; the camera is read from the device's constants. Whether the test holds for a
// vertex shader is draw_bounds.inl's list. What is not known, not listed or not yet there is drawn, and tested by the render thread as before.
// The game's D3D thread only, but for the hand-over of boxes.
unseen_walk::Entries unseen_walk::g_entries;
unseen_walk::Verdict unseen_walk::g_drawn = unseen_walk::UNKNOWN;
uint32_t unseen_walk::g_matrix = 0;
static const uint32_t* g_unseenRun = nullptr; // the check: the instances whose draws come next, one each

static const GuestShader* g_unseenShader = nullptr; // the vertex shader it set last

struct UnseenCounters
{
    std::atomic<uint64_t> bundles[2], bundlesUnseen[2], seen[2], unseen[2], unknown[2], hidden[2]; // terrain, models
    std::atomic<uint64_t> bundlesShader[2], bundlesRegister[2], bundlesCamera[2];                  // not looked at: another shader, other registers, counted draws
    std::atomic<uint64_t> bundlesSpared[2];                                                        // drawn as ever: see "Where looking pays"
    std::atomic<uint64_t> bundlesLayers, instanceLayers;                                           // terrain: on hidden layers, for the game too
    std::atomic<uint64_t> waiting, refused, matrix, pose, poseBusy, bones, boned;
    std::atomic<uint64_t> placed, guessed, looked, checkedAgain, epochs;                           // boxes taken to the world anew; the tables
    std::atomic<uint64_t> lights, lightsAgain, lightsTerrain, lightsStale, textures;                           // see "Lights", "The light map"
    std::atomic<uint64_t> setupsRun, setupsWhy[6] /* UnseenWhy */, setupsLast, drawsLast, puts, putConstants, putTextures, putNumbers, putsLost, setupsMade; // see unseen_setup.inl
    std::atomic<uint64_t> wrongConstants, checkedConstants, posesSame, posesMoved;                 // the check
    std::atomic<uint64_t> setupsChecked, setupsWrong;
    std::atomic<uint64_t> microseconds;
};
static UnseenCounters g_unseenCounters;
static uint64_t g_unseenNanoseconds = 0;
// g_unseenMode, taken over between two frames: the walk's hooks go by one answer.
static uint32_t g_unseenModeNow = 0;
static bool g_unseenCounts = false, g_unseenTimer = false; // SwitchCountUnseenInWalk, SwitchTimeUnseenInWalk
static bool g_unseenCamera = false;                        // see UnseenCounted
static bool g_unseenSpares = false;                        // SwitchSpareUnseenLooks
// SwitchSkipUnseenWalkJudge, for the report: verdicts, and those for the look, since the last one; the last trial's times.
static std::atomic<uint32_t> g_walkVerdicts{ 0 }, g_walkVerdictsOn{ 0 };
static std::atomic<float> g_walkJudgedOn{ 0.0f }, g_walkJudgedOff{ 0.0f };

// ---- The boxes, from the render thread.
struct UnseenBoxes
{
    std::shared_ptr<const draw_bounds::Part[]> parts;
    uint32_t count = 0; // none: refused
};
static std::mutex g_unseenBoxesMutex;
static ankerl::unordered_dense::map<BoundsKey, UnseenBoxes, BoundsKeyHash> g_unseenBoxes;
static constexpr size_t UNSEEN_BOXES = 0x8000;

// Render thread: a mesh's boxes, or that it has none, once.
static void UnseenHandOver(const BoundsKey& key, BoundsMesh& mesh)
{
    static uint8_t s_generation = 1;
    if (mesh.handed == s_generation || !g_scene.skipUnseenWalk)
        return;

    UnseenBoxes boxes;
    boxes.count = mesh.count;
    if (mesh.count != 0)
    {
        auto parts = std::make_shared<draw_bounds::Part[]>(mesh.count);
        std::copy(mesh.Parts(), mesh.Parts() + mesh.count, parts.get());
        boxes.parts = std::move(parts);
    }

    std::lock_guard lock(g_unseenBoxesMutex);
    if (g_unseenBoxes.size() >= UNSEEN_BOXES)
    {
        // (The game's thread keeps those that it uses.)
        g_unseenBoxes.clear();
        s_generation = s_generation == 255 ? 1 : s_generation + 1;
    }
    g_unseenBoxes.insert_or_assign(key, std::move(boxes));
    mesh.handed = s_generation;
}

// ---- What the walk draws: a mesh with a matrix, or with an instance and its pose.
struct UnseenKey
{
    uint32_t mesh, placed, groups; // guest addresses: the mesh, its matrix, an entry's light groups (UNSEEN_BONED: with the bones of its instance)

    bool operator==(const UnseenKey&) const = default;
};
static constexpr uint32_t UNSEEN_BONED = 1;
static constexpr uint32_t UNSEEN_IDENTITY = 0x833971A0; // the matrix of an instance whose bones are in the world already (82E2C1B8)

struct UnseenKeyHash
{
    using is_avalanching = void;
    uint64_t operator()(const UnseenKey& key) const { return XXH3_64bits(&key, sizeof(key)); }
};

struct alignas(64) UnseenMesh
{
    static constexpr uint32_t PASSES = 6, WORDS = 10;
    enum State : uint8_t
    {
        WAITING, // for its box
        REFUSED,
        READY
    };

    // A line: what a look needs: the box's centre and sizes in the world, and its half axes as the matrix finds them.
    UnseenKey key;
    uint32_t epoch;
    float centre[3], extent[3], size[3];
    uint32_t retry; // WAITING: the frame of the next question
    uint16_t count;
    State state;
    uint8_t tries;
    uint32_t boxed; // with bones: the frame that the box in the world is of

    // A line: the matrix that the box was taken to the world with.
    uint8_t matrix[64];

    // A line: the entry that was looked at after this one, by the pass; the mesh as the game has it (CMeshData from its index count on).
    uint32_t after[PASSES];
    uint32_t words[WORDS];

    // The box or boxes of the mesh itself.
    std::shared_ptr<const draw_bounds::Part[]> parts;
    draw_bounds::Box box; // without bones: round all index ranges that the entry can draw
};
static_assert(offsetof(UnseenMesh, matrix) == 64 && offsetof(UnseenMesh, after) == 128 && offsetof(UnseenMesh, parts) == 192);

static constexpr uint32_t UNSEEN_MESHES = 0x4000;
static constexpr uint32_t MESH_WORDS = 0xC; // CMeshData: indices, vertices, stride, bones, their list, vertex offset, first index, index and vertex buffer, declaration

struct UnseenWalk
{
    std::unique_ptr<UnseenMesh[]> meshes;
    ankerl::unordered_dense::map<UnseenKey, uint32_t, UnseenKeyHash> places;
    uint32_t count = 0, last = UINT32_MAX, pass = 0, epoch = 0;

    // The camera the planes are made for: the device's first eight registers, and its viewport's size.
    uint8_t camera[8 * 16]{};
    uint32_t viewport[2]{};
    bool known = false;
    draw_bounds::Planes planes, shifted;

    const GuestShader* shader = nullptr;
    const ShaderCacheEntry* shaderEntry = nullptr;
    const BoundsShader* listed = nullptr;

    uint32_t lights = 0;                      // models: the instance whose lights a draw that was left out would have set last
    uint32_t slots[unseen_walk::LIGHTS]{};    // models: each light's last setter (the light itself) among the draws left out since the last one made
    uint32_t litEntry = 0;                    // terrain: the entry left out that would have set them last in this walk
    uint32_t texture = 0;                     // terrain: the light map that one left out would have set last in this walk, if it is not the one set

    // The instances of the model bundle in hand, one after the other.
    static constexpr uint32_t MOST = 1024;
    unseen_walk::Verdict instances[MOST];
    uint32_t cursor = UINT32_MAX, bundle = 0;
    bool models = false, whole = false; // the second: nothing of the bundle would be drawn (the check)
};
static UnseenWalk g_unseenWalk;


static uint32_t UnseenWord(const uint8_t* base, uint32_t address)
{
    uint32_t word;
    memcpy(&word, base + address, sizeof(word));
    return __builtin_bswap32(word);
}

static void UnseenCount(std::atomic<uint64_t>& counter, uint64_t value = 1)
{
    if (g_unseenCounts)
        AddGameThreadCount(counter, value);
}

// What was left out before the render thread, in all: for the report, whatever else is counted (SwitchDeko3DGpuPhases goes by the draws of a frame).
static uint64_t g_unseenLeft = 0;                    // the game's thread's
static std::atomic<uint64_t> g_unseenLeftReported{ 0 }; // up to its last Present

// The entry's boxes, from the render thread's; false while there is none.
static bool UnseenTakeBoxes(const uint8_t* base, UnseenMesh& mesh, bool bones)
{
    using State = UnseenMesh::State;
    const auto word = [&mesh](uint32_t index) { return __builtin_bswap32(mesh.words[index]); };
    const uint32_t stride = word(2), boneCount = word(3), vertexOffset = word(5), firstIndex = word(6);
    const uint32_t indexAddress = word(7), vertexAddress = word(8), declarationAddress = word(9);
    const bool terrain = mesh.key.groups != UNSEEN_BONED && !g_unseenWalk.models;

    mesh.state = State::REFUSED;
    if (indexAddress == 0 || vertexAddress == 0 || declarationAddress == 0)
        return false;

    const auto* const vertexBuffer = static_cast<const GuestBuffer*>(g_memory.Translate(vertexAddress));
    const auto* const declaration = static_cast<const GuestVertexDeclaration*>(g_memory.Translate(declarationAddress));
    if (declaration->indexVertexStream != 0 || !LeanBufferSettled(vertexBuffer))
        return false;

    BoundsKey key{};
    key.declaration = declaration;
    key.vertices = vertexBuffer->serial;
    key.offset = terrain ? vertexOffset : 0; // (82E28BE0 and 82E2C1B8 say so)
    key.stride = stride;
    key.bones = bones;
    key.strip = 1;

    draw_bounds::V4 least{}, most{};
    std::shared_ptr<const draw_bounds::Part[]> parts;
    uint32_t count = 0;
    bool waits = false;
    const auto add = [&](uint32_t address, uint32_t start, uint32_t indices)
    {
        const auto* const indexBuffer = static_cast<const GuestBuffer*>(g_memory.Translate(address));
        if (address == 0 || indices < 3 || !LeanBufferSettled(indexBuffer))
            return false;
        key.indices = indexBuffer->serial;
        key.startIndex = start;
        key.indexCount = indices;

        const auto found = g_unseenBoxes.find(key);
        if (found == g_unseenBoxes.end())
        {
            waits = true;
            return false;
        }
        if (found->second.count == 0)
            return false;

        parts = found->second.parts;
        const draw_bounds::Box& box = parts[0].box;
        const draw_bounds::V4 centre = { box.centre[0], box.centre[1], box.centre[2], 0.0f }, extent = { box.extent[0], box.extent[1], box.extent[2], 0.0f };
        least = count == 0 ? extent - centre : draw_bounds::Max(least, extent - centre);
        most = count == 0 ? centre + extent : draw_bounds::Max(most, centre + extent);
        count = bones ? found->second.count : 1;
        return true;
    };

    UnseenCount(g_unseenCounters.looked);
    bool all = true;
    {
        std::lock_guard lock(g_unseenBoxesMutex);
        if (const uint32_t groups = mesh.key.groups; groups <= UNSEEN_BONED)
        {
            all = add(indexAddress, terrain ? firstIndex : 0, word(0));
        }
        else
        {
            // An entry with light groups: an index buffer each (82E28BE0).
            const uint32_t first = UnseenWord(base, groups + 16), last = UnseenWord(base, groups + 20);
            const uint32_t pieces = first != 0 ? (last - first) / 8 : 0;
            all = pieces != 0 && pieces <= 64;
            for (uint32_t i = 0; all && i < pieces; i++)
            {
                const uint32_t piece = UnseenWord(base, first + i * 8);
                all = add(UnseenWord(base, piece + 28), 0, UnseenWord(base, piece + 24));
            }
        }
    }
    if (!all)
    {
        if (waits)
        {
            mesh.state = State::WAITING;
            mesh.retry = unseen_walk::g_frame + (1u << std::min<uint32_t>(mesh.tries++, 6));
        }
        return false;
    }

    if (bones)
    {
        // A bone the instance does not upload has another mesh's matrix.
        for (uint32_t i = 0; i < count; i++)
        {
            if (parts[i].bone >= boneCount)
                return false;
        }
        mesh.parts = std::move(parts);
    }
    else
    {
        const draw_bounds::V4 centre = (most - least) * 0.5f, extent = (most + least) * 0.5f;
        for (uint32_t k = 0; k < 3; k++)
        {
            // (A little more than the two roundings of each can take away.)
            mesh.box.centre[k] = centre[k];
            mesh.box.extent[k] = extent[k] + (std::fabs(centre[k]) + extent[k]) * 0x1p-22f;
        }
        mesh.parts.reset();
    }
    mesh.count = uint16_t(count);
    mesh.state = State::READY;
    return true;
}

// The entry for what is drawn next: the one after the last, if the walk goes as it did a frame ago. The one after it is on its way to the
// cache by now, with its matrix and its mesh.
static UnseenMesh& UnseenFind(uint8_t* base, const UnseenKey& key)
{
    auto& walk = g_unseenWalk;
    uint32_t index = walk.last < walk.count ? walk.meshes[walk.last].after[walk.pass] : UINT32_MAX;
    if (index >= walk.count || !(walk.meshes[index].key == key))
    {
        if (walk.count >= UNSEEN_MESHES)
        {
            walk.places.clear();
            for (uint32_t i = 0; i < walk.count; i++)
                walk.meshes[i].parts.reset();
            walk.count = 0;
            walk.last = UINT32_MAX;
        }
        const auto [found, added] = walk.places.try_emplace(key, walk.count);
        index = found->second;
        if (added)
        {
            auto& mesh = walk.meshes[walk.count++];
            mesh.key = key;
            mesh.epoch = 0;
            mesh.count = 0;
            mesh.state = UnseenMesh::WAITING;
            mesh.tries = 0;
            mesh.retry = 0;
            std::fill(std::begin(mesh.after), std::end(mesh.after), UINT32_MAX);
        }
        if (walk.last < walk.count)
            walk.meshes[walk.last].after[walk.pass] = index;
    }
    else
    {
        UnseenCount(g_unseenCounters.guessed);
    }
    walk.last = index;

    UnseenMesh& mesh = walk.meshes[index];
    if (const uint32_t next = mesh.after[walk.pass]; next < walk.count)
    {
        const UnseenMesh& ahead = walk.meshes[next];
        __builtin_prefetch(base + ahead.key.placed);
        __builtin_prefetch(base + ahead.key.placed + 80); // (Terrain: its light map.)
        __builtin_prefetch(base + ahead.key.mesh + MESH_WORDS);
        if (const uint32_t after = ahead.after[walk.pass]; after < walk.count)
        {
            const uint8_t* const line = reinterpret_cast<const uint8_t*>(&walk.meshes[after]);
            __builtin_prefetch(line);
            __builtin_prefetch(line + 64);
            __builtin_prefetch(line + 128);
        }
    }
    return mesh;
}

// An instance's bones in the constants, as 82E18118 is about to put them there.
struct UnseenBones
{
    uint32_t palette = 0; // matrices of 64 bytes
};

static bool UnseenSame(const uint8_t* a, const uint8_t* b, size_t bytes)
{
    uint64_t different = 0;
    for (size_t at = 0; at < bytes; at += 8)
    {
        uint64_t x, y;
        memcpy(&x, a + at, 8);
        memcpy(&y, b + at, 8);
        different |= x ^ y;
    }
    return different == 0;
}

static unseen_walk::Verdict UnseenLook(uint8_t* base, const UnseenKey& key, uint32_t matrixAddress, const UnseenBones* bones)
{
    auto& walk = g_unseenWalk;
    UnseenMesh& mesh = UnseenFind(base, key);

    // Whether it still is what the box was made of.
    const uint8_t* const words = base + key.mesh + MESH_WORDS;
    if (mesh.epoch != walk.epoch || !UnseenSame(reinterpret_cast<const uint8_t*>(mesh.words), words, sizeof(mesh.words)) ||
        (mesh.state == UnseenMesh::WAITING && int32_t(unseen_walk::g_frame - mesh.retry) >= 0))
    {
        UnseenCount(g_unseenCounters.checkedAgain);
        if (mesh.epoch != walk.epoch)
            mesh.tries = 0;
        mesh.epoch = walk.epoch;
        memcpy(mesh.words, words, sizeof(mesh.words));
        memset(mesh.matrix, 0xFF, sizeof(mesh.matrix)); // (No matrix: not-a-numbers.)
        mesh.boxed = unseen_walk::g_frame - 1;
        UnseenTakeBoxes(base, mesh, bones != nullptr);
    }
    if (mesh.state != UnseenMesh::READY)
    {
        UnseenCount(mesh.state == UnseenMesh::WAITING ? g_unseenCounters.waiting : g_unseenCounters.refused);
        return unseen_walk::UNKNOWN;
    }

    const uint8_t* const matrix = base + matrixAddress;
    draw_bounds::V4 centre, extent, size;
    const auto keep = [&](const draw_bounds::Placing& placing, const draw_bounds::WorldBox& own)
    {
        const draw_bounds::WorldBox box = placing.Of(own);
        centre = box.centre;
        extent = own.extent;
        size = box.size;
        bool same = true;
        for (uint32_t k = 0; k < 3; k++)
        {
            same &= mesh.centre[k] == centre[k] && mesh.extent[k] == extent[k] && mesh.size[k] == size[k];
            mesh.centre[k] = centre[k];
            mesh.extent[k] = extent[k];
            mesh.size[k] = size[k];
        }
        return same;
    };
    // With bones: poses and places are made before the frame is drawn, and a mesh is drawn in up to four of its passes. (The check looks again.)
    const bool again = bones != nullptr && mesh.boxed == unseen_walk::g_frame;
    if (bones == nullptr ? UnseenSame(mesh.matrix, matrix, sizeof(mesh.matrix)) : again && g_unseenModeNow != 2)
    {
        memcpy(&centre, mesh.centre, sizeof(centre)); // (Lane 3 is the next number's: not looked at.)
        memcpy(&extent, mesh.extent, sizeof(extent));
        size = draw_bounds::V4{ mesh.size[0], mesh.size[1], mesh.size[2], 0.0f };
    }
    else
    {
        const auto placing = draw_bounds::Placing::FromGuest(matrix);
        if (!placing.Affine())
        {
            UnseenCount(g_unseenCounters.matrix);
            return unseen_walk::UNKNOWN;
        }
        if (bones == nullptr)
        {
            UnseenCount(g_unseenCounters.placed);
            const auto& box = mesh.box;
            const draw_bounds::V4 c = { box.centre[0], box.centre[1], box.centre[2], 0.0f }, e = { box.extent[0], box.extent[1], box.extent[2], 0.0f };
            memcpy(mesh.matrix, matrix, sizeof(mesh.matrix));
            keep(placing, { c, e, draw_bounds::Abs(c) + e });
        }
        else
        {
            UnseenCount(g_unseenCounters.boned);
            const uint8_t* const list = base + __builtin_bswap32(mesh.words[4]);
            draw_bounds::BoxUnion whole;
            for (uint32_t i = 0; i < mesh.count; i++)
            {
                const draw_bounds::Part& part = mesh.parts[i];
                const auto bone = draw_bounds::Placing::FromGuest(base + bones->palette + uint32_t(list[part.bone]) * 64);
                whole.Add(bone.Of(part.box.centre, part.box.extent), part.moves);
            }
            if (!whole.any)
                return unseen_walk::UNKNOWN;
            const bool same = keep(placing, whole.Whole());
            if (again)
                UnseenCount(same ? g_unseenCounters.posesSame : g_unseenCounters.posesMoved);
            mesh.boxed = unseen_walk::g_frame;
        }
    }

    const auto place = walk.planes.Of(centre);
    if (place.Inside())
        return unseen_walk::SEEN;
    draw_bounds::V4 axis[3];
    draw_bounds::Placing::FromGuest(matrix).Axes(extent, axis);

    // The vertex shaders move x and y by up to a half pixel of w, for the size of the target that the render thread draws into: the box is
    // outside for that shift and for none, so for all between.
    const uint32_t outside = walk.planes.Outside(place, axis, size);
    return outside != 0 && (outside & walk.shifted.Outside(walk.shifted.Of(centre), axis, size)) != 0 ? unseen_walk::UNSEEN : unseen_walk::SEEN;
}

// SwitchFsr3 takes the camera that most of the scene's draws have (NoteTemporalDraw), those outside the view with them: in a pass of the scene's
// size they are left to the render thread then, which counts a draw before it leaves it out.
static bool UnseenCounted(float width, float height)
{
    return g_unseenCamera && width == float(Video::SceneWidth()) && height == float(Video::SceneHeight());
}

// Before a bundle is looked at: whether its draws can be told, and the camera.
static bool UnseenBegin(const uint8_t* base, uint32_t context, uint32_t kind)
{
    auto& walk = g_unseenWalk;
    if (g_unseenShader != walk.shader || (g_unseenShader != nullptr && g_unseenShader->shaderCacheEntry != walk.shaderEntry))
    {
        walk.shader = g_unseenShader;
        walk.shaderEntry = g_unseenShader != nullptr ? g_unseenShader->shaderCacheEntry : nullptr;
        const uint64_t hash = walk.shaderEntry != nullptr ? walk.shaderEntry->hash : 0;
        const auto found = std::lower_bound(std::begin(BOUNDS_SHADERS), std::end(BOUNDS_SHADERS), hash, [](const BoundsShader& a, uint64_t b) { return a.hash < b; });
        walk.listed = found != std::end(BOUNDS_SHADERS) && found->hash == hash ? found : nullptr;
    }
    if (walk.listed == nullptr)
    {
        UnseenCount(g_unseenCounters.bundlesShader[kind]);
        return false;
    }

    // The register of the world matrix for this shader (82E17AF0): the listed ones read c8.
    const uint32_t renderer = UnseenWord(base, context + 4);
    const uint32_t deviceAddress = UnseenWord(base, UnseenWord(base, context));
    if (renderer == 0 || deviceAddress == 0 || base[renderer + 228] != 8)
    {
        UnseenCount(g_unseenCounters.bundlesRegister[kind]);
        return false;
    }

    if (walk.meshes == nullptr)
        walk.meshes = std::make_unique<UnseenMesh[]>(UNSEEN_MESHES);
    walk.pass = std::min(UnseenWord(base, context + 24), UnseenMesh::PASSES - 1);
    if (const uint32_t epoch = unseen_walk::g_epoch.load(std::memory_order_acquire); epoch != walk.epoch)
    {
        walk.epoch = epoch;
        UnseenCount(g_unseenCounters.epochs);
    }

    const auto* const device = reinterpret_cast<const GuestDevice*>(base + deviceAddress);
    const uint8_t* const camera = reinterpret_cast<const uint8_t*>(device->vertexShaderFloatConstants);
    const float width = device->viewport.width, height = device->viewport.height;
    if (UnseenCounted(width, height))
    {
        UnseenCount(g_unseenCounters.bundlesCamera[kind]);
        return false;
    }
    const uint32_t viewport[2] = { std::bit_cast<uint32_t>(width), std::bit_cast<uint32_t>(height) };
    if (!walk.known || !UnseenSame(walk.camera, camera, sizeof(walk.camera)) || memcmp(walk.viewport, viewport, sizeof(viewport)) != 0)
    {
        if (!(width >= 16.0f && height >= 16.0f))
        {
            UnseenCount(g_unseenCounters.bundlesRegister[kind]);
            return false;
        }
        memcpy(walk.camera, camera, sizeof(walk.camera));
        memcpy(walk.viewport, viewport, sizeof(viewport));
        float constants[8 * 4];
        for (uint32_t i = 0; i < 8; i++)
        {
            const draw_bounds::V4 row = draw_bounds::LoadSwapped(walk.camera + i * 16);
            memcpy(constants + i * 4, &row, sizeof(row));
        }
        // (1 / the target's width; four times that of the viewport's, for a target that the render thread makes smaller.)
        walk.planes = draw_bounds::Planes(draw_bounds::View(constants, 0.0f, 0.0f));
        walk.shifted = draw_bounds::Planes(draw_bounds::View(constants, 4.0f / width, -4.0f / height));
        walk.known = true;
    }
    return true;
}

// The check, before a draw that was looked at: the constants are those the look took for granted.
static void UnseenBeforeDraw(const GuestDevice* device)
{
    if (g_unseenModeNow != 2 || (unseen_walk::g_drawn != unseen_walk::SEEN && unseen_walk::g_drawn != unseen_walk::UNSEEN))
        return;

    const auto* const base = static_cast<const uint8_t*>(g_memory.Translate(0));
    uint32_t matrix = unseen_walk::g_matrix;
    if (g_unseenRun != nullptr)
    {
        const uint32_t instance = *g_unseenRun++;
        matrix = UnseenWord(base, instance + 364) != 0 ? UNSEEN_IDENTITY : instance + 16;
    }
    const uint8_t* const constants = reinterpret_cast<const uint8_t*>(device->vertexShaderFloatConstants);
    const bool same = UnseenSame(constants, g_unseenWalk.camera, sizeof(g_unseenWalk.camera)) &&
        (matrix == 0 || UnseenSame(constants + 8 * 16, base + matrix, 64));
    UnseenCount(g_unseenCounters.checkedConstants);
    if (!same)
        UnseenCount(g_unseenCounters.wrongConstants);
}

// ---- Lights: four, in the pixel shaders' constants, with a byte each in the renderer (+266) that says "off". 82E198A0 sets one and clears its
// byte; 82E17DE0 blackens one, and is only called where the byte is clear. What is drawn with lights says something about all four (82E1C3D8,
// 82E28BE0; without local lights in the scene, flag 32, the terrain leaves the fourth alone): it sets its own and puts the others off. So of
// several draws only the last counts, whatever their shaders: the registers (+258, two bytes each) are bound with the renderer (82E18BA8), for a
// whole pass. But a model's instance WITHOUT lights says nothing (82E1C3D8 returns): it is lit by those of the draw before, whatever that was, and
// so is everything after the walk. Hence, for the draws that are left out here:
// - Models: the last instance with lights has them set after all, before the next one without is drawn, or at the bundle's end. A light that is put
//   off keeps its position and range. No shader makes anything of a black light, but they are kept as the game has them: whoever set each light
//   last among those left out is remembered, and does so once more before a draw that does not set it itself (that puts it off, as in the game).
// - Terrain: where all are off and the entries have none, they do nothing. Else the last entry of the whole walk is drawn after all if it was left
//   out (82E294A8); to look for its lights is most of the work of drawing it. Positions of lights that are off are not looked after here: by night
//   about a hundred draws a frame find another there, of a light that is black either way (the check counts them for themselves).
// - An "off" light that is not black (the renderer has just been bound, and a pass before left it lit) stays so until a draw sets that light and
//   another puts it off: then each draw counts. For models the light's last setter is enough; no terrain is left out.
using unseen_walk::LIGHTS, unseen_walk::LIGHTS_OFF, unseen_walk::LIGHT_REGISTERS;
static constexpr uint32_t LIGHT_BLACK = 0x83397230;

static bool UnseenHasLights(const uint8_t* base, uint32_t instance) { return UnseenWord(base, instance + 336) != UnseenWord(base, instance + 340); }

static bool UnseenLightsBlack(const uint8_t* base, uint32_t context)
{
    const uint8_t* const renderer = base + UnseenWord(base, context + 4);
    const auto* const device = reinterpret_cast<const GuestDevice*>(base + UnseenWord(base, UnseenWord(base, context)));
    for (uint32_t i = 0; i < LIGHTS; i++)
    {
        const uint32_t index = renderer[LIGHT_REGISTERS + i * 2];
        if (renderer[LIGHTS_OFF + i] != 0 && index != 0xFF && (index >= 224 || !UnseenSame(reinterpret_cast<const uint8_t*>(device->pixelShaderFloatConstants + index * 4), base + LIGHT_BLACK, 16)))
            return false;
    }
    return true;
}

// As many of an instance's lights as 82E1C3D8 sets.
static uint32_t UnseenLightCount(const uint8_t* base, uint32_t instance)
{
    return std::min((UnseenWord(base, instance + 340) - UnseenWord(base, instance + 336)) / 8, LIGHTS);
}

// An instance with lights is left out.
static void UnseenLeaveLights(const uint8_t* base, uint32_t instance)
{
    auto& walk = g_unseenWalk;
    walk.lights = instance;
    for (uint32_t i = 0, own = UnseenLightCount(base, instance), first = UnseenWord(base, instance + 336); i < own; i++)
        walk.slots[i] = UnseenWord(base, first + i * 8);
}

// Before a draw that sets the first `own` lights and puts the others off: those as the draws left out would have left them.
static void UnseenRepeatLights(PPCContext& ctx, uint8_t* base, uint32_t context, uint32_t own)
{
    auto& walk = g_unseenWalk;
    walk.lights = 0;
    for (uint32_t i = 0; i < LIGHTS; i++)
    {
        const uint32_t light = std::exchange(walk.slots[i], 0);
        if (light == 0 || i < own)
            continue;
        UnseenCount(g_unseenCounters.lightsAgain);
        ctx.r3.u64 = UnseenWord(base, context + 4);
        ctx.r4.u64 = i;
        ctx.r5.u64 = light;
        sub_82E198A0(ctx, base);
    }
}

static void UnseenDrawLights(PPCContext& ctx, uint8_t* base, uint32_t context, uint32_t instance)
{
    const uint32_t own = UnseenLightCount(base, instance);
    UnseenWatchLights(base + UnseenWord(base, context + 4), own, false, true);
    UnseenRepeatLights(ctx, base, context, own);
    UnseenWatchLights(base + UnseenWord(base, context + 4), own, false, false);
}

// All four as the draws left out would have left them.
static void UnseenSetLights(PPCContext& ctx, uint8_t* base, uint32_t context)
{
    UnseenCount(g_unseenCounters.lights);
    const uint32_t instance = g_unseenWalk.lights;
    UnseenWatchLights(base + UnseenWord(base, context + 4), 0, true, true);
    UnseenRepeatLights(ctx, base, context, UnseenLightCount(base, instance));
    ctx.r3.u64 = instance;
    ctx.r4.u64 = UnseenWord(base, context + 4);
    sub_82E1C3D8(ctx, base);
    UnseenWatchLights(base + UnseenWord(base, context + 4), 0, true, false);
}

// Whether the entries of a terrain bundle that is drawn with lights do nothing to them: none in the scene, all off, and none of their own.
// (The fourth is not theirs then.)
static bool UnseenDark(const uint8_t* base, uint32_t context, uint32_t flagBits, uint32_t first, uint32_t bytes)
{
    using namespace unseen_walk;
    const uint8_t* const off = base + UnseenWord(base, context + 4) + LIGHTS_OFF;
    if ((flagBits & 32) == 0 || off[0] == 0 || off[1] == 0 || off[2] == 0)
        return false;
    for (uint32_t at = 0; at < bytes; at += Entries::SIZE)
    {
        const uint32_t groups = UnseenWord(base, first + at + 20);
        if (g_entries.verdicts[at / Entries::SIZE] == HIDDEN || groups == 0)
            continue;
        for (uint32_t piece = UnseenWord(base, groups + 16), last = UnseenWord(base, groups + 20); piece != last; piece += 8)
        {
            if (UnseenWord(base, UnseenWord(base, piece) + 12) != 0)
                return false;
        }
    }
    return true;
}

// The entries of a terrain bundle in the game's order: an instance's, as many as the first of them says, if its layer is shown (asked once, and
// only if it matters).
template<typename T>
static void UnseenEachEntry(PPCContext& ctx, uint8_t* base, uint32_t first, uint32_t bytes, T&& each)
{
    using unseen_walk::Entries;
    for (uint32_t at = 0; at < bytes;)
    {
        const uint32_t instance = UnseenWord(base, first + at);
        int32_t answer = -1;
        const auto shown = [&]
        {
            if (answer < 0)
            {
                ctx.r3.u64 = instance;
                ctx.r4.u64 = 0;
                sub_82E26688(ctx, base);
                answer = (ctx.r3.u32 & 0xFF) != 0;
            }
            return answer != 0;
        };
        const uint32_t entries = std::max<uint32_t>(UnseenWord(base, first + at + 12) >> 16, 1);
        for (uint32_t i = 0; i < entries && at < bytes; i++, at += Entries::SIZE)
            each(first + at, unseen_walk::g_entries.verdicts[at / Entries::SIZE], shown);
    }
}

// After the looks at a terrain bundle that is drawn with lights: which entry would have set them last, if it is one that is left out.
static void UnseenTerrainLights(PPCContext& ctx, uint8_t* base, uint32_t first, uint32_t bytes)
{
    using namespace unseen_walk;
    UnseenEachEntry(ctx, base, first, bytes, [&](uint32_t entry, Verdict verdict, const auto& shown)
    {
        const uint32_t groups = UnseenWord(base, entry + 20);
        if (verdict == HIDDEN || (groups != 0 && UnseenWord(base, groups + 16) == UnseenWord(base, groups + 20)) || !shown())
            return; // (Not drawn.)
        g_unseenWalk.litEntry = verdict == UNSEEN ? entry : 0;
    });
}

static void UnseenLeaveNone(uint32_t bytes, uint32_t (&counts)[4])
{
    using namespace unseen_walk;
    for (uint32_t i = 0; i < bytes / Entries::SIZE; i++)
        g_entries.verdicts[i] = g_entries.verdicts[i] == UNSEEN ? UNKNOWN : g_entries.verdicts[i];
    counts[UNKNOWN] += std::exchange(counts[UNSEEN], 0);
}

// ---- The light map, texture 10: 82E28BE0 sets an entry's (+80 of what holds its matrix) if it is another than the last (flags +4). An entry
// without one is drawn with what is there, and so is everything after the walk: the last of those left out is then set after all.
static void UnseenSetTexture(PPCContext& ctx, uint8_t* base, uint32_t context, uint32_t flags)
{
    const uint32_t texture = std::exchange(g_unseenWalk.texture, 0);
    if (texture == 0 || UnseenWord(base, flags + 4) == texture)
        return;
    UnseenCount(g_unseenCounters.textures);
    ctx.r3.u64 = UnseenWord(base, UnseenWord(base, context));
    ctx.r4.u64 = 10;
    ctx.r5.u64 = texture;
    ctx.r6.u64 = 0x200000;
    sub_82BE9818(ctx, base);
    PPC_STORE_U32(flags + 4, texture);
}

static void UnseenTerrainTexture(PPCContext& ctx, uint8_t* base, uint32_t context, uint32_t flags, uint32_t first, uint32_t bytes, uint32_t (&counts)[4])
{
    using namespace unseen_walk;
    const auto textureOf = [base](uint32_t entry) { return UnseenWord(base, UnseenWord(base, UnseenWord(base, entry + 8) + 36) + 80); };
    for (uint32_t at = 0; at < bytes; at += Entries::SIZE)
    {
        const Verdict verdict = g_entries.verdicts[at / Entries::SIZE];
        if ((verdict == SEEN || verdict == UNKNOWN) && textureOf(first + at) == 0)
        {
            UnseenSetTexture(ctx, base, context, flags);
            UnseenLeaveNone(bytes, counts);
            return;
        }
    }

    auto& left = g_unseenWalk.texture;
    uint32_t set = UnseenWord(base, flags + 4); // when the entry's turn comes
    UnseenEachEntry(ctx, base, first, bytes, [&](uint32_t entry, Verdict verdict, const auto& shown)
    {
        const uint32_t texture = verdict != HIDDEN ? textureOf(entry) : 0;
        if (texture == 0 || texture == (left != 0 ? left : set) && (verdict == UNSEEN || left == 0) || !shown())
            return; // (Nothing changes.)
        if (verdict != UNSEEN)
            set = texture;
        left = texture != set ? texture : 0;
    });
}

// ---- Where looking pays (SwitchSpareUnseenLooks). A look costs about a third of what a draw that is left out saves, and an entry that the game
// hides is met twice more because of it. So a bundle of which less than a third was left out is given to the game as it is for some frames: what
// it draws is "not looked at", as with a vertex shader that is not known, and the render thread tests it. That is right for any bundle at any
// time, so nothing hangs on the key below: two bundles that share one only rest when they need not.
struct UnseenRest
{
    uint32_t key = 0, until = 0; // the frame that it is looked at again
};
static constexpr uint32_t UNSEEN_RESTS = 0x1000;
static UnseenRest g_unseenRests[UNSEEN_RESTS];
static uint32_t g_unseenWalkNumber = 0; // in the frame: the passes, two shadow maps among them, see a bundle from different sides

// 0: never. `mesh`, `placed`: of its first draw.
static uint32_t UnseenRestKey(const uint8_t* base, uint32_t bundle, uint32_t mesh, uint32_t placed, uint32_t bytes)
{
    if (!g_unseenSpares)
        return 0;
    const uint32_t words[5] = { g_unseenWalkNumber, UnseenWord(base, bundle + 16), mesh, placed, bytes };
    return uint32_t(XXH3_64bits(words, sizeof(words))) | 1;
}

static bool UnseenRests(uint32_t key, uint32_t kind)
{
    if (key == 0)
        return false;
    const UnseenRest& rest = g_unseenRests[key >> 20];
    if (rest.key != key || int32_t(rest.until - unseen_walk::g_frame) <= 0)
        return false;
    UnseenCount(g_unseenCounters.bundlesSpared[kind]);
    return true;
}

// After a look at all of it.
static void UnseenRestNow(uint32_t key, const uint32_t (&counts)[4])
{
    using namespace unseen_walk;
    if (key == 0 || counts[UNKNOWN] != 0 || counts[UNSEEN] * 3 >= counts[SEEN] + counts[UNSEEN] + counts[HIDDEN] / 8)
        return;
    g_unseenRests[key >> 20] = { key, unseen_walk::g_frame + 5 + (key >> 4 & 7) };
}

#include <gpu/unseen_setup.inl>

// ---- The hooks.
struct UnseenTimer
{
    std::chrono::steady_clock::time_point start;
    UnseenTimer()
    {
        if (g_unseenTimer)
            start = std::chrono::steady_clock::now();
    }
    ~UnseenTimer()
    {
        if (g_unseenTimer)
        {
            g_unseenNanoseconds += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
            AddGameThreadCount(g_unseenCounters.microseconds, g_unseenNanoseconds / 1000);
            g_unseenNanoseconds %= 1000;
        }
    }
};

// A terrain bundle: r3 the bundle (+4, +8 its entries), r4 the walk's context (+24 the pass), r5 flags, r6 the kind of pass.
// An entry: +0 the instance, +4 its overrides, +8 what holds its matrix (+36), +12 how many follow of the instance, +16 the mesh, +20 light groups.
PPC_FUNC_IMPL(__imp__sub_82E29020);
PPC_FUNC(sub_82E29020)
{
    using namespace unseen_walk;
    const uint32_t mode = IsPresentThread() ? g_unseenModeNow : 0;
    const uint32_t bundle = ctx.r3.u32, context = ctx.r4.u32, flags = ctx.r5.u32, kind = ctx.r6.u32;
    const auto drawnOf = [](const uint32_t (&counts)[4]) { return counts[SEEN] + counts[UNKNOWN]; };
    const uint32_t first = mode != 0 ? UnseenWord(base, bundle + 4) : 0;
    const uint32_t bytes = first != 0 ? UnseenWord(base, bundle + 8) - first : 0;

    // The game's own first question (82E26688): is one of the bundle's layers shown? If none is, it does nothing else.
    const auto shown = [&]
    {
        for (uint32_t at = UnseenWord(base, bundle + 24), last = UnseenWord(base, bundle + 28); at != last; at += 4)
        {
            ctx.r3.u64 = UnseenWord(base, at);
            ctx.r4.u64 = 0;
            sub_82E26688(ctx, base);
            if ((ctx.r3.u32 & 0xFF) != 0)
                return true;
        }
        return false;
    };
    // Its last entry that the game draws, and whether that is left out: the walk's last so far.
    const auto last = [&](const auto& verdictOf)
    {
        uint32_t asked = 0;
        bool there = false;
        for (uint32_t at = bytes; at != 0;)
        {
            at -= Entries::SIZE;
            const Verdict verdict = verdictOf(at);
            if (verdict == HIDDEN)
                continue;
            if (const uint32_t instance = UnseenWord(base, first + at); instance != asked)
            {
                asked = instance;
                ctx.r3.u64 = instance;
                ctx.r4.u64 = 0;
                sub_82E26688(ctx, base);
                there = (ctx.r3.u32 & 0xFF) != 0;
            }
            if (there)
            {
                g_unseenSetups.draw = verdict == UNSEEN ? first + at : 0;
                return;
            }
        }
    };
    const bool entries = bytes != 0 && bytes % Entries::SIZE == 0, fits = entries && bytes <= Entries::MOST * Entries::SIZE;
    const uint32_t rest = fits ? UnseenRestKey(base, bundle, UnseenWord(base, first + 16), UnseenWord(base, first), bytes) : 0;
    if (!fits || UnseenRests(rest, 0))
    {
        // Not looked at: all that the game draws of it is drawn. What was left out before it and is still to be set for the draws after comes first
        // (the light map) or is done with by a draw of it (the last draw, the lights).
        if (entries)
        {
            const UnseenTimer timer;
            if (shown())
            {
                UnseenBeforeSetup(ctx, base, context, bundle, false);
                uint32_t asked = 0;
                bool there = false;
                for (uint32_t at = bytes; at != 0 && (g_unseenSetups.draw != 0 || g_unseenWalk.litEntry != 0);)
                {
                    at -= Entries::SIZE;
                    ctx.r3.u64 = first + at;
                    ctx.r4.u64 = context;
                    g_entries.bytes = 0;
                    sub_82E26498(ctx, base);
                    if ((ctx.r3.u32 & 0xFF) == 0)
                        continue;
                    if (const uint32_t instance = UnseenWord(base, first + at); instance != asked)
                    {
                        asked = instance;
                        ctx.r3.u64 = instance;
                        ctx.r4.u64 = 0;
                        sub_82E26688(ctx, base);
                        there = (ctx.r3.u32 & 0xFF) != 0;
                    }
                    if (!there)
                        continue;
                    g_unseenSetups.draw = 0;
                    if (const uint32_t groups = UnseenWord(base, first + at + 20); groups == 0 || UnseenWord(base, groups + 16) != UnseenWord(base, groups + 20))
                        g_unseenWalk.litEntry = 0; // (As in UnseenTerrainLights.)
                }
            }
        }
        if (mode != 0)
            UnseenSetTexture(ctx, base, context, flags);
        if (g_watch && mode != 0)
            WatchWalk(context, flags);
        ctx.r3.u64 = bundle;
        ctx.r4.u64 = context;
        ctx.r5.u64 = flags;
        ctx.r6.u64 = kind;
        SceneNative_82E29020(ctx, base); // (patches/native_scene.h: the native, or the original)
        return;
    }

    bool whole = false; // nothing of it is drawn, and its material is not set
    {
        const UnseenTimer timer;

        if (!shown())
        {
            UnseenCount(g_unseenCounters.bundlesLayers);
            return;
        }

        g_unseenWalk.models = false;
        const bool can = UnseenBegin(base, context, 0);
        UnseenCount(g_unseenCounters.bundles[0]);
        const uint32_t flagBits = UnseenWord(base, flags);
        const bool depthOnly = (flagBits & 4) != 0;

        uint32_t counts[4]{};
        for (uint32_t at = 0; at < bytes; at += Entries::SIZE)
        {
            const uint32_t entry = first + at;
            ctx.r3.u64 = entry;
            ctx.r4.u64 = context;
            g_entries.bytes = 0; // (The game's own answer.)
            sub_82E26498(ctx, base);
            Verdict verdict = HIDDEN;
            if ((ctx.r3.u32 & 0xFF) != 0)
            {
                verdict = UNKNOWN;
                if (can)
                {
                    const uint32_t matrix = UnseenWord(base, UnseenWord(base, entry + 8) + 36);
                    g_entries.matrices[at / Entries::SIZE] = matrix;
                    verdict = UnseenLook(base, { UnseenWord(base, entry + 16), matrix, depthOnly ? 0 : UnseenWord(base, entry + 20) }, matrix, nullptr);
                }
            }
            g_entries.verdicts[at / Entries::SIZE] = verdict;
            counts[verdict]++;
        }
        // An instance on a hidden layer is not drawn, whatever 82E26498 says of its entries: they never get a box.
        if (can && counts[UNKNOWN] != 0)
        {
            UnseenEachEntry(ctx, base, first, bytes, [&](uint32_t entry, Verdict verdict, const auto& shown)
            {
                if (verdict != UNKNOWN || shown())
                    return;
                g_entries.verdicts[(entry - first) / Entries::SIZE] = HIDDEN;
                counts[UNKNOWN]--;
                counts[HIDDEN]++;
                UnseenCount(g_unseenCounters.instanceLayers);
            });
        }

        if (counts[UNSEEN] != 0 || g_unseenWalk.texture != 0)
            UnseenTerrainTexture(ctx, base, context, flags, first, bytes, counts);

        // Lights: whether an entry that is left out would have set some, or one of this bundle does after it.
        const bool pending = g_unseenWalk.litEntry != 0;
        if (!depthOnly && (counts[UNSEEN] != 0 ? pending || !UnseenDark(base, context, flagBits, first, bytes) : pending && drawnOf(counts) != 0))
        {
            // (With flags 8 and 16 82E29328 puts all lights off before each shader's bundles: an entry with lights then is none the game has.)
            if (counts[UNSEEN] != 0 && ((flagBits & 24) == 24 || !UnseenLightsBlack(base, context)))
            {
                UnseenCount(g_unseenCounters.lightsStale);
                UnseenLeaveNone(bytes, counts);
            }
            UnseenTerrainLights(ctx, base, first, bytes);
        }
        UnseenCount(g_unseenCounters.seen[0], counts[SEEN]);
        UnseenCount(g_unseenCounters.unseen[0], counts[UNSEEN]);
        g_unseenLeft += counts[UNSEEN];
        UnseenCount(g_unseenCounters.unknown[0], counts[UNKNOWN]);
        UnseenCount(g_unseenCounters.hidden[0], counts[HIDDEN]);
        UnseenRestNow(rest, counts);
        if (counts[UNSEEN] + drawnOf(counts) != 0)
            last([](uint32_t at) { return g_entries.verdicts[at / Entries::SIZE]; });
        whole = UnseenBeforeSetup(ctx, base, context, bundle, drawnOf(counts) == 0);
        if (whole)
        {
            UnseenCount(g_unseenCounters.bundlesUnseen[0]);
            if (mode != 2)
                return;
        }
    }

    g_entries.first = first;
    g_entries.bytes = bytes;
    g_entries.check = mode == 2;
    g_entries.whole = whole;
    if (g_watch)
    {
        WatchWalk(context, flags);
        Skipping(whole);
    }
    ctx.r3.u64 = bundle;
    ctx.r4.u64 = context;
    ctx.r5.u64 = flags;
    ctx.r6.u64 = kind;
    SceneNative_82E29020(ctx, base); // (patches/native_scene.h: the native, or the original)
    if (g_watch)
        Skipping(false);
    g_entries.bytes = 0;
    g_drawn = UNKNOWN;
}

// The terrain of a pass: r3 +4, +8 its shaders' bundles, 24 bytes each (+4, +8 the bundles, 36 bytes each).
PPC_FUNC_IMPL(__imp__sub_82E294A8);
PPC_FUNC(sub_82E294A8)
{
    auto& walk = g_unseenWalk;
    const bool mine = IsPresentThread() && g_unseenModeNow != 0;
    const uint32_t context = ctx.r4.u32, flags = ctx.r5.u32, kind = ctx.r6.u32;
    if (mine)
    {
        walk.litEntry = walk.texture = 0;
        UnseenOpenWalk();
    }
    UNSEEN_ORIGINAL(82E294A8)(ctx, base);
    if (!mine)
        return;

    const UnseenTimer timer;
    UnseenSetTexture(ctx, base, context, flags);
    if (walk.litEntry != 0 && walk.litEntry != g_unseenSetups.draw)
    {
        // The last entry with lights was left out: it is drawn after all.
        UnseenCount(g_unseenCounters.lightsTerrain);
        ctx.r3.u64 = walk.litEntry;
        ctx.r4.u64 = context;
        ctx.r5.u64 = flags;
        sub_82E28BE0(ctx, base);
    }
    walk.litEntry = 0;
    UnseenEndWalk(ctx, base, context, flags, kind, false);
}

// The models of a pass and a kind: r3 +4, +8 the shaders' bundles (82E2C9A8).
PPC_FUNC_IMPL(__imp__sub_82E2CBB8);
PPC_FUNC(sub_82E2CBB8)
{
    const bool mine = IsPresentThread() && g_unseenModeNow != 0;
    const uint32_t context = ctx.r4.u32, flags = ctx.r5.u32, kind = ctx.r6.u32;
    if (mine)
        UnseenOpenWalk();
    UNSEEN_ORIGINAL(82E2CBB8)(ctx, base);
    if (!mine)
        return;
    const UnseenTimer timer;
    UnseenEndWalk(ctx, base, context, flags, kind, true);
}

// An instance's pose (+348): the matrices that 82E2C1B8 is about to ask it for (its functions 1 and 2), if they are there already and asking
// has no other effect. SWA::CAnimationPose: 82BBB910 and 82BBB950, which first see to it that the pose is made (82BBB378).
enum class UnseenPose
{
    NONE,  // no bones
    KNOWN,
    CANNOT // not made yet, something waits to be done when it is asked, or another kind of pose
};

static UnseenPose UnseenPoseOf(const uint8_t* base, uint32_t pose, uint32_t& palette)
{
    if (pose == 0)
        return UnseenPose::NONE;

    const uint32_t functions = UnseenWord(base, pose);
    if (UnseenWord(base, functions + 4) != 0x82BBB910 || UnseenWord(base, functions + 8) != 0x82BBB950 || UnseenWord(base, functions + 12) != 0x82BB4A28)
    {
        static uint32_t s_told[8];
        static uint32_t s_count = 0;
        if (s_count < std::size(s_told) && std::find(s_told, s_told + s_count, functions) == s_told + s_count)
        {
            s_told[s_count++] = functions;
            fprintf(stderr, "[walk] a pose of another kind: functions at %08X: %08X %08X %08X\n", functions, UnseenWord(base, functions + 4),
                UnseenWord(base, functions + 8), UnseenWord(base, functions + 12));
        }
        UnseenCount(g_unseenCounters.pose);
        return UnseenPose::CANNOT;
    }

    // 82BBB378 and 82BBAFB0 find nothing to do.
    const auto made = [base](uint32_t data) { return (base[data + 4] & 2) != 0; }; // 82E06C40
    const uint32_t skeleton = UnseenWord(base, pose + 36), other = UnseenWord(base, pose + 52), waiting = UnseenWord(base, pose + 92);
    if (skeleton == 0 || !made(skeleton) || UnseenWord(base, pose + 44) == 0 ||
        (base[pose + 32] != 0 && UnseenWord(base, waiting) != waiting) ||
        (other != 0 && (!made(other) || UnseenWord(base, pose + 60) == 0 || UnseenWord(base, pose + 224) != UnseenWord(base, pose + 228) ||
            UnseenWord(base, pose + 240) != UnseenWord(base, pose + 244))))
    {
        UnseenCount(g_unseenCounters.poseBusy);
        return UnseenPose::CANNOT;
    }
    palette = UnseenWord(base, pose + 80);
    return int32_t(UnseenWord(base, pose + 76)) <= 0 ? UnseenPose::NONE : palette != 0 ? UnseenPose::KNOWN : UnseenPose::CANNOT;
}

static unseen_walk::Verdict UnseenInstance(uint8_t* base, uint32_t context, uint32_t mesh, uint32_t instance)
{
    const uint32_t matrix = UnseenWord(base, instance + 364) != 0 ? UNSEEN_IDENTITY : instance + 16;
    UnseenBones bones;
    const UnseenPose pose = UnseenPoseOf(base, UnseenWord(base, instance + 348), bones.palette);
    if (pose == UnseenPose::CANNOT)
        return unseen_walk::UNKNOWN;

    const bool boned = pose == UnseenPose::KNOWN && g_unseenWalk.listed->bones != 0;
    if (g_unseenWalk.listed->bones != 0)
    {
        // The shader asks b0 whether there are bones: 822C6518 sets it when it is another than the last (+270), and the bones go to c28.
        const uint32_t renderer = UnseenWord(base, context + 4);
        const auto* const device = reinterpret_cast<const GuestDevice*>(base + UnseenWord(base, UnseenWord(base, context)));
        const uint32_t now = base[renderer + 270], has = pose == UnseenPose::KNOWN;
        if ((boned && base[renderer + 232] != draw_bounds::PALETTE) || (now == has && (device->vertexShaderBoolConstants[0].get() & 1) != has))
        {
            UnseenCount(g_unseenCounters.bones);
            return unseen_walk::UNKNOWN;
        }
    }
    return UnseenLook(base, { mesh, boned ? instance : matrix, boned ? UNSEEN_BONED : 0 }, matrix, boned ? &bones : nullptr);
}

// A model bundle: r3 the bundle (+4, +8 its meshes, +16 the material), r4 the walk's context, r5 flags, r6 the kind of pass.
// A mesh: +0 its data, +12, +16 its instances, 16 bytes each, the instance first.
PPC_FUNC_IMPL(__imp__sub_82E2C698);
PPC_FUNC(sub_82E2C698)
{
    using namespace unseen_walk;
    auto& walk = g_unseenWalk;
    const uint32_t mode = IsPresentThread() ? g_unseenModeNow : 0;
    const uint32_t bundle = ctx.r3.u32, context = ctx.r4.u32, flags = ctx.r5.u32, kind = ctx.r6.u32;
    if (mode == 0)
    {
        UNSEEN_ORIGINAL(82E2C698)(ctx, base);
        return;
    }

    bool looked = false, whole = false;
    {
        const UnseenTimer timer;
        walk.models = true;
        walk.bundle = bundle;
        const uint32_t first = UnseenWord(base, bundle + 4), last = first != 0 ? UnseenWord(base, bundle + 8) : 0;
        uint32_t rest = 0;
        if (g_unseenSpares && first != last)
        {
            const uint32_t mesh = UnseenWord(base, first), instances = UnseenWord(base, mesh + 12);
            rest = UnseenRestKey(base, bundle, UnseenWord(base, mesh), instances != 0 ? UnseenWord(base, instances) : 0, (last - first) * 4 + UnseenWord(base, mesh + 16) - instances);
        }
        const bool rests = UnseenRests(rest, 1);
        if (!rests)
            UnseenCount(g_unseenCounters.bundles[1]);
        if (!rests && UnseenBegin(base, context, 1))
        {
            looked = true;
            uint32_t total = 0, counts[4]{}, lastMesh = 0, lastInstance = 0;
            for (uint32_t at = first; looked && at != last; at += 4)
            {
                const uint32_t mesh = UnseenWord(base, at);
                const uint32_t instances = UnseenWord(base, mesh + 12);
                const uint32_t count = instances != 0 ? (UnseenWord(base, mesh + 16) - instances) / 16 : 0;
                if (count > UnseenWalk::MOST - total)
                {
                    looked = false;
                    break;
                }
                const uint32_t data = UnseenWord(base, mesh);
                for (uint32_t i = 0; i < count; i++)
                {
                    const Verdict verdict = UnseenInstance(base, context, data, UnseenWord(base, instances + i * 16));
                    walk.instances[total++] = verdict;
                    counts[verdict]++;
                }
                if (count != 0)
                {
                    lastMesh = mesh;
                    lastInstance = UnseenWord(base, instances + (count - 1) * 16);
                }
            }
            if (looked)
            {
                UnseenCount(g_unseenCounters.seen[1], counts[SEEN]);
                UnseenCount(g_unseenCounters.unseen[1], counts[UNSEEN]);
                g_unseenLeft += counts[UNSEEN];
                UnseenCount(g_unseenCounters.unknown[1], counts[UNKNOWN]);
                whole = total != 0 && counts[UNSEEN] == total;
                UnseenRestNow(rest, counts);
                if (total != 0)
                {
                    const bool left = walk.instances[total - 1] == UNSEEN;
                    g_unseenSetups.drawMesh = left ? lastMesh : 0;
                    g_unseenSetups.draw = left ? lastInstance : 0;
                }
            }
        }
        for (uint32_t at = looked ? last : first; at != last && g_unseenSetups.draw != 0; at += 4)
        {
            // (Not looked at: does it draw anything?)
            const uint32_t mesh = UnseenWord(base, at), instances = UnseenWord(base, mesh + 12);
            if (instances != 0 && UnseenWord(base, mesh + 16) != instances)
                g_unseenSetups.draw = 0;
        }
        whole = UnseenBeforeSetup(ctx, base, context, bundle, whole);
        if (whole)
            UnseenCount(g_unseenCounters.bundlesUnseen[1]);
    }

    // Their lights, as the draws would have set them; the check draws first. (No material sets lights.)
    const auto lights = [&]
    {
        if (!whole || (UnseenWord(base, flags) & 4) != 0)
            return;
        for (uint32_t at = UnseenWord(base, bundle + 4), last = UnseenWord(base, bundle + 8); at != last; at += 4)
        {
            const uint32_t mesh = UnseenWord(base, at);
            for (uint32_t i = UnseenWord(base, mesh + 12), end = UnseenWord(base, mesh + 16); i != end; i += 16)
            {
                if (const uint32_t instance = UnseenWord(base, i); UnseenHasLights(base, instance))
                    UnseenLeaveLights(base, instance);
            }
        }
    };
    if (whole && mode != 2)
    {
        lights();
        if (walk.lights != 0)
            UnseenSetLights(ctx, base, context);
        return;
    }
    if (g_watch)
        WatchWalk(context, flags);
    if (whole && g_watch)
        Skipping(true);

    walk.cursor = looked ? 0 : UINT32_MAX;
    walk.whole = whole;
    ctx.r3.u64 = bundle;
    ctx.r4.u64 = context;
    ctx.r5.u64 = flags;
    ctx.r6.u64 = kind;
    UNSEEN_ORIGINAL(82E2C698)(ctx, base);
    walk.cursor = UINT32_MAX;
    if (whole && g_watch)
        Skipping(false);
    lights();
    if (walk.lights != 0)
        UnseenSetLights(ctx, base, context);
}

PPC_FUNC_IMPL(__imp__sub_82E2C1B8);
PPC_FUNC(sub_82E2C1B8)
{
    using namespace unseen_walk;
    auto& walk = g_unseenWalk;
    const uint32_t mesh = ctx.r3.u32, context = ctx.r4.u32, flags = ctx.r5.u32;
    if (g_unseenModeNow == 0 || walk.cursor == UINT32_MAX || !IsPresentThread())
    {
        SceneNative_82E2C1B8(ctx, base);
        return;
    }

    const uint32_t instances = UnseenWord(base, mesh + 12);
    const uint32_t count = instances != 0 ? (UnseenWord(base, mesh + 16) - instances) / 16 : 0;
    const Verdict* const verdicts = walk.instances + walk.cursor;
    if (count > UnseenWalk::MOST - walk.cursor) // (As counted in 82E2C698: never.)
    {
        SceneNative_82E2C1B8(ctx, base);
        return;
    }
    walk.cursor += count;

    const bool check = g_unseenModeNow == 2, lit = (UnseenWord(base, flags) & 4) == 0;

    // Runs of instances that are drawn alike, each through the game's own loop. All of them in one: its own list; else a copy on the stack.
    // (The check draws the others too, in runs of their own.)
    static constexpr uint32_t RUN = 64;
    const uint64_t stack = ctx.r1.u64;
    for (uint32_t i = 0; i < count;)
    {
        const Verdict verdict = verdicts[i];
        uint32_t kept[RUN];
        uint32_t length = 0, end = i;
        if (verdict == UNSEEN)
        {
            for (; end < count && length < RUN && verdicts[end] == UNSEEN; end++)
            {
                const uint32_t instance = UnseenWord(base, instances + end * 16);
                if (check)
                    kept[length++] = instance; // (Their lights after they are drawn.)
                else if (lit && UnseenHasLights(base, instance))
                    UnseenLeaveLights(base, instance);
            }
            if (!check)
            {
                i = end;
                continue;
            }
            if (g_watch)
                Skipping(true);
        }
        else
        {
            for (; end < count && length < RUN; end++)
            {
                const uint32_t instance = UnseenWord(base, instances + end * 16);
                const bool lights = lit && UnseenHasLights(base, instance);
                if (verdicts[end] != verdict)
                {
                    // One that is left out: past it, unless it would set lights. (Those come after the run before it.)
                    if (check || verdicts[end] != UNSEEN || (lights && length != 0))
                        break;
                    if (lights)
                        UnseenLeaveLights(base, instance);
                    continue;
                }
                if (lit && walk.lights != 0)
                {
                    // (Before the run's first instance: nothing is left to be set for those after it.)
                    if (lights)
                        UnseenDrawLights(ctx, base, context, instance);
                    else
                        UnseenSetLights(ctx, base, context);
                }
                kept[length++] = instance;
            }
        }

        g_drawn = verdict;
        g_unseenRun = check ? kept : nullptr;
        if (i == 0 && end == count && length == count)
        {
            ctx.r3.u64 = mesh;
        }
        else
        {
            // A mesh of its own with the instances of the run: what the loop reads of either.
            const uint32_t frame = (uint32_t(stack) - (length * 16 + 64)) & ~0xFu;
            PPC_STORE_U32(frame, uint32_t(stack));
            memset(base + frame + 16, 0, 32 + length * 16);
            PPC_STORE_U32(frame + 16, UnseenWord(base, mesh));
            PPC_STORE_U32(frame + 16 + 12, frame + 48);
            PPC_STORE_U32(frame + 16 + 16, frame + 48 + length * 16);
            for (uint32_t k = 0; k < length; k++)
                PPC_STORE_U32(frame + 48 + k * 16, kept[k]);
            ctx.r1.u64 = (stack & ~0xFFFFFFFFull) | frame;
            ctx.r3.u64 = frame + 16;
        }
        ctx.r4.u64 = context;
        ctx.r5.u64 = flags;
        SceneNative_82E2C1B8(ctx, base);
        ctx.r1.u64 = stack;
        g_drawn = UNKNOWN;
        g_unseenRun = nullptr;
        if (verdict == UNSEEN)
        {
            if (g_watch && !walk.whole)
                Skipping(false);
            for (uint32_t k = 0; k < length && lit && !walk.whole; k++)
            {
                if (UnseenHasLights(base, kept[k]))
                    UnseenLeaveLights(base, kept[k]);
            }
        }
        i = end;
    }
}

// Render thread, once a report.
static double UnseenTakeLeft() { return double(g_unseenLeftReported.exchange(0, std::memory_order_relaxed)); }

// Render thread, with the profiler's report.
static void UnseenReport(std::string& report, double frames)
{
    if (const uint32_t verdicts = g_walkVerdicts.exchange(0, std::memory_order_relaxed); verdicts != 0)
        AppendFormat(report, "  draws outside the view, the game's walk: tried %u times, worth it %u times; the last time %.2f ms of the game's thread with it, %.2f without\n",
            verdicts, g_walkVerdictsOn.exchange(0, std::memory_order_relaxed), double(g_walkJudgedOn.load(std::memory_order_relaxed)), double(g_walkJudgedOff.load(std::memory_order_relaxed)));

    if (g_unseenLeftFrames != 0.0)
        AppendFormat(report, "  draws outside the view, the game's walk: %.1f draws a frame left out before the render thread\n", g_unseenLeftFrames);

    auto& c = g_unseenCounters;
    const auto take = [frames](std::atomic<uint64_t>& counter) { return double(counter.exchange(0, std::memory_order_relaxed)) / frames; };
    const double bundles[2] = { take(c.bundles[0]), take(c.bundles[1]) };
    if (bundles[0] + bundles[1] == 0.0)
        return;

    static constexpr const char* NAMES[] = { "terrain", "models" };
    const char* const left = g_scene.skipUnseenCheck ? "would be left out" : "left out";
    for (uint32_t i = 0; i < 2; i++)
    {
        const double seen = take(c.seen[i]), unseen = take(c.unseen[i]), unknown = take(c.unknown[i]), hidden = take(c.hidden[i]);
        AppendFormat(report, "  draws outside the view, the game's walk, %s: %.1f bundles a frame, %.1f wholly outside (their material not set); %.1f meshes seen, %.1f %s, "
            "%.1f cannot be told, %.1f hidden by the game; bundles not looked at: %.1f by another vertex shader, %.1f with other registers, %.1f that FSR counts, %.1f where it did not pay\n", NAMES[i], bundles[i],
            take(c.bundlesUnseen[i]), seen, unseen, left, unknown, hidden, take(c.bundlesShader[i]), take(c.bundlesRegister[i]), take(c.bundlesCamera[i]), take(c.bundlesSpared[i]));
    }
    const double microseconds = take(c.microseconds);
    AppendFormat(report, "  draws outside the view, the game's walk: %.3f ms of the game's thread a frame for looking; cannot be told: %.1f box still to come, %.1f no box, "
        "%.1f matrix, %.1f another pose, %.1f pose not ready, %.1f bones not as expected; %.1f boxes placed anew, %.1f with bones; ", microseconds / 1000.0,
        take(c.waiting), take(c.refused), take(c.matrix), take(c.pose), take(c.poseBusy), take(c.bones), take(c.placed), take(c.boned));
    AppendFormat(report, "%.1f bundles and %.1f entries on hidden layers; %.1f guessed from the last frame, %.1f looked at again, %.1f asked of the render thread's boxes, %.2f epochs; lights set after all: %.2f, single ones once more: %.2f, by terrain drawn for them: %.2f, not black though off: %.2f; light maps: %.2f\n",
        take(c.bundlesLayers), take(c.instanceLayers), take(c.guessed), take(c.checkedAgain), take(c.looked), take(c.epochs), take(c.lights), take(c.lightsAgain), take(c.lightsTerrain), take(c.lightsStale), take(c.textures));

    const double constants = take(c.putConstants), textures = take(c.putTextures), numbers = take(c.putNumbers);
    AppendFormat(report, "  draws outside the view, the game's walk, what the materials not set leave behind: %.1f constants, %.1f whole numbers and %.1f textures a frame set after all, before %.1f bundles or "
        "at a walk's end (%.2f times not found); at a walk's end %.1f materials and %.1f draws made after all; %.1f bundles whose material was set though nothing of them was drawn; "
        "%.1f lists of a material made anew\n", constants, numbers, textures, take(c.puts), take(c.putsLost), take(c.setupsLast), take(c.drawsLast), take(c.setupsRun), take(c.setupsMade));
    double why[std::size(c.setupsWhy)];
    for (size_t i = 0; i < std::size(why); i++)
        why[i] = take(c.setupsWhy[i]);
    AppendFormat(report, "  draws outside the view, the game's walk, materials set for nothing: %.1f a frame for a texture in another slot, %.1f for a texture not there yet, %.1f for a switch, %.1f for an odd length, "
        "%.1f for too many in a walk, %.1f without a vertex shader or room\n", why[uint32_t(UnseenWhy::SLOT)], why[uint32_t(UnseenWhy::NO_TEXTURE)], why[uint32_t(UnseenWhy::SWITCH)], why[uint32_t(UnseenWhy::COUNT)],
        why[uint32_t(UnseenWhy::STEPS)], why[uint32_t(UnseenWhy::NO_SHADER)]);
    if (const double checked = take(c.setupsChecked), wrong = take(c.setupsWrong); g_scene.skipUnseenCheck)
        AppendFormat(report, "  draws outside the view, the game's walk, CHECK: %.1f lists of a material a frame compared, %.2f WRONG\n", checked, wrong);

    if (g_scene.skipUnseenCheck)
    {
        const double posesSame = take(c.posesSame), posesMoved = take(c.posesMoved);
        for (uint32_t i = 0; i < 2; i++)
        {
            const auto& b = g_boundsCounters[i];
            AppendFormat(report, "  draws outside the view, the game's walk, CHECK, %s: %.1f outside for the walk with %.0f indices, %.1f of them inside for the render thread; "
                "outside for the render thread alone: %.1f that the walk sees, %.1f that it cannot tell or does not walk\n", i == 0 ? "shadow maps" : "scene",
                double(b.walkUnseen) / frames, double(b.walkUnseenIndices) / frames, double(b.walkUnseenInside) / frames, double(b.walkSeenOutside) / frames,
                double(b.unknownOutside) / frames);
        }
        AppendFormat(report, "  draws outside the view, the game's walk, CHECK: %.1f draws a frame had their camera and matrix compared, %.2f WRONG; %.1f boxes with bones made "
            "again in a frame, %.2f of them WRONG\n", take(c.checkedConstants), take(c.wrongConstants), double(posesSame) + double(posesMoved), double(posesMoved));
    }
    else
    {
        AppendFormat(report, "  draws outside the view, the game's walk: %.1f draws of shadow maps and %.1f of the scene not tested again\n", double(g_boundsCounters[0].walkSeen) / frames,
            double(g_boundsCounters[1].walkSeen) / frames);
    }
}

// SwitchSkipUnseenWalkJudge (gpu/walk_judge.h), the game's thread.
static WalkJudge g_walkJudge;

static bool UnseenWalkPays()
{
    uint64_t ticks = 0;
    if (R_FAILED(svcGetInfo(&ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX)))
        return true;
    const uint32_t verdicts = g_walkJudge.Verdicts();
    const bool pays = g_walkJudge.Next(ticks);
    if (g_walkJudge.Verdicts() != verdicts)
    {
        const double ms = 1000.0 / double(armGetSystemTickFreq());
        g_walkJudgedOn.store(float(g_walkJudge.LastOn() * ms), std::memory_order_relaxed);
        g_walkJudgedOff.store(float(g_walkJudge.LastOff() * ms), std::memory_order_relaxed);
        g_walkVerdicts.fetch_add(1, std::memory_order_relaxed);
        g_walkVerdictsOn.fetch_add(g_walkJudge.Choice(), std::memory_order_relaxed);
    }
    return pays;
}

// The game's thread, in Present.
static void UnseenPresent()
{
    if (g_unseenModeNow == 1)
        AddGameThreadCount(g_unseenLeftReported, g_unseenLeft);
    g_unseenLeft = 0;
    const uint32_t mode = g_unseenMode.load(std::memory_order_relaxed);
    g_unseenModeNow = mode & UNSEEN_MODE;
    if (g_unseenModeNow != 1 || (mode & UNSEEN_JUDGED) == 0)
        g_walkJudge.Forget();
    else if (!UnseenWalkPays())
        g_unseenModeNow = 0;
    g_unseenCounts = (mode & UNSEEN_COUNTS) != 0;
    g_unseenTimer = (mode & UNSEEN_TIMES) != 0;
    g_unseenCamera = (mode & UNSEEN_CAMERA) != 0;
    g_unseenSpares = (mode & UNSEEN_SPARES) != 0;
    g_unseenWalkNumber = 0;
    unseen_walk::g_frame++;
    UnseenWatchPresent(g_unseenModeNow == 2);
}
