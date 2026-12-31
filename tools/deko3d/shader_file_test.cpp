// Tests UnleashedRecomp/gpu/shader_file.cpp on a PC with a whole unleashed_shaders.bin (tools/deko3d/shader_file.py):
//     clang++ -std=c++20 -O2 -IUnleashedRecomp -I<xxHash> -DXXH_INLINE_ALL tools/deko3d/shader_file_test.cpp UnleashedRecomp/gpu/shader_file.cpp -o shader_file_test
//     shader_file_test <file> <tools' number, hexadecimal> <a folder for its own files>
// The whole file is taken; one that is missing, empty, cut short, longer, of another version, compiler or tools, or has one wrong byte
// anywhere (200 places, and every byte of the header) is refused with the right state.
#include <gpu/shader_file.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <xxhash.h>

using namespace shader_file;

static int g_bad;
static std::string g_path;
static uint64_t g_chain;
static constexpr char COMPILER[16] = "uam110-sw8-bnxA";

static const char* Name(State state)
{
    constexpr const char* NAMES[] = { "good", "missing", "unreadable", "damaged", "other version" };
    return NAMES[int(state)];
}

static void Expect(const char* what, State wanted, const std::string& path, bool quiet = false)
{
    Contents contents;
    std::string why;
    const State state = Load(path.c_str(), COMPILER, g_chain, contents, why);
    const bool good = state == wanted && (state == State::Good) == (contents.rows != nullptr) && (state == State::Good) == why.empty();
    g_bad += !good;
    if (!good || !quiet)
        printf("%s %-34s %s (%s)\n", good ? "ok  " : "BAD ", what, Name(state), why.c_str());
}

static void Write(const std::vector<uint8_t>& data)
{
    FILE* file = fopen(g_path.c_str(), "wb");
    fwrite(data.data(), 1, data.size(), file);
    fclose(file);
}

static void Seal(std::vector<uint8_t>& data) // The header's own check sum made right again.
{
    const uint64_t hash = XXH3_64bits(data.data(), offsetof(ShaderFileHeader, headHash));
    memcpy(data.data() + offsetof(ShaderFileHeader, headHash), &hash, 8);
}

int main(int argc, char** argv)
{
    if (argc != 4)
        return 2;
    g_chain = strtoull(argv[2], nullptr, 16);
    g_path = std::string(argv[3]) + "/shader_file_test.bin";
    std::vector<uint8_t> whole;
    if (FILE* file = fopen(argv[1], "rb"))
    {
        fseek(file, 0, SEEK_END);
        whole.resize(size_t(ftell(file)));
        fseek(file, 0, SEEK_SET);
        if (fread(whole.data(), 1, whole.size(), file) != whole.size())
            return 2;
        fclose(file);
    }
    if (whole.size() < 1000)
        return 2;

    Expect("the whole file", State::Good, argv[1]);
    Expect("no file", State::Missing, g_path + ".none");
    Write({});
    Expect("an empty file", State::Damaged, g_path);
    Write({ whole.begin(), whole.begin() + 40 });
    Expect("half a header", State::Damaged, g_path);
    Write({ whole.begin(), whole.end() - 1 });
    Expect("one byte short", State::Damaged, g_path);
    Write({ whole.begin(), whole.begin() + ptrdiff_t(whole.size() / 2) });
    Expect("half the file", State::Damaged, g_path);
    auto data = whole;
    data.push_back(0);
    Write(data);
    Expect("one byte too many", State::Damaged, g_path);

    data = whole, data[4] = 9, Seal(data), Write(data);
    Expect("another format", State::OtherVersion, g_path);
    data = whole, data[22] = 'Z', Seal(data), Write(data);
    Expect("another compiler", State::OtherVersion, g_path);
    data = whole, data[24] ^= 1, Seal(data), Write(data);
    Expect("other tools", State::OtherVersion, g_path);

    for (size_t i = 0; i < sizeof(ShaderFileHeader); i++)
    {
        data = whole, data[i] ^= 0x10, Write(data);
        Expect(("header byte " + std::to_string(i)).c_str(), State::Damaged, g_path, true);
    }
    srand(1);
    for (int i = 0; i < 200; i++)
    {
        const size_t at = sizeof(ShaderFileHeader) + (size_t(rand()) << 15 ^ size_t(rand())) % (whole.size() - sizeof(ShaderFileHeader));
        data = whole, data[at] ^= uint8_t(1 + rand() % 255), Write(data);
        Expect(("byte " + std::to_string(at)).c_str(), State::Damaged, g_path, true);
    }
    remove(g_path.c_str());
    printf("%d wrong\n", g_bad);
    return g_bad != 0;
}
