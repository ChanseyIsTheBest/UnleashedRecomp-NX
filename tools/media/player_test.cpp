// The H.265 movies' player (UnleashedRecomp/os/switch/movie_player_switch.cpp: its two threads, frame buffers, starts and jumps) on a PC, with a
// stand-in for the Switch's decoder that takes as long, and the game's movie player played by this program.
//
//   player_test ROOT NAME [NAME...]      NAME.hevc in ROOT, one movie after the other, each: from the start to the end, once more, a pause, jumps
//                                        ahead and back, cut off in the middle, and the next one at once
//   DECODE_MS=50 player_test ...         a decoder that is too slow: late pictures are allowed, waits of more than a frame are not
//   TEST_DELAY=60 player_test ...        SwitchH265TestDelay: the movies after the first one have to be refused, or play all the same when NAME
//                                        is not there
//   FAIL_AT=n, FAIL_SEND=n, FAIL_NONE=n  the Switch's decoder gives an error from its n-th picture on; does not take the packet, and the library
//                                        changes to FFmpeg's by itself; gives neither a picture nor an error. NO_OPEN=1: it does not open.
//                                        TEST_FAIL=n: SwitchH265TestFail (SOFTWARE=1: without the Switch's decoder). The processor's decoder has to take over.
//   MOST_WAIT=400                        ms that the game may wait for a picture; 60 when left out, too few on a PC that is busy with other work
//   FAIL_ALL=n                           both decoders give an error for the n-th to the (n + 200)-th picture: the pictures have to come back
//
// The stand-in knows every picture by its check sum, wants them in order after a keyframe, and writes its number into the picture, so that a wrong,
// late or repeated picture is seen.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nxvideo.h>

#include <media/common.h>
#include <media/movie_file.h>
#include <media/movie_player.h>
#include <media/stand_in.h>

namespace
{
    std::mutex g_mutex;
    std::map<std::pair<uint32_t, uint32_t>, std::pair<uint32_t, bool>> g_known; // (check sum, size): movie and picture, keyframe
    std::atomic<uint32_t> g_order{ 0 }, g_unknown{ 0 }, g_open{ 0 }, g_software{ 0 };
    double g_decodeMs = 5.4;
    int Env(const char* name) { return getenv(name) ? atoi(getenv(name)) : 0; }
    int g_failAt = 0, g_failSend = 0, g_failNone = 0, g_failAll = 0, g_noOpen = 0;
    int g_hardware = 0, g_all = 0; // pictures so far (the decoder thread's)
}

struct NxvCodecEntry
{
    int codec;
};
struct NxvDecoder
{
    int width, height;
    bool hardware;
    int64_t last = -1;
    std::vector<uint8_t> y, uv;
};

extern "C"
{
    extern const NxvCodecEntry nxv_codec_hevc{ NXV_HEVC }, nxv_codec_h264{ NXV_H264 }, nxv_codec_wmv3{ NXV_WMV3 };

    NxvDecoder* nxv_open_with(const NxvCodecEntry*, int, const uint8_t*, int, int width, int height, int hardware, char* why, int whySize)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        hardware = hardware && !g_noOpen;
        snprintf(why, size_t(whySize), "the test's decoder, %s", hardware ? "hardware" : "software");
        ++g_open;
        auto* const d = new NxvDecoder{ width, height, hardware != 0, -1, {}, {} };
        d->y.resize(size_t(width) * height);
        d->uv.resize(size_t(width) * height / 2);
        return d;
    }
    int nxv_decode(NxvDecoder* d, const uint8_t* data, int size, NxvPicture* out)
    {
        uint32_t number = 0;
        {
            std::lock_guard lock(g_mutex);
            const auto it = g_known.find({ media::Crc32(data, size_t(size)), uint32_t(size) });
            if (it == g_known.end())
            {
                ++g_unknown;
                return -1;
            }
            number = it->second.first;
            ++g_all;
            if (g_failAll && g_all >= g_failAll && g_all <= g_failAll + 200)
            {
                d->last = number & 0xFFFF;
                return -1;
            }
            if (d->hardware)
            {
                ++g_hardware;
                if (g_failAt && g_hardware >= g_failAt)
                    return -1;
                if (g_failNone && g_hardware >= g_failNone)
                    return 0;
                if (g_failSend && g_hardware >= g_failSend)
                {
                    // As nxvideo does it: FFmpeg's own decoder, which makes something up for a picture whose reference it has not.
                    d->hardware = false;
                    if (!it->second.second)
                    {
                        d->last = number & 0xFFFF;
                        memset(d->y.data(), 0x77, 64);
                        *out = { { d->y.data(), d->uv.data(), nullptr }, { d->width, d->width, 0 }, d->width, d->height, 1 };
                        return 1;
                    }
                }
            }
            else
            {
                ++g_software;
            }
            if (!it->second.second && d->last + 1 != int64_t(number & 0xFFFF))
                ++g_order;
            d->last = number & 0xFFFF;
        }
        std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(g_decodeMs));
        for (int i = 0; i < 4; ++i)
            d->y[size_t(i)] = uint8_t(number >> (8 * i));
        memset(d->uv.data(), int(number & 0xFF), 64);
        *out = { { d->y.data(), d->uv.data(), nullptr }, { d->width, d->width, 0 }, d->width, d->height, 1 };
        return 1;
    }
    void nxv_flush(NxvDecoder* d) { d->last = -1; }
    void nxv_close(NxvDecoder* d)
    {
        --g_open;
        delete d;
    }
    void nxv_stats(NxvDecoder*, NxvStats* out) { *out = {}; }
    int nxv_is_hw(const NxvDecoder* d) { return d->hardware; }
}

namespace
{
    std::vector<uint8_t*> g_buffers;

    uint32_t Allocate(size_t bytes, uint8_t** host)
    {
        *host = static_cast<uint8_t*>(calloc(1, bytes));
        g_buffers.push_back(*host);
        return uint32_t(g_buffers.size());
    }

    struct Result
    {
        uint32_t shown = 0, wrong = 0, none = 0, late = 0, held = 0;
        int64_t latest = 0;
        double most = 0;
    };

    // The game: it tells of every picture in coded order, five ahead of the one it shows, at `speed` times 30 pictures a second.
    void Play(const media::Movie& movie, const std::vector<uint32_t>& coded, uint32_t from, uint32_t to, double speed, Result& r, uint32_t pauseAt = UINT32_MAX)
    {
        double paused = 0;
        size_t told = 0;
        // (a start or a jump: at a place in coded order whose picture is `from` or later)
        while (told < coded.size() && coded[told] < from)
            ++told;
        const size_t first = told;
        // The game has the first pictures for a while before it shows one.
        for (; told < coded.size() && told < first + 5; ++told)
        {
            if (coded[told] >= from && coded[told] < to)
                media::player::Coming(movie.id, coded[told]);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        const auto start = std::chrono::steady_clock::now();
        for (uint32_t picture = from; picture < to; ++picture)
        {
            for (; told < coded.size() && told < first + (picture - from) + 6; ++told)
            {
                if (coded[told] >= from && coded[told] < to)
                    media::player::Coming(movie.id, coded[told]);
            }
            if (picture == pauseAt)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(700));
                paused = 0.7;
            }
            std::this_thread::sleep_until(start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<double>((picture - from) / 30.0 / speed + paused)));
            const int64_t before = media::NowNs();
            const uint32_t buffer = media::player::Take(movie.id, picture, movie.width, movie.height);
            r.most = std::max(r.most, double(media::NowNs() - before) / 1e6);
            if (buffer == 0)
            {
                ++r.none;
                continue;
            }
            uint32_t number;
            memcpy(&number, g_buffers[buffer - 1], 4);
            if (number == 0x10101010) // the player's own black: nothing has been decoded yet
            {
                ++r.none;
                continue;
            }
            ++r.shown;
            const media::player::Planes planes = media::player::PlanesOf(movie.width, movie.height);
            // An older one of this movie is late, anything else is wrong.
            const uint32_t is = number & 0xFFFF;
            const bool own = (number >> 16) == movie.id && is <= picture && g_buffers[buffer - 1][planes.cb] == uint8_t(is) && g_buffers[buffer - 1][planes.cr] == uint8_t(is);
            // After a start or a jump the picture from before it may stay for a moment.
            static uint32_t last = 0;
            const bool held = number == last && (number >> 16) == movie.id && is > picture;
            last = number;
            r.held += held;
            r.wrong += !own && !held;
            r.late += own && is < picture;
            r.latest = std::max(r.latest, own ? int64_t(picture) - is : 0);
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 3)
        return 2;
    if (getenv("DECODE_MS"))
        g_decodeMs = atof(getenv("DECODE_MS"));
    media::Settings settings;
    settings.roots = { argv[1] };
    media::SetUp(settings);
    media::g_countCost = getenv("LOG") != nullptr;
    media::player::Settings player;
    player.log = getenv("LOG") != nullptr;
    player.allocate = Allocate;
    player.testDelayMs = Env("TEST_DELAY");
    player.testFail = Env("TEST_FAIL");
    player.hardware = !Env("SOFTWARE");
    g_failAt = Env("FAIL_AT");
    g_failSend = Env("FAIL_SEND");
    g_failNone = Env("FAIL_NONE");
    g_failAll = Env("FAIL_ALL");
    g_noOpen = Env("NO_OPEN") || Env("NO_HARDWARE");
    player.audioSamples = [] { return uint64_t(media::NowNs() / 1000 * 48 / 1000); };
    media::player::SetUp(player);
    media::g_canPlayMovie = nullptr;
    const bool slow = g_decodeMs > 20 || player.testDelayMs > 0;
    const double mostWait = getenv("MOST_WAIT") ? atof(getenv("MOST_WAIT")) : 60;
    const bool fails = g_failAt || g_failSend || g_failNone || g_noOpen || player.testFail || g_failAll;

    uint32_t bad = 0;
    for (int i = 2; i < argc; ++i)
    {
        const auto handle = media::Open(std::string(argv[1]) + "/" + argv[i]);
        const auto movie = handle ? media::FindMovieByFile(handle->path()) : nullptr;
        if (!movie)
        {
            printf("%s: no H.265 file\n", argv[i]);
            return 1;
        }
        const uint32_t count = uint32_t(movie->frames.size());
        {
            std::lock_guard lock(g_mutex);
            for (uint32_t k = 0; k < count; ++k)
                g_known[{ movie->frames[k].crc, movie->frames[k].size }] = { (movie->id << 16) | k, movie->frames[k].keyframe };
        }
        std::vector<uint32_t> coded(count);
        for (uint32_t k = 0; k < count; ++k)
            coded[movie->codedPlace[k]] = k;

        if (i == 2)
        {
            media::player::TryOut(movie->id);
            std::this_thread::sleep_for(std::chrono::milliseconds(400 + player.testDelayMs));
        }
        std::string why;
        const int64_t before = media::NowNs();
        const bool can = media::player::CanPlay(movie->id, why);
        printf("%s: %u pictures; can play: %s, after %.0f ms %s\n", argv[i], count, can ? "yes" : "NO", double(media::NowNs() - before) / 1e6, why.c_str());
        if (i > 2 && (slow || fails))
        {
            // Refused, once the first movie has shown it.
            bad += can && (player.testDelayMs > 0 || player.testFail == 1 || g_noOpen);
            if (!can && !movie->alone)
                continue;
        }
        bad += !can && !movie->alone;
        const auto step = [&](const char* what, uint32_t from, uint32_t to, double speed, uint32_t pauseAt = UINT32_MAX, bool jump = false)
            {
                Result r;
                Play(*movie, coded, from, to, speed, r, pauseAt);
                printf("  %-24s %5u shown, %u wrong, %u black, %u late (%lld pictures at most), %u times the one from before, the longest wait %.1f ms\n", what, r.shown, r.wrong, r.none, r.late,
                    (long long)r.latest, r.held, r.most);
                // (The video decoder is asked for twice before it is left alone: each time the picture stands still for a while, up to the next keyframe at most.)
                bad += r.wrong + (slow || jump || fails ? 0 : r.none + r.late + r.held) + (r.shown + r.none != to - from) + (r.most > mostWait); // (33 ms and what a busy PC adds)
                bad += fails && !slow && (r.none > 5 || r.latest > (g_failAll ? 360 : 125));
            };
        const uint32_t some = std::min(count, 300u);
        // The game's file thread meanwhile: the file as it sees it, in reads of 64 KB, ten seconds of it at the movie's pace.
        double mostRead = 0;
        uint32_t reads = 0, failedReads = 0;
        std::thread file([&]
            {
                std::vector<uint8_t> bytes(65536);
                const double perPicture = double(handle->Size()) / count;
                const auto start = std::chrono::steady_clock::now();
                for (uint64_t at = 0; at < handle->Size() && double(at) < perPicture * some; ++reads)
                {
                    std::this_thread::sleep_until(start + std::chrono::microseconds(int64_t(double(at) / perPicture * 33333)));
                    size_t got = 0;
                    const int64_t t = media::NowNs();
                    failedReads += !handle->Read(size_t(at), bytes.data(), bytes.size(), &got);
                    mostRead = std::max(mostRead, double(media::NowNs() - t) / 1e6);
                    at += bytes.size();
                }
            });
        step("from the start", 0, some, 1);
        file.join();
        printf("  the file as the game reads it: %u reads, %u failed, the longest %.1f ms\n", reads, failedReads, mostRead);
        bad += failedReads;
        step("again, with a pause", 0, some, 1.5, some / 2);
        if (count > 200)
        {
            step("a jump ahead", count - 90, count, 1, UINT32_MAX, true);
            step("a jump back", count / 3, count / 3 + 60, 1, UINT32_MAX, true);
            step("a small jump ahead", count / 3 + 90, count / 3 + 130, 1, UINT32_MAX, true);
        }
        step("cut off", 0, std::min(count, 40u), 1);
    }
    const uint32_t order = g_order, unknown = g_unknown;
    if (fails && !g_failAll)
        bad += g_software == 0;
    printf("%u pictures decoded out of order, %u unknown to the decoder; %u by the processor's decoder; %zu frame buffers made; %s\n", order, unknown, g_software.load(), g_buffers.size(),
        bad || order || unknown ? "BAD" : "all good");
    fflush(stdout);
    std::_Exit(bad || order || unknown ? 1 : 0);
}
