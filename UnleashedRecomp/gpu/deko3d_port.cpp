#include "deko3d_port.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <os/switch_crash.h>
#include <plume_deko3d.h>
#include <user/config.h>
#include <zstd.h>

#ifdef UNLEASHED_RECOMP_EXTERNAL_SHADERS
#include <gpu/shader_file.h>
#include <shader/shader_cache.h>

ShaderCacheEntry* g_shaderCacheEntries;
size_t g_shaderCacheEntryCount;
static const uint8_t* g_deko3dShaders;
static const uint8_t* g_deko3dVariants;
#else
extern "C" __attribute__((visibility("hidden"))) const uint8_t g_deko3dShaders[];
extern "C" __attribute__((visibility("hidden"))) const uint8_t g_deko3dShadersEnd[];
extern "C" __attribute__((visibility("hidden"))) const uint8_t g_deko3dVariants[];
#endif

namespace deko3d_port
{
    // ---- the shader package (tools/deko3d/pack_shaders.py)
    struct PackageHeader
    {
        char magic[4];
        uint32_t version, count, dictionarySize, tableOffset, dataOffset, reserved[2];
    };

    struct PackageEntry
    {
        uint64_t hash;
        uint32_t offset, glslFrame, dkshFrame, glslSize, dkshSize, stage, facts, inputComponentsRead[3], constantBits[4];
    };
    static_assert(sizeof(PackageHeader) == 32 && sizeof(PackageEntry) == 64);

    struct Package
    {
        const PackageEntry* entries = nullptr;
        uint32_t count = 0;
        const uint8_t* data = nullptr;
        ZSTD_DDict* dictionary = nullptr;

        Package()
        {
            PackageHeader header;
            memcpy(&header, g_deko3dShaders, sizeof(header));
            if (memcmp(header.magic, "URDK", 4) != 0 || header.version != 3)
            {
                fprintf(stderr, "[deko3d] the shader package is not one\n");
                return;
            }
            entries = reinterpret_cast<const PackageEntry*>(g_deko3dShaders + header.tableOffset);
            count = header.count;
            data = g_deko3dShaders + header.dataOffset;
            dictionary = ZSTD_createDDict(g_deko3dShaders + sizeof(header), header.dictionarySize);
        }

        const PackageEntry* Find(uint64_t hash) const
        {
            const auto* end = entries + count;
            const auto* it = std::lower_bound(entries, end, hash, [](const PackageEntry& e, uint64_t h) { return e.hash < h; });
            return it != end && it->hash == hash ? it : nullptr;
        }

        bool Glsl(const PackageEntry& e, char* out) const
        {
            ZSTD_DCtx* context = ZSTD_createDCtx();
            const size_t size = ZSTD_decompress_usingDDict(context, out, e.glslSize, data + e.offset, e.glslFrame, dictionary);
            ZSTD_freeDCtx(context);
            return size == e.glslSize;
        }
    };

    static const Package& GetPackage()
    {
        static const Package package;
        return package;
    }

    // The "vin=0,1,4" of the text's "// banjo-dk" line (tools/deko3d/deko3d_glsl.py): the game's locations of the inputs that the shader
    // declares, by which plume binds them. 0: none there, or one that has no bit.
    static uint32_t VertexInputs(std::string_view glsl)
    {
        const size_t line = glsl.find("// banjo-dk ");
        if (line == std::string_view::npos)
            return 0;
        const std::string_view facts = glsl.substr(line, glsl.find('\n', line) - line);
        const size_t at = facts.find(" vin=");
        if (at == std::string_view::npos)
            return 0;

        uint32_t inputs = 0, location = 0;
        bool digits = false;
        for (size_t i = at + 5; ; i++)
        {
            const char c = i < facts.size() ? facts[i] : ' ';
            if (c >= '0' && c <= '9')
            {
                location = std::min(location * 10 + uint32_t(c - '0'), 1000u);
                digits = true;
                continue;
            }
            if (!digits || location > 31)
                return 0;
            inputs |= 1u << location;
            location = 0;
            digits = false;
            if (c != ',')
                return inputs;
        }
    }

    std::unique_ptr<plume::RenderShader> CreateGameShader(plume::RenderDevice* device, uint64_t hash, ShaderFacts& facts)
    {
        const Package& package = GetPackage();
        const PackageEntry* entry = package.Find(hash);
        if (entry == nullptr)
        {
            fprintf(stderr, "[deko3d] shader %016llX is not in the package\n", (unsigned long long)hash);
            return nullptr;
        }

        plume::Deko3DShaderBlob header;
        header.stage = entry->stage;
        header.glslSize = entry->glslSize;
        header.dkshSize = entry->dkshSize;

        std::vector<uint8_t> blob(sizeof(header) + size_t(entry->glslSize) + entry->dkshSize);
        memcpy(blob.data(), &header, sizeof(header));
        uint8_t* glsl = blob.data() + sizeof(header);
        const bool dkshRead = entry->dkshSize == 0 ||
            ZSTD_decompress(glsl + entry->glslSize, entry->dkshSize, package.data + entry->offset + entry->glslFrame, entry->dkshFrame) == entry->dkshSize;
        if (!package.Glsl(*entry, reinterpret_cast<char*>(glsl)) || !dkshRead)
        {
            fprintf(stderr, "[deko3d] shader %016llX did not unpack\n", (unsigned long long)hash);
            return nullptr;
        }

        facts.writesDepthOrMemory = (entry->facts & 2) != 0;
        facts.kills = (entry->facts >> 8) & 0xFF;
        std::copy_n(entry->inputComponentsRead, 3, facts.inputComponentsRead);
        std::copy_n(entry->constantBits, 4, facts.constantBits);
        facts.vertexInputs = VertexInputs(std::string_view(reinterpret_cast<const char*>(glsl), entry->glslSize));

        auto shader = device->createShader(blob.data(), blob.size(), "main", plume::RenderShaderFormat::DEKO3D);

        // The text (64 KB on average) is only needed to make a variant: unpacked again then, not kept.
        plume::Deko3DShaderSetGlslLoader(shader.get(), [entry]()
            {
                std::string text(entry->glslSize, '\0');
                if (!GetPackage().Glsl(*entry, text.data()))
                    text.clear();
                return text;
            });

        return shader;
    }

    // ---- the variants compiled ahead (tools/deko3d/variants.py)
    struct VariantHeader
    {
        char magic[4];
        uint32_t version, count, dictionarySize, tableOffset, dataOffset, reserved[2];
    };

    struct VariantEntry
    {
        uint64_t key;
        uint32_t offset, frame, size, reserved;
    };
    static_assert(sizeof(VariantHeader) == 32 && sizeof(VariantEntry) == 24);

    struct Variants
    {
        const VariantEntry* entries = nullptr;
        uint32_t count = 0;
        const uint8_t* data = nullptr;
        ZSTD_DDict* dictionary = nullptr;

        Variants()
        {
            VariantHeader header;
            memcpy(&header, g_deko3dVariants, sizeof(header));
            if (!Config::SwitchDeko3DPrebuiltShaders || memcmp(header.magic, "URDV", 4) != 0 || header.version != 1)
                return;
            entries = reinterpret_cast<const VariantEntry*>(g_deko3dVariants + header.tableOffset);
            count = header.count;
            data = g_deko3dVariants + header.dataOffset;
            if (header.dictionarySize != 0)
                dictionary = ZSTD_createDDict(g_deko3dVariants + sizeof(header), header.dictionarySize);
        }

        const VariantEntry* Find(uint64_t key) const
        {
            const auto* end = entries + count;
            const auto* it = std::lower_bound(entries, end, key, [](const VariantEntry& e, uint64_t k) { return e.key < k; });
            return it != end && it->key == key ? it : nullptr;
        }

        bool Read(const VariantEntry& e, std::vector<uint8_t>& dksh) const
        {
            dksh.resize(e.size);
            ZSTD_DCtx* context = ZSTD_createDCtx();
            const size_t size = dictionary != nullptr ?
                ZSTD_decompress_usingDDict(context, dksh.data(), e.size, data + e.offset, e.frame, dictionary) :
                ZSTD_decompressDCtx(context, dksh.data(), e.size, data + e.offset, e.frame);
            ZSTD_freeDCtx(context);
            return size == e.size;
        }
    };

    static const Variants& GetVariants()
    {
        static const Variants variants;
        return variants;
    }

    // ---- the compiled shaders on the SD card: the base's format, so its tools read and make them.
    // "BDKC", u32 version 1, the compiler's tag, then records: u64 key (FNV-1a 64 of the variant's text), u32 size, DKSH.
    static constexpr char COMPILER_TAG[16] = "uam110-sw8-bnxA";
    static constexpr uint32_t DKSH_MAGIC = 0x48534B44;
    static constexpr size_t CACHE_HEAD = 24;

#ifdef UNLEASHED_RECOMP_EXTERNAL_SHADERS
#define SHADER_CHAIN_TEXT_(x) #x
#define SHADER_CHAIN_TEXT(x) SHADER_CHAIN_TEXT_(x)
    // Also how the web installer's release tool sees in the NRO which files it takes: keep the words before the number.
    static constexpr char SHADER_CHAIN_MARK[] = "shader tools " SHADER_CHAIN_TEXT(UNLEASHED_RECOMP_SHADER_CHAIN);

    bool OpenShaderFile(const std::filesystem::path& folder, std::string& message)
    {
        const std::string path = (folder / shader_file::NAME).string();
        shader_file::Contents contents;
        std::string why;
        const auto start = std::chrono::steady_clock::now();
        const shader_file::State state = shader_file::Load(path.c_str(), COMPILER_TAG, UNLEASHED_RECOMP_SHADER_CHAIN, contents, why);
        if (state == shader_file::State::Good)
        {
            static std::vector<ShaderCacheEntry> entries;
            entries.reserve(contents.rowCount);
            for (uint32_t i = 0; i < contents.rowCount; i++)
            {
                const shader_file::ShaderFileRow& row = contents.rows[i];
                entries.push_back(ShaderCacheEntry{ row.hash, row.specConstantsMask, row.float4ConstantRegisters, row.gatherSlots, row.flags,
                    row.textureSlotsRead, nullptr });
            }
            g_shaderCacheEntries = entries.data();
            g_shaderCacheEntryCount = entries.size();
            g_deko3dShaders = contents.shaders;
            g_deko3dVariants = contents.variants;
            fprintf(stderr, "[deko3d] %s: %u shaders, %s, read in %lld ms\n", path.c_str(), contents.rowCount, SHADER_CHAIN_MARK,
                (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
            return true;
        }

        fprintf(stderr, "[deko3d] %s: %s (%s)\n", path.c_str(), why.c_str(), SHADER_CHAIN_MARK);
        // Lines of 72 characters at most: os::switch_message has 80 columns.
        const char* what = state == shader_file::State::Missing ? "is missing." :
            state == shader_file::State::Damaged ? "is damaged, or was not copied completely." :
            state == shader_file::State::OtherVersion ? "is for another version of this program." : "could not be read from the SD card.";
        message = std::string("The file ") + shader_file::NAME + " " + what + "\n\n"
            "It holds the game's shaders, made from your own copy of the game.\n"
            "This program does not contain them.\n\n" +
            (state == shader_file::State::Unreadable ?
                "Close other programs and start this one again. If that does not help,\n"
                "copy the file to the SD card again, or check the card for errors.\n" :
                "Make the file with the web installer that belongs to this version, and\n"
                "copy it into the folder of this program:\n") +
            "\n" + folder.string() + "\n\n"
            "Your game files, settings and saves stay as they are.\n"
            "(" + why + ")";
        return false;
    }
#endif

    static std::mutex g_cacheMutex;
    static std::string g_cachePath;
    static FILE* g_cacheFile;
    static long g_cacheEnd;
    static std::unordered_map<uint64_t, std::pair<long, uint32_t>> g_cacheIndex;      // key -> data offset, size
    static std::unordered_map<uint64_t, std::vector<uint8_t>> g_cacheWaiting;         // compiled, not on the card yet

    static void OpenShaderCache()
    {
        std::lock_guard lock(g_cacheMutex);

        g_cacheFile = fopen(g_cachePath.c_str(), "r+b");
        if (g_cacheFile != nullptr)
        {
            char head[CACHE_HEAD];
            uint32_t version = 0;
            const bool read = fread(head, 1, sizeof(head), g_cacheFile) == sizeof(head);
            memcpy(&version, head + 4, sizeof(version));
            if (!read || memcmp(head, "BDKC", 4) != 0 || version != 1 || memcmp(head + 8, COMPILER_TAG, sizeof(COMPILER_TAG)) != 0)
            {
                fprintf(stderr, "[deko3d] %s is another compiler's; it is made again\n", g_cachePath.c_str());
                fclose(g_cacheFile);
                g_cacheFile = nullptr;
            }
        }

        if (g_cacheFile == nullptr)
        {
            g_cacheFile = fopen(g_cachePath.c_str(), "w+b");
            if (g_cacheFile == nullptr)
            {
                fprintf(stderr, "[deko3d] %s cannot be written; shaders are compiled at every start\n", g_cachePath.c_str());
                return;
            }
            const uint32_t version = 1;
            fwrite("BDKC", 1, 4, g_cacheFile);
            fwrite(&version, sizeof(version), 1, g_cacheFile);
            fwrite(COMPILER_TAG, 1, sizeof(COMPILER_TAG), g_cacheFile);
            fflush(g_cacheFile);
            g_cacheEnd = CACHE_HEAD;
            return;
        }

        // Up to the first record that is not whole (a write the console did not finish); new ones go over it.
        fseek(g_cacheFile, 0, SEEK_END);
        const long length = ftell(g_cacheFile);
        long at = CACHE_HEAD;
        while (at + 16 <= length)
        {
            uint8_t record[16];
            uint64_t key;
            uint32_t size, magic;
            if (fseek(g_cacheFile, at, SEEK_SET) != 0 || fread(record, 1, sizeof(record), g_cacheFile) != sizeof(record))
                break;
            memcpy(&key, record, 8);
            memcpy(&size, record + 8, 4);
            memcpy(&magic, record + 12, 4);
            if (magic != DKSH_MAGIC || size < 64 || size > uint32_t(length - at - 12))
                break;
            g_cacheIndex[key] = { at + 12, size };
            at += 12 + long(size);
        }
        g_cacheEnd = at;
        fprintf(stderr, "[deko3d] %s: %zu shaders, %ld KB\n", g_cachePath.c_str(), g_cacheIndex.size(), length >> 10);
    }

    static bool LookUpShader(uint64_t key, std::vector<uint8_t>& dksh)
    {
        if (const VariantEntry* entry = GetVariants().Find(key); entry != nullptr && GetVariants().Read(*entry, dksh))
            return true;

        std::lock_guard lock(g_cacheMutex);

        if (auto it = g_cacheWaiting.find(key); it != g_cacheWaiting.end())
        {
            dksh = it->second;
            return true;
        }

        auto it = g_cacheIndex.find(key);
        if (it == g_cacheIndex.end() || g_cacheFile == nullptr)
            return false;

        dksh.resize(it->second.second);
        uint32_t magic = 0;
        if (fseek(g_cacheFile, it->second.first, SEEK_SET) != 0 || fread(dksh.data(), 1, dksh.size(), g_cacheFile) != dksh.size() ||
            (memcpy(&magic, dksh.data(), sizeof(magic)), magic != DKSH_MAGIC))
        {
            g_cacheIndex.erase(it);
            return false;
        }
        return true;
    }

    static bool HasShader(uint64_t key)
    {
        if (GetVariants().Find(key) != nullptr)
            return true;

        std::lock_guard lock(g_cacheMutex);
        return g_cacheWaiting.count(key) != 0 || (g_cacheFile != nullptr && g_cacheIndex.count(key) != 0);
    }

    static void StoreShader(uint64_t key, const std::vector<uint8_t>& dksh)
    {
        // Not among the ones made ahead: tools/deko3d/variants.py --merge takes them from the file.
        if (Config::SwitchDeko3DLogMisses)
            fprintf(stderr, "[deko3d] shader variant %016llX compiled here (%zu bytes)\n", (unsigned long long)key, dksh.size());

        std::lock_guard lock(g_cacheMutex);
        if (g_cacheFile != nullptr && g_cacheIndex.count(key) == 0)
            g_cacheWaiting.emplace(key, dksh);
    }

    void SaveShaderCache()
    {
        std::lock_guard lock(g_cacheMutex);
        if (g_cacheFile == nullptr || g_cacheWaiting.empty())
            return;

        fseek(g_cacheFile, g_cacheEnd, SEEK_SET);
        for (auto& [key, dksh] : g_cacheWaiting)
        {
            const uint32_t size = uint32_t(dksh.size());
            if (fwrite(&key, sizeof(key), 1, g_cacheFile) != 1 || fwrite(&size, sizeof(size), 1, g_cacheFile) != 1 ||
                fwrite(dksh.data(), 1, size, g_cacheFile) != size)
            {
                fprintf(stderr, "[deko3d] writing %s failed\n", g_cachePath.c_str());
                break;
            }
            g_cacheIndex[key] = { g_cacheEnd + 12, size };
            g_cacheEnd += 12 + long(size);
        }
        fflush(g_cacheFile);
        std::erase_if(g_cacheWaiting, [](const auto& entry) { return g_cacheIndex.count(entry.first) != 0; });
    }

    // The base's second group of settings (ApplyPlume) and what this port adds to it: the names of SwitchDeko3DGpuPhases, "no" before one
    // turns it off. All of them are read as a command list is recorded, so a phase can change them between two lists.
    struct GpuSwitch
    {
        std::string_view name;
        bool plume::Deko3DOptions::* option;
        bool old; // Off in the phase "old": this port had none of them on before.
    };

    static constexpr GpuSwitch GPU_SWITCHES[] =
    {
        { "precise", &plume::Deko3DOptions::preciseDepthResolve, true },
        { "zmerge", &plume::Deko3DOptions::decompressMerge, true },
        { "stage", &plume::Deko3DOptions::copyStageTracked, true },
        { "depthidle", &plume::Deko3DOptions::depthWriteIdle, true },
        { "leanskip", &plume::Deko3DOptions::leanBarrierSkip, true },
        { "targetwait", &plume::Deko3DOptions::trackedTargetWait, true },
        { "datainval", &plume::Deko3DOptions::dataOnlyInvalidate, true },
        { "readmerge", &plume::Deko3DOptions::readbackMerge, true },
        { "freshdata", &plume::Deko3DOptions::freshComputeConstants, true },
        { "sametargets", &plume::Deko3DOptions::sameTargetsKept, true },
        { "vsinputs", &plume::Deko3DOptions::vsInputMask, true },
        { "srgbkept", &plume::Deko3DOptions::srgbRegisterKept, true },
        { "zculldrop", &plume::Deko3DOptions::zcullFollowsDepth, true },
        { "settled", &plume::Deko3DOptions::settledHandles, true },
        { "cachedcmds", &plume::Deko3DOptions::cachedCommands, false },
        { "tilecache", &plume::Deko3DOptions::tiledCache, false },
        { "lazyz", &plume::Deko3DOptions::lazyDepthResolve, false },
        { "zread", &plume::Deko3DOptions::depthReadCompressed, false },
        { "zbc", &plume::Deko3DOptions::zbcActiveSlots, false },
        { "resolve", &plume::Deko3DOptions::depthResolve, false },
        { "zcull", &plume::Deko3DOptions::testZcull, false },
        { "zcomp", &plume::Deko3DOptions::testZCompression, false },
        { "ring", &plume::Deko3DOptions::testCircularBuffer, false },
        { "balance", &plume::Deko3DOptions::testBalance, false },
        { "zeroconst", &plume::Deko3DOptions::zeroStreamConstant, false },
    };

    static bool SetGpuSwitch(plume::Deko3DOptions& options, std::string_view name)
    {
        for (const bool on : { true, false })
        {
            if (!on)
            {
                if (name.substr(0, 2) != "no")
                    return false;
                name.remove_prefix(2);
            }
            for (const GpuSwitch& s : GPU_SWITCHES)
            {
                if (name == s.name)
                {
                    options.*s.option = on;
                    return true;
                }
            }
        }
        return false;
    }

    static bool g_pushConstants = false; // SwitchDeko3DPushConstants, or the phase's.
    static bool g_constantGroups = false; // SwitchDeko3DConstantGroups, or the phase's.
    static uint32_t g_constantPushes = 1; // A measurement (the phases consttwice and noconst): how often each group is sent.

    // What a draw of the scene or a shadow map costs before its pixels (plume::Deko3DOptions::testDraws; the picture is wrong meanwhile). Each
    // name does what the ones above it do and one thing more, so the difference of two neighbours is that thing's time.
    static uint32_t TestDrawsOf(std::string_view name)
    {
        using O = plume::Deko3DOptions;
        static constexpr std::pair<std::string_view, uint32_t> TESTS[] =
        {
            { "nodraw", O::kTestNoDraw },                              // the state and the constants
            { "onetriangle", O::kTestOneTriangle },                    // + a draw
            { "smallvs", O::kTestNoRaster | O::kTestSmallShader },     // + its indices, a warp for its vertices
            { "noinputs", O::kTestNoRaster | O::kTestNoInputs },       // + its own vertex shader and what that writes
            { "onevertex", O::kTestNoRaster | O::kTestOneVertex },     // + fetching the inputs, all from one place
            { "noraster", O::kTestNoRaster },                          // + from where they are in memory
            { "cullall", O::kTestCullAll },                            // + clipping and culling (base: + triangles' set-up and pixels)
        };
        for (const auto& [test, bits] : TESTS)
        {
            if (name == test)
                return bits;
        }
        return 0;
    }

    bool SetGpuPhase(const std::string& switches)
    {
        static const plume::Deko3DOptions s_base = plume::Deko3DGetOptions();
        plume::Deko3DOptions options = s_base;
        options.testRegisters = true;
        options.diagBarriers = true;
        bool aniso = s_base.anisoMinFilter;
        bool pushConstants = Config::SwitchDeko3DPushConstants;
        bool constantGroups = Config::SwitchDeko3DConstantGroups;
        uint32_t constantPushes = 1;
        bool known = true;
        for (size_t at = 0; at <= switches.size();)
        {
            const size_t end = std::min(switches.find('+', at), switches.size());
            const std::string_view name(switches.data() + at, end - at);
            if (name == "old")
            {
                for (const GpuSwitch& s : GPU_SWITCHES)
                {
                    if (s.old)
                        options.*s.option = false;
                }
                pushConstants = constantGroups = false;
            }
            else if (name == "pushconst" || name == "nopushconst")
                pushConstants = name == "pushconst";
            else if (name == "constgroups" || name == "noconstgroups")
                constantGroups = name == "constgroups";
            else if (name == "settlecheck")
                options.settledDraws = 2; // A test: every draw is prepared, and one that would not have been is compared.
            else if (name == "aniso" || name == "noaniso")
                aniso = name == "aniso";
            else if (name == "tiles")
                options.tiledPasses = 8;
            else if (name == "notiles")
                options.tiledPasses = 0;
            else if (name.size() > 4 && name.substr(0, 4) == "regs" && name.find_first_not_of("0123456789", 4) == name.npos)
                options.testMinRegisters = uint32_t(std::min(atoi(std::string(name.substr(4)).c_str()), 255));
            else if (name == "pswarps64")
                options.testPixelWarps = 64;
            else if (const uint32_t test = TestDrawsOf(name); test != 0)
                options.testDraws |= test;
            else if (name == "consttwice")
                constantPushes = 2;
            else if (name == "noconst")
                constantPushes = 0;
            else if (name == "codefetch" || name == "nocodefetch")
                options.testCodePrefetch = name == "codefetch";
            else if (name != "base" && !SetGpuSwitch(options, name))
                known = false;
            at = end + 1;
        }
        plume::Deko3DSetOptions(options);
        plume::Deko3DSetAnisoMinFilter(aniso);
        g_pushConstants = pushConstants;
        g_constantGroups = constantGroups;
        g_constantPushes = constantPushes;
        return known;
    }

    void PushedConstants::BeginList(plume::RenderDevice* device)
    {
        on = false;
        byGroup = g_constantGroups;
        if (!g_pushConstants || failed)
            return;

        if (buffer == nullptr)
        {
            // Zeros first: what is never sent reads as it would past the end of a block.
            buffer = device->createBuffer(plume::RenderBufferDesc::UploadBuffer(BUFFER_BYTES, plume::RenderBufferFlag::CONSTANT)).release();
            void* const memory = buffer != nullptr ? buffer->map() : nullptr;
            if (memory != nullptr)
            {
                memset(memory, 0, BUFFER_BYTES);
                buffer->unmap();
                address = buffer->getDeviceAddress();
            }
            if (address == 0 || (address & 0xFF) != 0)
            {
                failed = true;
                fprintf(stderr, "[deko3d] no buffer for pushed constants: they are uploaded for each draw\n");
                return;
            }
        }

        // (What the GPU has is what the list before left there, but this asks nothing of that list.)
        changed[0] = changed[1] = ~0ull;
        sharedKnown = false;
        on = true;
    }

    uint32_t PushedConstants::PushGroups(plume::RenderCommandList* commandList, uint32_t at, uint32_t size, const uint8_t* bytes, uint64_t groups)
    {
        uint32_t sent = 0;
        while (groups != 0)
        {
            const uint32_t first = uint32_t(std::countr_zero(groups));
            const uint32_t count = uint32_t(std::countr_one(groups >> first));
            const uint32_t offset = first * GROUP_BYTES;
            const uint32_t length = std::min(count * GROUP_BYTES, size - offset);
            for (uint32_t i = 0; i < g_constantPushes; i++)
                plume::Deko3DPushUniform(commandList, address + at, size, offset, bytes + offset, length);
            sent += length;
            groups = first + count < 64 ? groups & (~0ull << (first + count)) : 0;
        }
        return sent;
    }

    // The groups of the first `bytes` of a block of `size`.
    static uint64_t GroupsOf(uint32_t bytes, uint32_t size)
    {
        const uint32_t count = (std::min(bytes, size) + PushedConstants::GROUP_BYTES - 1) / PushedConstants::GROUP_BYTES;
        return count == 0 ? 0 : ~0ull >> (64 - count);
    }

    uint32_t PushedConstants::Push(plume::RenderCommandList* commandList, const uint32_t* vertex, uint32_t vertexBytes, const uint32_t* pixel,
        uint32_t pixelBytes, const void* shared, bool sharedChanged, bool bind)
    {
        if (bind)
        {
            plume::Deko3DBindUniform(commandList, 0, address + VERTEX_AT, VERTEX_BYTES);
            plume::Deko3DBindUniform(commandList, 1, address + PIXEL_AT, PIXEL_BYTES);
            plume::Deko3DBindUniform(commandList, 2, address + SHARED_AT, SHARED_BYTES);
        }

        uint32_t sent = 0;
        if (const uint64_t groups = changed[0] & GroupsOf(vertexBytes, VERTEX_BYTES); groups != 0)
        {
            changed[0] &= ~groups;
            sent += PushGroups(commandList, VERTEX_AT, VERTEX_BYTES, reinterpret_cast<const uint8_t*>(vertex), groups);
        }
        if (const uint64_t groups = changed[1] & GroupsOf(pixelBytes, PIXEL_BYTES); groups != 0)
        {
            changed[1] &= ~groups;
            sent += PushGroups(commandList, PIXEL_AT, PIXEL_BYTES, reinterpret_cast<const uint8_t*>(pixel), groups);
        }
        if (sharedChanged || !sharedKnown)
        {
            // WholeHandles (tools/deko3d/port_passes.py, pass handle; the upload in video.cpp does the same): the 16 words each of the 2D, 3D
            // and cube textures go out with their slot's sampler, the next 16 words, over the texture's index.
            uint32_t whole[SHARED_BYTES / sizeof(uint32_t)];
            memcpy(whole, shared, SHARED_BYTES);
            for (uint32_t i = 0; i < 48; i++)
                whole[i] |= whole[48 + i % 16];

            const uint8_t* const bytes = reinterpret_cast<const uint8_t*>(whole);
            uint64_t groups = 0;
            for (uint32_t offset = 0; offset < SHARED_BYTES; offset += GROUP_BYTES)
            {
                const uint32_t length = std::min(GROUP_BYTES, SHARED_BYTES - offset);
                if (!sharedKnown || memcmp(sharedHeld + offset, bytes + offset, length) != 0)
                {
                    memcpy(sharedHeld + offset, bytes + offset, length);
                    groups |= 1ull << (offset / GROUP_BYTES);
                }
            }
            sharedKnown = true;
            if (groups != 0)
                sent += PushGroups(commandList, SHARED_AT, SHARED_BYTES, sharedHeld, groups);
        }
        return sent;
    }

    std::unique_ptr<plume::RenderInterface> CreateInterface(const std::filesystem::path& folder)
    {
        plume::SetDeko3DLogCallback([](const char* message)
            {
                // A line for every buffer made: the "blocks:" lines, one in 32, are enough.
                if (strncmp(message, "memory block: buffer", 20) != 0)
                    fprintf(stderr, "[deko3d] %s\n", message);
                os::switch_crash::OnRendererMessage(message);
            });

        // The base's own defaults (app/src/renut_engine/gpu, its commit 4c9b4ee2e), but two: no clock changes while a
        // shader compiles, and a pipeline waits for its own shaders instead of drawing with the variant without
        // specialization constants, which here is another picture (no alpha test, no skinning).
        plume::Deko3DOptions options;
        options.swapchainCompression = false;
        options.maxComputeJobs = 512;
        options.depthCompression = true;
        options.zcull = true;
        options.vsOutputs = true;
        options.mergeBarriers = true;
        options.leanBarriers = true;
        options.asyncVariants = false;
        options.compileWaitBoost = false;
        options.compilePriority = 0x3E;
        options.backgroundCompileShare = 100;
        options.fastFirstCompile = true;
        options.discardClears = true;
        options.compileRecheck = true;
        options.rawInputsNoWait = true;
        options.genericDropsWide = true;
        options.depthResolve = true;
        options.depthResolveLazy = true;
        options.sunkClears = true;
        options.logMisses = Config::SwitchDeko3DLogMisses;

        // The base's second group (its sasrt_gpu_round.cpp, ApplyPlume), a key each, and what this port's own barriers need for it.
        // Not taken: trackedImageInvalidate (a washed-out menu on the base's console, off there) and trackedReadWait, which needs it (and
        // every draw of the game samples through handles, so neither could leave anything out here); coveredClears, which
        // SwitchSkipOverwrittenClears does for this renderer; copyRunBarriers (colour fringes in Blur, off there).
        options.preciseDepthResolve = Config::SwitchDeko3DPreciseDepthResolve;
        options.decompressMerge = Config::SwitchDeko3DDecompressMerge;
        options.copyStageTracked = Config::SwitchDeko3DCopyStageTracked;
        options.depthWriteIdle = Config::SwitchDeko3DDepthWriteIdle;
        options.leanBarrierSkip = Config::SwitchDeko3DLeanBarrierSkip;
        options.trackedTargetWait = Config::SwitchDeko3DTrackedTargetWait;
        options.dataOnlyInvalidate = Config::SwitchDeko3DDataOnlyInvalidate;
        options.readbackMerge = Config::SwitchDeko3DReadbackMerge;
        options.freshComputeConstants = Config::SwitchDeko3DFreshComputeConstants;
        options.sameTargetsKept = Config::SwitchDeko3DSameTargetsKept;
        options.vsInputMask = Config::SwitchDeko3DVertexInputMask;
        options.preciseStencilWrite = Config::SwitchDeko3DPreciseStencilWrite;
        options.blendWordsNeeded = Config::SwitchDeko3DBlendWordsNeeded;
        options.srgbRegisterKept = Config::SwitchDeko3DSrgbRegisterKept;
        options.zcullFollowsDepth = Config::SwitchDeko3DZcullFollowsDepth;
        options.settledHandles = Config::SwitchDeko3DSettledHandles;
        options.zeroStreamConstant = Config::SwitchDeko3DZeroStreamConstant;
        g_pushConstants = Config::SwitchDeko3DPushConstants;
        g_constantGroups = Config::SwitchDeko3DConstantGroups;
        options.cachedCommands = Config::SwitchDeko3DCachedCommands;
        options.sunkStencil = Config::SwitchDeko3DSunkStencil;
        options.tiledCache = Config::SwitchDeko3DTiledCache;
        options.tiledPasses = uint32_t(std::clamp<int32_t>(Config::SwitchDeko3DTiledPasses, 0, 10000));
        options.lazyDepthResolve = Config::SwitchDeko3DLazyDepthResolve;
        options.depthReadCompressed = Config::SwitchDeko3DDepthReadCompressed;
        options.zbcActiveSlots = Config::SwitchDeko3DZbcActiveSlots;
        if (Config::SwitchDeko3DShaderOrder)  // uam patch 44
            options.uamFlags2 |= 16777216u;
        if (Config::SwitchDeko3DBarrierHandOut)  // uam patch 45
            options.uamFlags2 |= 33554432u;
        if (Config::SwitchDeko3DSharedCoordinates)  // uam patch 46
            options.uamFlags2 |= 67108864u | 134217728u;
        plume::Deko3DSetOptions(options);

        std::error_code ec;
        std::filesystem::create_directories(folder / "cache", ec);
        g_cachePath = (folder / "cache" / "deko3d_shaders.bin").string();
        OpenShaderCache();
        fprintf(stderr, "[deko3d] %u shaders, %u variants compiled ahead\n", GetPackage().count, GetVariants().count);
        plume::SetDeko3DShaderCacheContains(HasShader);
        plume::SetDeko3DShaderCache(LookUpShader, StoreShader);

        auto renderInterface = plume::CreateDeko3DInterface();
        plume::Deko3DSetGpuRegion(true);
        plume::Deko3DSetBufferPool(Config::SwitchDeko3DBufferPool);
        plume::Deko3DSetTargetBlockCacheMb(uint32_t(std::clamp<int32_t>(Config::SwitchDeko3DTargetCacheMb, 0, 512)));
        plume::Deko3DSetVertexBufferDedupe(true);
        plume::Deko3DSetTextureSkip(true);
        return renderInterface;
    }
}
