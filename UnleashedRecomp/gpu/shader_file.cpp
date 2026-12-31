#include "shader_file.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include <xxhash.h>

namespace shader_file
{
    namespace
    {
        uint32_t U32(const uint8_t* at)
        {
            uint32_t value;
            memcpy(&value, at, sizeof(value));
            return value;
        }

        uint64_t U64(const uint8_t* at)
        {
            uint64_t value;
            memcpy(&value, at, sizeof(value));
            return value;
        }

        // Whether [offset, offset + bytes) is inside `whole` bytes.
        bool Inside(uint64_t offset, uint64_t bytes, uint64_t whole)
        {
            return offset <= whole && bytes <= whole - offset;
        }

        // A package (deko3d_shaders.bin: magic "URDK", 64 bytes an entry; deko3d_variants.bin: "URDV", 24): its table sorted and all of its
        // pieces inside it. The check sum has said that these are the writer's bytes; this is against a writer that made a mistake.
        bool Package(const uint8_t* data, uint64_t bytes, const char* magic, uint32_t version, size_t entryBytes, bool emptyAllowed)
        {
            if (bytes < 32 || memcmp(data, magic, 4) != 0 || U32(data + 4) != version)
                return false;
            const uint64_t count = U32(data + 8), dictionary = U32(data + 12), table = U32(data + 16), body = U32(data + 20);
            if ((count == 0 && !emptyAllowed) || !Inside(32, dictionary, bytes) || table % 8 != 0 || !Inside(table, count * entryBytes, bytes) || body > bytes)
                return false;
            uint64_t before = 0;
            for (uint64_t i = 0; i < count; i++)
            {
                const uint8_t* entry = data + table + i * entryBytes;
                const uint64_t key = U64(entry);
                const uint64_t frames = uint64_t(U32(entry + 12)) + (entryBytes == 64 ? U32(entry + 16) : 0);
                if ((i != 0 && key <= before) || !Inside(U32(entry + 8), frames, bytes - body))
                    return false;
                before = key;
            }
            return true;
        }

        // The renderer looks these up by name and takes for granted that they are there (video.cpp, FindShaderCacheEntry(0x...)).
        constexpr uint64_t NEEDED[] = { 0x4620B236DC38100C, 0x689AA3140AB9EBAA, 0x8E4BB23465BD909E, 0x99DC3F27E402700D, 0xBBDB735BEACC8F41,
            0xDD4FA7BB53876300, 0xE2ECA594590DDE8B };

        bool Rows(const Contents& contents)
        {
            size_t needed = 0;
            const uint8_t* table = contents.shaders + U32(contents.shaders + 16);
            if (contents.rowCount != U32(contents.shaders + 8))
                return false;
            for (uint32_t i = 0; i < contents.rowCount; i++)
            {
                const uint64_t hash = contents.rows[i].hash;
                if (hash != U64(table + size_t(i) * 64)) // (which is sorted)
                    return false;
                needed += needed < std::size(NEEDED) && hash == NEEDED[needed];
            }
            return needed == std::size(NEEDED);
        }
    }

    State Load(const char* path, const char* compiler, uint64_t chain, Contents& contents, std::string& why)
    {
        FILE* file = fopen(path, "rb");
        if (file == nullptr)
        {
            why = std::string("cannot be opened: ") + strerror(errno);
            return errno == ENOENT ? State::Missing : State::Unreadable;
        }

        const auto fail = [&](State state, const char* text)
            {
                why = text;
                fclose(file);
                return state;
            };

        ShaderFileHeader header;
        if (fread(&header, 1, sizeof(header), file) != sizeof(header))
            return fail(ferror(file) ? State::Unreadable : State::Damaged, "its header is cut short");
        if (memcmp(header.magic, "URSF", 4) != 0)
            return fail(State::Damaged, "it is not a shader file");
        if (header.headHash != XXH3_64bits(&header, offsetof(ShaderFileHeader, headHash)))
            return fail(State::Damaged, "its header's check sum is wrong");
        if (header.version != VERSION)
            return fail(State::OtherVersion, "another version of the format");
        if (strncmp(header.compiler, compiler, sizeof(header.compiler)) != 0)
            return fail(State::OtherVersion, "its variants are another shader compiler's");
        if (header.chain != chain)
            return fail(State::OtherVersion, "its shaders were made by another version of the port's tools");
        if (header.fileBytes <= sizeof(header) || header.fileBytes > (uint64_t(512) << 20))
            return fail(State::Damaged, "its size makes no sense");
        if (fseek(file, 0, SEEK_END) != 0 || uint64_t(ftell(file)) != header.fileBytes || fseek(file, 0, SEEK_SET) != 0)
            return fail(State::Damaged, "it does not have the size it had when it was made");

        const size_t bytes = size_t(header.fileBytes);
        auto* data = static_cast<uint8_t*>(std::malloc(bytes)); // (at a multiple of 16; for as long as the game runs)
        if (data == nullptr)
            return fail(State::Unreadable, "there is no memory for it");
        if (fread(data, 1, bytes, file) != bytes)
        {
            std::free(data);
            return fail(State::Unreadable, "the card did not give all of it");
        }
        fclose(file);

        const auto damaged = [&](const char* text)
            {
                why = text;
                std::free(data);
                return State::Damaged;
            };
        if (XXH3_64bits(data + sizeof(header), bytes - sizeof(header)) != header.bodyHash)
            return damaged("its check sum is wrong");
        if (header.rowOffset % 16 != 0 || header.shadersOffset % 16 != 0 || header.variantsOffset % 16 != 0 ||
            !Inside(header.rowOffset, uint64_t(header.rowCount) * sizeof(ShaderFileRow), bytes) || !Inside(header.shadersOffset, header.shadersBytes, bytes) ||
            !Inside(header.variantsOffset, header.variantsBytes, bytes) ||
            !Package(data + header.shadersOffset, header.shadersBytes, "URDK", 3, 64, false) ||
            !Package(data + header.variantsOffset, header.variantsBytes, "URDV", 1, 24, true))
            return damaged("its parts do not fit together");

        Contents made;
        made.rows = reinterpret_cast<const ShaderFileRow*>(data + header.rowOffset);
        made.rowCount = header.rowCount;
        made.shaders = data + header.shadersOffset;
        made.variants = data + header.variantsOffset;
        if (!Rows(made))
            return damaged("shaders are missing in it");
        contents = made;
        why.clear();
        return State::Good;
    }
}
