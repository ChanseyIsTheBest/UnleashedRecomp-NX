// Checks UnleashedRecomp/gpu/draw_bounds.h on made-up meshes, bones and cameras: a draw that it leaves out must have every vertex outside the
// same plane, computed as the shader does it (single precision, with and without fused products, bones first) and in double precision; what
// cannot be told must be drawn. It also says how many of the draws that are outside it finds.
//     g++ -std=c++20 -O2 -I UnleashedRecomp/gpu tools/deko3d/draw_bounds_test.cpp -o t && ./t [rounds]
#include "draw_bounds.h"

#include <bit>
#include <cstdio>
#include <cstdlib>
#include <random>

namespace B = draw_bounds;

static std::mt19937_64 g_random(7);
static double Unit() { return double(g_random() >> 11) / double(1ull << 53); }
static double Spread(double size) { return (Unit() * 2 - 1) * size; }
static uint32_t Pick(uint32_t count) { return uint32_t(g_random() % count); }

struct Camera
{
    float constants[256][4]{};
    float half[2]{};
    bool reverse = false;
};

// Four columns: a turn, a size and a place.
static void Placement(float (*to)[4], double size, double far)
{
    double q[4], n = 0;
    for (auto& x : q)
    {
        x = Spread(1);
        n += x * x;
    }
    n = 1 / std::sqrt(n);
    const double w = q[0] * n, x = q[1] * n, y = q[2] * n, z = q[3] * n;
    const double m[3][3] = { { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) }, { 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
        { 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) } };
    for (int column = 0; column < 3; column++)
        for (int row = 0; row < 3; row++)
            to[column][row] = float(m[row][column] * size);
    for (int row = 0; row < 3; row++)
        to[3][row] = float(Spread(far));
    to[0][3] = to[1][3] = to[2][3] = 0;
    to[3][3] = 1;
}

template<typename T, bool FUSED>
static T Add(T sum, T a, T b)
{
    return FUSED ? std::fma(a, b, sum) : T(sum + T(a * b));
}

template<typename T, bool FUSED>
static void Through(const float (*columns)[4], T (&v)[4])
{
    T to[4];
    for (int row = 0; row < 4; row++)
    {
        T sum = T(columns[3][row]) * v[3];
        for (int column = 2; column >= 0; column--)
            sum = Add<T, FUSED>(sum, T(columns[column][row]), v[column]);
        to[row] = sum;
    }
    std::copy(to, to + 4, v);
}

// The planes a vertex is outside of, as Outside() numbers them; what is not beyond a doubt inside or outside is inside.
template<typename T, bool FUSED>
static uint32_t Planes(const Camera& camera, const float* position, const uint8_t* bones, const uint8_t* weights, bool skinned)
{
    T v[4] = { T(position[0]), T(position[1]), T(position[2]), 1 };
    if (skinned)
    {
        T w[4] = { T(float(weights[0]) / 255.0f), T(float(weights[1]) / 255.0f), T(float(weights[2]) / 255.0f), 0 };
        if constexpr (sizeof(T) == 8)
            for (int k = 0; k < 3; k++)
                w[k] = T(weights[k]) / 255;
        w[3] = 1 - (w[2] + (w[1] + w[0]));
        T to[3];
        for (int row = 0; row < 3; row++)
        {
            T blended[4]{};
            for (int k = 0; k < 4; k++)
                for (int column = 0; column < 4; column++)
                    blended[column] = Add<T, FUSED>(blended[column], w[k], bones[k] < B::PALETTE_BONES ? T(camera.constants[B::PALETTE + bones[k] * 3 + row][column]) : T(0));
            T sum = blended[3] * v[3];
            for (int column = 2; column >= 0; column--)
                sum = Add<T, FUSED>(sum, blended[column], v[column]);
            to[row] = sum;
        }
        std::copy(to, to + 3, v);
    }
    Through<T, FUSED>(camera.constants + 8, v);
    Through<T, FUSED>(camera.constants + 4, v);
    if (camera.reverse)
    {
        float reversed[4][4];
        for (int column = 0; column < 4; column++)
        {
            std::copy(camera.constants[column], camera.constants[column] + 4, reversed[column]);
            reversed[column][2] = -camera.constants[column][2] + camera.constants[column][3];
        }
        Through<T, FUSED>(reversed, v);
    }
    else
    {
        Through<T, FUSED>(camera.constants, v);
    }
    v[0] = Add<T, FUSED>(v[0], T(camera.half[0]), v[3]);
    v[1] = Add<T, FUSED>(v[1], T(camera.half[1]), v[3]);
    const uint32_t near = v[2] < 0, far = v[2] > v[3];
    return uint32_t(v[0] > v[3]) | uint32_t(v[1] > v[3]) << 1 | (camera.reverse ? near : far) << 2 | uint32_t(v[0] < -v[3]) << 4 |
        uint32_t(v[1] < -v[3]) << 5 | (camera.reverse ? far : near) << 6 | uint32_t(v[3] < 0) << 7;
}

// A matrix as the game has it: 16 numbers, big endian.
static void ToGuest(const float (*rows)[4], uint32_t (&to)[16])
{
    for (int i = 0; i < 16; i++)
        to[i] = B::Swap(std::bit_cast<uint32_t>(rows[i / 4][i % 4]));
}

// The game's walk (gpu/unseen_walk.inl): the parts taken to the world, their bones first, then one box against the planes, for a view that
// is moved by up to `shift` times the half pixel.
static uint32_t Walk(const Camera& camera, const std::vector<B::Part>& parts, bool skinned, float shift)
{
    uint32_t words[16];
    ToGuest(camera.constants + 8, words);
    const auto placing = B::Placing::FromGuest(words);
    if (!placing.Affine())
        return 0;
    B::BoxUnion whole;
    B::TurnedBox box;
    if (skinned)
    {
        for (const B::Part& part : parts)
        {
            float rows[4][4];
            for (int row = 0; row < 3; row++)
                for (int column = 0; column < 4; column++)
                    rows[column][row] = camera.constants[B::PALETTE + part.bone * 3 + row][column];
            for (auto& row : rows)
                row[3] = float(Spread(5)); // (Not looked at.)
            ToGuest(rows, words);
            whole.Add(B::Placing::FromGuest(words).Of(part.box.centre, part.box.extent), part.moves);
        }
        if (!whole.any)
            return 0;
        box = placing.Turned(whole.Whole());
    }
    else
    {
        const auto& own = parts[0].box;
        const B::V4 centre = { own.centre[0], own.centre[1], own.centre[2], 0 }, extent = { own.extent[0], own.extent[1], own.extent[2], 0 };
        box = placing.Turned(B::WorldBox{ centre, extent, B::Abs(centre) + extent });
    }
    const B::Planes still(B::View(camera.constants[0], 0, 0)), moved(B::View(camera.constants[0], camera.half[0] * shift, camera.half[1] * shift));
    const auto place = still.Of(box.centre);
    const uint32_t planes = still.Outside(place, box.axis, box.size);
    if (place.Inside())
    {
        if (planes != 0)
            printf("a box round a point inside is outside of %02X\n", planes), std::exit(3);
        return 0;
    }
    return planes != 0 ? planes & moved.Outside(moved.Of(box.centre), box.axis, box.size) : 0;
}

int main(int count, char** arguments)
{
    const uint32_t rounds = count > 1 ? uint32_t(atoi(arguments[1])) : 200000;
    uint64_t wrong = 0, out = 0, found = 0, touching = 0, bonesOut = 0, bonesFound = 0, empty = 0;
    uint64_t refused[B::REFUSALS]{}, walked = 0, walkedAlone = 0, walkedEdge = 0;
    std::vector<B::Part> parts;
    std::vector<uint8_t> seen;
    uint32_t range = 0;

    for (uint32_t round = 0; round < rounds; round++)
    {
        Camera camera;
        const bool skinned = Pick(2), perspective = Pick(3) != 0, strip = Pick(2);
        const double world = std::pow(10.0, Spread(2) + 2), size = world * std::pow(10.0, -Unit() * 3);

        // The camera.
        if (perspective)
        {
            const double nearest = world * std::pow(10.0, -1 - Unit() * 3), furthest = world * (1 + Unit() * 9), tall = 1 / std::tan(0.2 + Unit());
            camera.constants[0][0] = float(tall / 1.78);
            camera.constants[1][1] = float(tall);
            camera.constants[2][2] = float(furthest / (nearest - furthest));
            camera.constants[2][3] = -1;
            camera.constants[3][2] = float(nearest * furthest / (nearest - furthest));
        }
        else
        {
            for (int i = 0; i < 3; i++)
                camera.constants[i][i] = float((i == 2 ? -1 : 1) / (world * (0.1 + Unit())));
            camera.constants[3][0] = float(Spread(0.5));
            camera.constants[3][1] = float(Spread(0.5));
            camera.constants[3][2] = float(Unit());
            camera.constants[3][3] = 1;
        }
        camera.reverse = Pick(2);
        camera.half[0] = float(Spread(1.0 / 1280));
        camera.half[1] = float(Spread(1.0 / 720));
        Placement(camera.constants + 4, 1, world * (Pick(2) ? 1 : 30));
        Placement(camera.constants + 8, std::pow(10.0, Spread(0.5)), world * (Pick(2) ? 1 : 30));

        // Bones: as a body has them, near each other.
        const uint32_t bones = 1 + Pick(B::PALETTE_BONES);
        for (uint32_t bone = 0; bone < B::PALETTE_BONES; bone++)
        {
            float columns[4][4];
            Placement(columns, 1, size);
            for (int row = 0; row < 3; row++)
                for (int column = 0; column < 4; column++)
                    camera.constants[B::PALETTE + bone * 3 + row][column] = columns[column][row];
        }

        // The mesh, big endian: other words between its attributes. `gaps`: the places that a vertex does not use name no bone (as the
        // game's models, which have 255 there).
        const uint32_t gaps = Pick(3);
        const uint32_t vertices = 3 + Pick(60), strideWords = 5 + Pick(8), base = Pick(4), offsets = Pick(strideWords - 4);
        std::vector<uint32_t> stream((base + vertices) * strideWords);
        for (auto& word : stream)
            word = uint32_t(g_random());
        struct Vertex
        {
            float position[3];
            uint8_t bones[4], weights[4];
        };
        std::vector<Vertex> plain(vertices);
        const double middle[3] = { Spread(world), Spread(world), Spread(world) };
        for (uint32_t i = 0; i < vertices; i++)
        {
            Vertex& vertex = plain[i];
            uint32_t* const words = stream.data() + (base + i) * strideWords + offsets;
            int left = 255;
            for (int k = 0; k < 3; k++)
            {
                vertex.position[k] = float(middle[k] + Spread(size));
                vertex.weights[k] = uint8_t(Pick(3) ? Pick(left + 1) : k == 0 ? left : 0);
                left -= vertex.weights[k];
                uint32_t word;
                memcpy(&word, &vertex.position[k], 4);
                words[k] = B::Swap(word);
            }
            vertex.weights[3] = uint8_t(g_random());
            uint32_t boneWord = 0, weightWord = 0;
            for (int k = 0; k < 4; k++)
            {
                vertex.bones[k] = uint8_t(Pick(bones));
                if (gaps != 0 && (k < 3 ? vertex.weights[k] : left) == 0)
                {
                    vertex.bones[k] = uint8_t(gaps == 1 ? 255 : B::PALETTE_BONES + Pick(256 - B::PALETTE_BONES));
                    empty += skinned;
                }
                boneWord |= uint32_t(vertex.bones[k]) << (k * 8);
                weightWord |= uint32_t(vertex.weights[k]) << (k * 8);
            }
            words[3] = B::Swap(boneWord);
            words[4] = B::Swap(weightWord);
        }
        std::vector<uint16_t> indices(3 + Pick(200));
        std::vector<uint32_t> used;
        for (auto& index : indices)
        {
            if (strip && Pick(10) == 0 && !used.empty())
            {
                index = B::STRIP_END;
                continue;
            }
            used.push_back(Pick(vertices));
            index = B::Swap(uint16_t(used.back()));
        }

        B::Source source;
        source.vertices = stream.data();
        source.vertexBytes = stream.size() * 4;
        source.stride = strideWords * 4;
        source.position = offsets * 4;
        if (skinned)
        {
            source.bones = (offsets + 3) * 4;
            source.weights = (offsets + 4) * 4;
        }
        source.indices = indices.data();
        source.indexCount = uint32_t(indices.size());
        source.baseVertex = int32_t(base);
        source.strip = strip;

        const auto [leastUsed, mostUsed] = std::minmax_element(used.begin(), used.end());
        if (const uint32_t why = B::Build(source, parts, seen, range); why != B::TAKEN || range != *mostUsed - *leastUsed + 1)
        {
            wrong++;
            printf("round %u: refused (%u), or %u vertices\n", round, why, range);
            continue;
        }

        // What must be refused.
        {
            std::vector<B::Part> none;
            B::Source bad = source;
            const uint32_t kind = 1 + Pick(B::REFUSALS - 1), number = used[Pick(uint32_t(used.size()))], vertex = (base + number) * strideWords + offsets;
            std::vector<uint32_t> copy = stream;
            std::vector<uint16_t> list = indices;
            bad.vertices = copy.data();
            bad.indices = list.data();
            uint32_t expected = kind;
            switch (kind)
            {
            case B::LAYOUT:
                if (Pick(2))
                    bad.stride = Pick(2) ? 0 : bad.stride + 2;
                else
                    (skinned && Pick(2) ? Pick(2) ? bad.bones : bad.weights : bad.position) = bad.stride - (Pick(2) && !skinned ? 8 : 1);
                break;
            case B::RANGE:
                if (Pick(2))
                    bad.vertices = nullptr;
                else
                    bad.indexCount = Pick(3);
                break;
            case B::LIST_END:
                bad.strip = false;
                list[Pick(uint32_t(list.size()))] = B::STRIP_END;
                break;
            case B::OUTSIDE:
                if (Pick(2))
                    bad.vertexBytes = (base + *mostUsed + 1) * strideWords * 4 - 4;
                else
                    bad.baseVertex = -int32_t(*leastUsed) - 1;
                break;
            case B::NUMBER:
                copy[vertex + Pick(3)] = B::Swap(uint32_t(Pick(2) ? 0x7FC00000 : 0xFF800000));
                break;
            case B::BONE:
            {
                // In a place that has a weight.
                const Vertex& at = plain[number];
                uint32_t place = Pick(4);
                while ((place < 3 ? at.weights[place] : 255 - at.weights[0] - at.weights[1] - at.weights[2]) == 0)
                    place = (place + 1) % 4;
                const uint32_t bone = Pick(2) ? 255 : B::PALETTE_BONES;
                copy[vertex + 3] = B::Swap((B::Swap(copy[vertex + 3]) & ~(0xFFu << (place * 8))) | bone << (place * 8));
                break;
            }
            case B::WEIGHT:
                copy[vertex + 4] = B::Swap(uint32_t(0x00018080));
                break;
            default: // (The type is the caller's.)
                expected = B::RANGE;
                bad.indices = nullptr;
                break;
            }
            if ((kind == B::BONE || kind == B::WEIGHT) && !skinned)
                expected = B::TAKEN;
            const uint32_t why = B::Build(bad, none, seen, range);
            // (Another vertex may come first, and have a bone's place that the new weights use.)
            if (why != expected && !(kind == B::WEIGHT && why == B::BONE))
            {
                wrong++;
                printf("round %u: refused for %u, not %u\n", round, why, expected);
            }
            refused[why]++;
        }

        const B::Map view = B::View(camera.constants[0], camera.half[0], camera.half[1]);
        const uint32_t planes = B::Outside(view, camera.constants[0], parts.data(), uint32_t(parts.size()), skinned);

        uint32_t all = 0xFF, single = 0xFF, fused = 0xFF;
        for (uint32_t i : used)
        {
            const Vertex& vertex = plain[i];
            all &= Planes<double, false>(camera, vertex.position, vertex.bones, vertex.weights, skinned);
            single &= Planes<float, false>(camera, vertex.position, vertex.bones, vertex.weights, skinned);
            fused &= Planes<float, true>(camera, vertex.position, vertex.bones, vertex.weights, skinned);
        }
        if ((planes & ~(all & single & fused)) != 0)
        {
            wrong++;
            printf("round %u: %02X left out, %02X %02X %02X are\n", round, planes, all, single, fused);
        }
        const uint32_t walk = Walk(camera, parts, skinned, 1.0f + float(Unit()) * 3);
        if ((walk & ~(all & single & fused)) != 0)
        {
            wrong++;
            printf("round %u: %02X left out by the walk, %02X %02X %02X are\n", round, walk, all, single, fused);
        }
        walked += walk != 0;
        walkedAlone += walk != 0 && planes == 0;
        (skinned ? bonesOut : out) += all != 0;
        (skinned ? bonesFound : found) += planes != 0;
        touching += (single ^ fused) != 0 || (single ^ all) != 0;

        // A number that is none, in anything it reads: drawn.
        if (planes != 0)
        {
            const uint32_t at = Pick(3), number = Pick(2);
            const uint32_t row = at == 0 ? Pick(12) : at == 1 && skinned ? B::PALETTE + parts[Pick(uint32_t(parts.size()))].bone * 3 + Pick(3) : 8 + Pick(4);
            camera.constants[row][Pick(4)] = number ? NAN : INFINITY;
            if (const uint32_t say = Walk(camera, parts, skinned, 4); say != 0)
            {
                uint32_t still = 0xFF;
                for (uint32_t i : used)
                    still &= Planes<double, false>(camera, plain[i].position, plain[i].bones, plain[i].weights, skinned);
                if ((say & ~still) != 0)
                {
                    wrong++;
                    printf("round %u: left out by the walk with a %f at c%u\n", round, number ? NAN : INFINITY, row);
                }
            }
            if (B::Outside(B::View(camera.constants[0], camera.half[0], camera.half[1]), camera.constants[0], parts.data(), uint32_t(parts.size()), skinned) != 0)
            {
                // A plane that does not read it may still say so (w, of a camera without perspective): then it must be right.
                uint32_t still = 0xFF;
                for (uint32_t i : used)
                    still &= Planes<double, false>(camera, plain[i].position, plain[i].bones, plain[i].weights, skinned);
                if ((B::Outside(B::View(camera.constants[0], camera.half[0], camera.half[1]), camera.constants[0], parts.data(), uint32_t(parts.size()), skinned) & ~still) != 0)
                {
                    wrong++;
                    printf("round %u: left out with a %f at c%u\n", round, number ? NAN : INFINITY, row);
                }
            }
        }
    }

    // On the planes themselves: a box that ends just there, seen by a camera that is far from the world's middle.
    uint64_t close = 0, closeOut = 0;
    for (uint32_t round = 0; round < rounds; round++)
    {
        Camera camera;
        for (int i = 0; i < 3; i++)
            camera.constants[i][i] = 1;
        camera.constants[3][3] = 1;
        for (int i = 0; i < 4; i++)
            camera.constants[4 + i][i] = camera.constants[8 + i][i] = 1;
        const float place = float(std::pow(10.0, Unit() * 5));
        camera.constants[7][0] = -place;
        camera.constants[11][0] = place;
        const float edge = -1.0f - float(std::pow(10.0, -Unit() * 8));
        Camera& c = camera;
        const uint32_t words[9] = { B::Swap(std::bit_cast<uint32_t>(edge)), 0, B::Swap(0x3F000000u), B::Swap(std::bit_cast<uint32_t>(edge - 1)), 0, B::Swap(0x3F000000u),
            B::Swap(std::bit_cast<uint32_t>(edge)), B::Swap(0x3F000000u), B::Swap(0x3F000000u) };
        const uint16_t indices[3] = { 0, B::Swap(uint16_t(1)), B::Swap(uint16_t(2)) };
        B::Source source;
        source.vertices = words;
        source.vertexBytes = sizeof(words);
        source.stride = 12;
        source.position = 0;
        source.indices = indices;
        source.indexCount = 3;
        if (B::Build(source, parts, seen, range) != B::TAKEN)
            return 2;
        const uint32_t planes = B::Outside(B::View(c.constants[0], 0, 0), c.constants[0], parts.data(), uint32_t(parts.size()), false);
        uint32_t single = 0xFF;
        for (int i = 0; i < 3; i++)
        {
            float position[3];
            for (int k = 0; k < 3; k++)
                position[k] = std::bit_cast<float>(B::Swap(words[i * 3 + k]));
            single &= Planes<float, false>(c, position, nullptr, nullptr, false) & Planes<float, true>(c, position, nullptr, nullptr, false);
        }
        const uint32_t walk = Walk(c, parts, false, 1);
        walkedEdge += walk != 0;
        if ((walk & ~single) != 0)
        {
            wrong++;
            printf("edge %.9g at %g: %02X left out by the walk, %02X are\n", edge, place, walk, single);
        }
        close += single != 0;
        closeOut += planes != 0;
        if ((planes & ~single) != 0)
        {
            wrong++;
            printf("edge %.9g at %g: %02X left out, %02X are\n", edge, place, planes, single);
        }
    }

    // The check's reading of a counter: two reports of 16 bytes that a frame leaves, of which any may still be the last frame's of the slot or
    // not be written at all.
    uint64_t readings[4]{};
    for (uint32_t round = 0; round < rounds; round++)
    {
        const uint64_t start = g_random() >> 20, frame = 1 + Pick(20000000), given = Pick(4) == 0 ? 1 + Pick(1000) : 0;
        const B::Report old = { start, 1000 }, before = { start + frame, 2000 }, after = { start + frame + given, 2000 + uint64_t(Pick(3)) }, none;
        const uint32_t kind = Pick(5);
        const B::Report first = kind == 1 ? none : before, last = kind == 1 || kind == 2 ? none : kind == 3 ? old : kind == 4 ? B::Report{ given, after.time } : after;
        const B::Reading reading = B::ReadingOf(first, last);
        // (A reset that is not seen, since the draw gave more than all before it, is a count.)
        const B::Reading expected = kind == 0 ? B::Reading::COUNTED : kind < 3 ? B::Reading::MISSING : kind == 3 ? B::Reading::EARLIER :
            given < before.value ? B::Reading::BACK : B::Reading::COUNTED;
        readings[size_t(reading)]++;
        if (reading != expected || (reading == B::Reading::COUNTED && kind == 0 && last.value - first.value != given))
        {
            wrong++;
            printf("reading %u of kind %u, not %u\n", uint32_t(reading), kind, uint32_t(expected));
        }
    }

    printf("%u rounds, %llu wrong; outside: %llu found of %llu, with bones %llu of %llu (%llu places without a bone); %llu where the shader's roundings decide; "
        "at the edge %llu of %llu; bad meshes refused, by reason:", rounds, (unsigned long long)wrong, (unsigned long long)found, (unsigned long long)out,
        (unsigned long long)bonesFound, (unsigned long long)bonesOut, (unsigned long long)empty, (unsigned long long)touching, (unsigned long long)closeOut,
        (unsigned long long)close);
    for (uint32_t why = 1; why < B::REFUSALS; why++)
        printf(" %llu", (unsigned long long)refused[why]);
    printf("; the walk's box: %llu found (%llu of them by it alone), %llu at the edge", (unsigned long long)walked, (unsigned long long)walkedAlone, (unsigned long long)walkedEdge);
    printf("; counters read %llu, not written %llu, of an earlier frame %llu, gone back %llu\n", (unsigned long long)readings[0], (unsigned long long)readings[1],
        (unsigned long long)readings[2], (unsigned long long)readings[3]);
    return wrong != 0;
}
