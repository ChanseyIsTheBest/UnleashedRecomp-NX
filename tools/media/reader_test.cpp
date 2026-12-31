// The readers of the smaller game files (UnleashedRecomp/media) on a PC: what the game would read of NAME, byte for byte, against a file
// that says what it should be. Built and used by tools/media/test_readers.py.
//
//   reader_test ROOT NAME same REFERENCE [seed]   whole file in reads of random lengths, then 20,000 random reads from 4 threads (each with its
//                                                 own handle, then all with one), against REFERENCE; prints MB/s
//   reader_test ROOT NAME dump OUT                what a reader of NAME gets, into OUT
//   reader_test ROOT NAME unpack OUT              NAME.lz4b as it was before it was packed, whatever it is, into OUT
//   reader_test ROOT NAME moviegap                    pieces of a movie's sound (25 s or longer) that go on beyond what is decoded
//   reader_test ROOT NAME moviesound OUT SPEED [PIECE]  every sound stream of a movie as CRI's ADXT decodes it, PIECE (14) frames at a time, SPEED times
//                                                 as fast as it sounds: each layer into OUT.<stream>.<layer> (16-bit samples, channels in turn)
//   reader_test ROOT NAME frames                  a movie's H.265 frames against their check sums
//   reader_test ROOT NAME play OUT SPEED [passes]  every sound as the game's mixer asks for it, 256 samples at a time, SPEED times as fast as it
//                                                 sounds, a loop `passes` times: the samples into OUT.<sound> (32-bit floats, channels in turn)
//   reader_test ROOT NAME voices N SPEED          N voices at once, each its own sound and start, against what one alone gives
//   reader_test ROOT NAME archive ORIGINAL        an archive as the game loads it: read in pieces, every piece of LZX data given to the hook of
//                                                 the game's XMemDecompress; from 3 threads, each with its own handle and reads
//   reader_test ROOT NAME size                    whether there is an answer for NAME, and its size
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <chrono>
#include <algorithm>
#include <vector>

#include "lzx_pieces.h"
#include "media/archive_file.h"
#include "media/common.h"
#include "media/base/rex/filesystem/lz4_blocks.h"
#include "media/movie_file.h"
#include "media/sound_file.h"
#include "media/sound_player.h"
#include "media/stand_in.h"

// One voice of the game's mixer.
struct Voice
{
    uint32_t id, block, passes;
    double speed;
    std::vector<float> samples; // the channels in turn
    uint32_t short_ = 0;
    uint32_t original = 0; // blocks that came from NAME, for the game's own decoder (zeros in `samples`)
};

static void Play(Voice& v)
{
    uint32_t index = 0;
    const auto file = media::FindSound(v.id, &index);
    const auto& s = file->sounds[index];
    std::vector<uint8_t> out[2] = { std::vector<uint8_t>(8 * 128), std::vector<uint8_t>(8 * 128) };
    uint8_t* const to[2] = { out[0].data(), out[1].data() };
    const int64_t start = media::NowNs();
    uint64_t played = 0;
    for (uint32_t pass = 0; pass < v.passes; ++pass)
    {
        for (uint32_t block = pass ? 0 : v.block; block < s.blocks;)
        {
            const uint32_t want = std::min(8u, s.blocks - block);
            const uint32_t got = media::sound::Take(v.id, block, want, to);
            if (got == 0)
            {
                uint8_t blocks[8 * 2 * 18];
                if (!media::sound::OriginalBlocks(v.id, block, want, blocks))
                {
                    ++v.short_;
                    return;
                }
                v.samples.resize(v.samples.size() + size_t(want) * 32 * s.channels);
                v.original += want;
                block += want;
                played += want * 32;
                continue;
            }
            for (uint32_t i = 0; i < got * 32; ++i)
            {
                for (uint32_t c = 0; c < s.channels; ++c)
                {
                    uint32_t bits;
                    memcpy(&bits, to[c] + i * 4, 4);
                    bits = __builtin_bswap32(bits);
                    float value;
                    memcpy(&value, &bits, 4);
                    v.samples.push_back(value);
                }
            }
            block += got;
            played += got * 32;
            const int64_t due = start + int64_t(double(played) / s.rate / v.speed * 1e9);
            const int64_t now = media::NowNs();
            if (due > now)
                std::this_thread::sleep_for(std::chrono::nanoseconds(due - now));
        }
    }
}

static int PrintCounts(uint32_t shortOnes)
{
    const auto c = media::sound::GetCounts();
    printf("%.1f s of Opus, %.3f ms a second; %llu starts, %llu jumps, %llu waits of %.1f ms (most %.1f), %llu blocks late, %llu damaged, %u cut short\n",
        c.soundSeconds, c.decodeMs / std::max(c.soundSeconds, 0.02), (unsigned long long)c.starts, (unsigned long long)c.jumps, (unsigned long long)c.waits,
        c.waitMs, c.waitMost, (unsigned long long)c.late, (unsigned long long)c.damaged, shortOnes);
    return shortOnes || c.late || c.damaged;
}

// One ADX layer of a movie's sound stream, all of its bytes: as ADXT's server thread would, which comes back for what is not there yet.
static bool PlayLayer(const std::vector<uint8_t>& adx, const std::string& out, double speed, uint32_t most, uint32_t* later, uint32_t* own)
{
    if (adx.size() < 64 || adx[0] != 0x80)
        return false;
    const uint32_t channels = adx[7], frameBytes = channels * media::kAdxBlockBytes;
    size_t at = size_t(adx[2] << 8 | adx[3]) + 4;
    std::vector<int16_t> made[2] = { std::vector<int16_t>(size_t(most) * 32), std::vector<int16_t>(size_t(most) * 32) }, samples;
    int16_t* const to[2] = { made[0].data(), made[1].data() };
    const int64_t start = media::NowNs();
    while (at + frameBytes <= adx.size() && (adx[at] & 0x80) == 0)
    {
        const uint32_t frames = uint32_t(std::min<size_t>(most, (adx.size() - at) / frameBytes));
        uint32_t done = 0;
        switch (media::sound::MoviePiece(adx.data() + at, frames, channels, to, &done))
        {
        case media::sound::Piece::Later:
            ++*later;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        case media::sound::Piece::NotOurs:
            // The game's decoder: zeros are silence, and anything else is not looked at here.
            done = 1;
            *own += !std::all_of(adx.begin() + at, adx.begin() + at + frameBytes, [](uint8_t b) { return b == 0; });
            std::fill(made[0].begin(), made[0].begin() + 32, int16_t(0));
            std::fill(made[1].begin(), made[1].begin() + 32, int16_t(0));
            break;
        case media::sound::Piece::Done:
            break;
        }
        for (uint32_t i = 0; i < done * 32; ++i)
        {
            for (uint32_t c = 0; c < channels; ++c)
                samples.push_back(made[c][i]);
        }
        at += size_t(done) * frameBytes;
        const int64_t due = start + int64_t(double(samples.size() / channels) / 48000 / speed * 1e9), now = media::NowNs();
        if (due > now)
            std::this_thread::sleep_for(std::chrono::nanoseconds(due - now));
    }
    std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(samples.data()), std::streamsize(samples.size() * 2));
    return true;
}

// The sound streams' layers, from the packets behind each pack's header: [stream][layer].
static std::vector<std::vector<std::vector<uint8_t>>> MovieLayers(rex::filesystem::FileHandle& file)
{
    std::vector<uint8_t> streams[32], sector(2048);
    for (uint64_t at = 0; at + 32 < file.Size(); at += sector.size())
    {
        size_t got = 0;
        if (!file.Read(size_t(at), sector.data(), sector.size(), &got))
            return {};
        const uint8_t* const p = sector.data() + 12;
        if (got < 32 || p[0] != 0 || p[1] != 0 || p[2] != 1 || (p[3] & 0xE0) != 0xC0)
            continue;
        const size_t end = std::min<size_t>(18 + size_t(p[4] << 8 | p[5]), got);
        size_t first = 18;
        while (first < end && sector[first] == 0xFF)
            ++first;
        first += (sector[first] >> 6) == 1 ? 2 : 0;
        first += (sector[first] >> 4) == 2 ? 5 : (sector[first] >> 4) == 3 ? 10 : 1;
        if (first < end)
            streams[p[3] & 31].insert(streams[p[3] & 31].end(), sector.begin() + first, sector.begin() + end);
    }
    const auto u32 = [](const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; };
    std::vector<std::vector<std::vector<uint8_t>>> all(32);
    for (uint32_t s = 0; s < 32; ++s)
    {
        const auto& stream = streams[s];
        auto& layers = all[s];
        if (stream.size() < 64)
            continue;
        layers.resize(1);
        if (memcmp(stream.data(), "AIXF", 4) == 0)
        {
            for (size_t at = 8 + size_t(u32(&stream[4])); at + 16 <= stream.size() && memcmp(&stream[at], "AIXP", 4) == 0; at += 8 + size_t(u32(&stream[at + 4])))
            {
                layers.resize(stream[at + 9]);
                const size_t bytes = size_t(stream[at + 10]) << 8 | stream[at + 11];
                layers.at(stream[at + 8]).insert(layers[stream[at + 8]].end(), stream.begin() + at + 16, stream.begin() + at + 16 + bytes);
            }
        }
        else
        {
            layers[0] = stream;
        }
    }
    return all;
}

static int MovieSound(rex::filesystem::FileHandle& file, const std::string& out, double speed, uint32_t most)
{
    const auto streams = MovieLayers(file);
    uint32_t later = 0, own = 0;
    bool good = !streams.empty();
    for (size_t s = 0; s < streams.size(); ++s)
    {
        const auto& layers = streams[s];
        // All of them at once, as the game's three players do.
        std::vector<std::thread> threads;
        std::vector<uint32_t> counts(layers.size() * 2);
        std::atomic<bool> all{ true };
        for (size_t i = 0; i < layers.size(); ++i)
        {
            threads.emplace_back([&, i]
                {
                    if (!PlayLayer(layers[i], out + "." + std::to_string(s) + "." + std::to_string(i), speed, most, &counts[2 * i], &counts[2 * i + 1]))
                        all = false;
                });
        }
        for (auto& thread : threads)
            thread.join();
        good = good && all;
        for (size_t i = 0; i < layers.size(); ++i)
        {
            later += counts[2 * i];
            own += counts[2 * i + 1];
        }
    }
    printf("asked again %u times, %u frames of the game's own; ", later, own);
    const int bad = PrintCounts(0);
    return bad || !good;
}

// A piece whose second part lies a little beyond what the first one's reader has decoded (it had filled up and gone to rest): it has to come, and
// soon. Several of them, 0 to 90 blocks beyond.
static int MovieGap(rex::filesystem::FileHandle& file)
{
    uint32_t id = 0, block = 0, channel = 0, channels = 0;
    for (const auto& layers : MovieLayers(file))
    {
        if (layers.empty() || channels)
            continue;
        const auto& adx = layers[0];
        const size_t at = size_t(adx[2] << 8 | adx[3]) + 4;
        if (at + media::kAdxBlockBytes <= adx.size() && media::ParseSoundTag(adx.data() + at, &id, &block, &channel))
            channels = adx[7];
    }
    if (!channels)
        return 1;
    uint32_t stuck = 0, tried = 0;
    double most = 0;
    std::vector<int16_t> made[2] = { std::vector<int16_t>(64), std::vector<int16_t>(64) };
    int16_t* const to[2] = { made[0].data(), made[1].data() };
    std::vector<uint8_t> frames(size_t(channels) * media::kAdxBlockBytes * 2);
    const auto ask = [&](uint32_t first, uint32_t second)
        {
            for (uint32_t c = 0; c < channels; ++c)
            {
                media::MakeSoundTag(id, first, c, frames.data() + c * media::kAdxBlockBytes);
                media::MakeSoundTag(id, second, c, frames.data() + (channels + c) * media::kAdxBlockBytes);
            }
            const int64_t start = media::NowNs();
            uint32_t done = 0;
            while (media::sound::MoviePiece(frames.data(), 2, channels, to, &done) == media::sound::Piece::Later)
            {
                if (media::NowNs() - start > 5'000'000'000)
                    return -1.0;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            return double(media::NowNs() - start) / 1e6;
        };
    for (uint32_t beyond = 0; beyond <= 90; beyond += 6)
    {
        const uint32_t from = 1500 + 1500 * tried++;
        ask(from, from + 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(150)); // (it fills up: 720 to 750 blocks)
        const double ms = ask(from + 1, from + 720 + beyond);
        stuck += ms < 0;
        most = std::max(most, ms);
    }
    printf("%u of %u pieces never came, the longest of the others took %.0f ms; ", stuck, tried, most);
    PrintCounts(0);
    return stuck || most > 1000;
}

static std::vector<uint8_t> Load(const std::string& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    std::vector<uint8_t> data(size_t(std::max<std::streamoff>(file.tellg(), 0)));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size()));
    return data;
}

int main(int argc, char** argv)
{
    if (argc < 4)
        return 2;
    const std::string root = argv[1], name = argv[2], what = argv[3];
    const std::filesystem::path path = root + "/" + name;
    media::Settings settings;
    settings.roots = { root };
    settings.movies = !getenv("NO_MOVIES");
    settings.sounds = !getenv("NO_SOUNDS");
    settings.packed = !getenv("NO_PACKED");
    media::SetUp(settings);
    media::sound::SetUp({});
    if (getenv("NO_MOVIE_OPUS"))
        media::g_noOpusInMovies = []() -> const char* { return "NO_MOVIE_OPUS"; };
    os::switch_lzx::SetFastDecoder(true);
    media::g_unpackLzx = os::switch_lzx::Decompress;

    if (what == "size")
    {
        uint64_t size = 0;
        const bool exists = media::Exists(path), sized = media::Size(path, &size);
        printf("exists %d size %lld\n", exists, sized ? (long long)size : -1LL);
        return 0;
    }

    if (what == "unpack")
    {
        const auto packed = rex::filesystem::OpenLz4Blocks(rex::filesystem::FileHandle::OpenExisting(path.string() + ".lz4b",
            rex::filesystem::FileAccess::kFileReadData));
        std::ofstream out(argv[4], std::ios::binary);
        std::vector<char> part(1u << 20);
        for (uint64_t at = 0; packed && at < packed->Size(); at += part.size())
        {
            size_t got = 0;
            const size_t want = size_t(std::min<uint64_t>(part.size(), packed->Size() - at));
            if (!packed->Read(size_t(at), part.data(), want, &got) || got != want)
                return 1;
            out.write(part.data(), std::streamsize(got));
        }
        return packed && out.good() ? 0 : 3;
    }

    auto file = media::Open(path);
    if (!file)
    {
        printf("no stand-in\n");
        return 3;
    }
    if (what == "moviesound")
    {
        const int bad = MovieSound(*file, argv[4], atof(argv[5]), argc > 6 ? uint32_t(atoi(argv[6])) : 14);
        fflush(stdout);
        std::_Exit(bad);
    }
    if (what == "moviegap")
    {
        const int bad = MovieGap(*file);
        fflush(stdout);
        std::_Exit(bad);
    }

    if (what == "frames")
    {
        const auto movie = media::FindMovieByFile(file->path());
        if (!movie)
            return 1;
        std::vector<uint8_t> bytes;
        uint32_t bad = 0, reads = 0;
        for (uint32_t first = 0; first < movie->frames.size(); ++reads)
        {
            uint32_t last = first + 1;
            while (last < movie->frames.size() && movie->FrameBytes(first, last + 1) <= 512 * 1024)
                ++last;
            bytes.resize(size_t(movie->FrameBytes(first, last)));
            const bool good = movie->ReadFrames(first, last, bytes.data());
            for (; first < last; ++first)
            {
                const auto& frame = movie->frames[first];
                bad += !good || media::Crc32(bytes.data() + (frame.offset - movie->frames[last - 1].offset + bytes.size() -
                    movie->frames[last - 1].size), frame.size) != frame.crc;
            }
        }
        printf("%zu frames in %u reads, %u bad\n", movie->frames.size(), reads, bad);
        return bad != 0;
    }

    const uint64_t size = file->Size();

    if (what == "archive")
    {
        const Bytes original = Load(argv[4]);
        const std::vector<Piece> pieces = ArchivePieces(original);
        if (size != original.size())
        {
            printf("%llu bytes instead of %zu\n", (unsigned long long)size, original.size());
            return 1;
        }
        std::atomic<uint32_t> done{ 0 }, zeros{ 0 }, lzx{ 0 }, failed{ 0 }, wrong{ 0 };
        std::vector<std::thread> threads;
        for (int t = 0; t < 3; ++t)
        {
            threads.emplace_back([&, t]
                {
                    const auto handle = t ? media::Open(path) : nullptr;
                    auto& from = t ? handle : file;
                    std::mt19937_64 dice(uint64_t(t) + 40);
                    Bytes all(size);
                    size_t at = 0, next = 0;
                    while (at < size && from)
                    {
                        // Reads as the game's: up to some size, wherever that ends; a piece is unpacked once its last byte is there.
                        const size_t want = std::min<size_t>(size - at, t == 0 ? 1u << 20 : size_t(dice() % 700000 + 1));
                        size_t got = 0;
                        if (!from->Read(at, all.data() + at, want, &got) || got != want)
                        {
                            ++failed;
                            return;
                        }
                        const size_t before = at;
                        at += got;
                        for (; next < pieces.size() && pieces[next].offset + pieces[next].length <= at; ++next)
                        {
                            const Piece& p = pieces[next];
                            const Bytes should = Unlzx(original, p);
                            Bytes have(p.unpacked);
                            uint32_t length = 0;
                            switch (media::UnpackArchive(all.data() + p.offset, p.length, have.data(), p.unpacked, length))
                            {
                            case media::Unpacked::Done:
                                have == should && length == p.unpacked ? ++done : ++wrong;
                                break;
                            case media::Unpacked::Zeros:
                                length == p.unpacked && std::all_of(have.begin(), have.end(), [](uint8_t b) { return b == 0; }) ? ++zeros : ++wrong;
                                break;
                            default:
                                memcmp(all.data() + p.offset, original.data() + p.offset, p.length) == 0 ? ++lzx : ++wrong;
                            }
                        }
                        (void)before;
                    }
                    if (!from)
                    {
                        ++failed;
                        return;
                    }
                    uint64_t start = 0;
                    for (size_t i = 0; i <= pieces.size(); ++i)
                    {
                        const uint64_t end = i < pieces.size() ? pieces[i].offset : size;
                        wrong += memcmp(all.data() + start, original.data() + start, size_t(end - start)) != 0;
                        start = i < pieces.size() ? end + pieces[i].length : end;
                    }
                });
        }
        for (auto& thread : threads)
            thread.join();
        fflush(stderr);
        printf("%zu pieces, 3 times: %u right, %u still LZX, %u zeros, %u failed reads, %u WRONG\n", pieces.size(), done.load(), lzx.load(), zeros.load(),
            failed.load(), wrong.load());
        return wrong != 0 ? 1 : failed != 0 ? 4 : zeros != 0 ? 5 : 0;
    }

    if (what == "play" || what == "voices")
    {
        // The game reads a bank in one piece.
        std::vector<uint8_t> bank(size);
        size_t got = 0;
        file->Read(0, bank.data(), bank.size(), &got);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        uint32_t index = 0;
        const auto sounds = media::FindSound(1, &index);
        if (!sounds || got != size)
            return 1;
        const uint32_t count = uint32_t(sounds->sounds.size());
        uint32_t shortOnes = 0;
        if (what == "play")
        {
            uint32_t original = 0;
            for (uint32_t i = 0; i < count; ++i)
            {
                Voice voice{ i + 1, 0, argc > 6 && sounds->sounds[i].next == i + 1 ? uint32_t(atoi(argv[6])) : 1u, atof(argv[5]), {} };
                Play(voice);
                shortOnes += voice.short_;
                original += voice.original;
                std::ofstream out(std::string(argv[4]) + "." + std::to_string(i), std::ios::binary);
                out.write(reinterpret_cast<const char*>(voice.samples.data()), std::streamsize(voice.samples.size() * 4));
            }
            const int bad = PrintCounts(shortOnes);
            if (original)
                printf("%u blocks from NAME itself\n", original);
            fflush(stdout);
            std::_Exit(bad);
        }

        // Alone first, then together.
        const int voices = atoi(argv[4]);
        std::mt19937 dice(7);
        std::vector<Voice> alone(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            alone[i] = { i + 1, 0, 1, 400, {} };
            Play(alone[i]);
        }
        std::vector<Voice> many;
        for (int i = 0; i < voices; ++i)
            many.push_back({ dice() % count + 1, 0, 1 + dice() % 2, atof(argv[5]), {} });
        std::vector<std::thread> threads;
        for (auto& voice : many)
        {
            const uint32_t delay = dice() % 400;
            threads.emplace_back([&voice, delay] { std::this_thread::sleep_for(std::chrono::milliseconds(delay)); Play(voice); });
        }
        for (auto& thread : threads)
            thread.join();
        double most = 0;
        for (const auto& voice : many)
        {
            const auto& one = alone[voice.id - 1].samples;
            shortOnes += voice.short_ + (voice.samples.size() != one.size() * voice.passes);
            for (size_t i = 0; i < voice.samples.size(); ++i)
                most = std::max(most, double(std::abs(voice.samples[i] - one[i % one.size()])));
        }
        printf("%d voices: the largest difference from the sound alone %.2f of 32768; ", voices, most * 32768);
        const int bad = PrintCounts(shortOnes) || most * 32768 > 1.01;
        fflush(stdout);
        std::_Exit(bad);
    }

    std::mt19937_64 random(argc > 5 ? strtoull(argv[5], nullptr, 0) : 1);
    std::vector<uint8_t> all(size + 1);
    uint64_t at = 0;
    const int64_t start = media::NowNs();
    while (at < size)
    {
        static const uint32_t kinds[] = { 1, 100, 2048, 32768, 65536, 131072, 524288, 3000000 };
        const uint32_t most = kinds[random() % 8];
        const size_t length = most <= 100 ? most : size_t(random() % most + 1);
        const size_t want = size_t(std::min<uint64_t>(length, size - at));
        size_t got = 0;
        if (!file->Read(size_t(at), all.data() + at, length > all.size() - at ? want : want, &got) || got != want)
        {
            printf("read at %llu failed (%zu of %zu)\n", (unsigned long long)at, got, want);
            return 1;
        }
        at += got;
    }
    const double seconds = double(media::NowNs() - start) / 1e9;
    size_t got = 1;
    if (!file->Read(size_t(size), all.data(), 16, &got) || got != 0)
        printf("a read at the end gives %zu bytes\n", got);

    if (what == "dump")
    {
        std::ofstream out(argv[4], std::ios::binary);
        out.write(reinterpret_cast<const char*>(all.data()), std::streamsize(size));
        printf("%llu bytes\n", (unsigned long long)size);
        out.close();
        fflush(stdout);
        std::_Exit(0); // (the sounds' thread may be at work)
    }

    const std::vector<uint8_t> reference = Load(argv[4]);
    if (reference.size() != size || memcmp(reference.data(), all.data(), size) != 0)
    {
        uint64_t first = 0;
        while (first < std::min<uint64_t>(size, reference.size()) && reference[first] == all[first])
            ++first;
        printf("DIFFERENT: %llu bytes, %zu expected, first difference at %llu\n", (unsigned long long)size, reference.size(), (unsigned long long)first);
        return 1;
    }

    std::atomic<uint64_t> wrong{ 0 }, bytes{ 0 };
    for (int shared = 0; shared < 2; ++shared)
    {
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t)
        {
            threads.emplace_back([&, t]
                {
                    auto own = shared ? nullptr : media::Open(path);
                    auto& handle = shared ? file : own;
                    std::mt19937_64 dice(uint64_t(t) * 977 + uint64_t(shared));
                    std::vector<uint8_t> to(300000);
                    for (int i = 0; i < 2500; ++i)
                    {
                        const uint64_t offset = dice() % size;
                        const size_t length = size_t(dice() % (i % 10 ? 40000 : to.size()) + 1);
                        const size_t want = size_t(std::min<uint64_t>(length, size - offset));
                        size_t have = 0;
                        if (!handle->Read(size_t(offset), to.data(), length, &have) || have != want ||
                            memcmp(to.data(), reference.data() + offset, want) != 0)
                            ++wrong;
                        bytes += have;
                    }
                });
        }
        for (auto& thread : threads)
            thread.join();
    }
    fflush(stderr);
    printf("same: %llu bytes, %.0f MB/s in order; 20000 random reads (%.0f MB), %llu wrong\n", (unsigned long long)size, double(size) / 1e6 / seconds,
        double(bytes.load()) / 1e6, (unsigned long long)wrong.load());
    fflush(stdout);
    std::_Exit(wrong != 0);
}
