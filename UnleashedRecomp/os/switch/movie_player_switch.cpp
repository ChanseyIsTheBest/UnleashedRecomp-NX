// The H.265 movies' pictures (media/movie_player.h): two threads, one that reads the file in pieces of half a megabyte ahead of the decoder,
// one that decodes on the Switch's NVDEC (thirdparty/nxvideo) and lays the pictures out as the game's movie player does, in frame buffers of
// this file's own in the game's memory. The game's thread only looks a picture up.
//
// What the renut ultimate base's ports found out for it (docs/media-compression.md there; rr6-nx, culdcept-nx): reading the frames on the
// thread that shows them cost more than decoding them; the wait for NVDEC needs a priority above the game's threads, or the wake-up queues
// behind them; the threads are libnx's own (media::StartThread).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#ifdef __aarch64__
#include <arm_neon.h>
#endif
#include <fmt/format.h>
#include <nxvideo.h>

#include <media/common.h>
#include <media/movie_file.h>
#include <media/movie_player.h>

namespace media::player
{
    namespace
    {
        constexpr size_t kMostSlots = 8;             // the game's own player has 5 frame buffers
        constexpr uint32_t kBefore = 4;              // pictures shown between two that are decoded one after the other, at most
        constexpr uint64_t kChunkBytes = 512 * 1024; // about a second and a half of a movie
        constexpr int64_t kIdleNs = 30'000'000'000;
        constexpr int64_t kMostWaitNs = 33'000'000;  // the game's thread never waits longer for a picture: one frame of a movie
        constexpr int64_t kMostLate = 5;             // pictures: a later one is not shown any more, the one before it stays; sound and picture stay together
        constexpr uint32_t kSlowPictures = 30;       // so many pictures decide whether the decoder is fast enough, or
        constexpr uint32_t kSlowSkipped = 5;         // these, when some were left out because of it already,
        constexpr double kMostPictureMs = 30;        // and a movie has 33 ms for each
        constexpr int kMostFailures = 30; // pictures in a row: then the movie is the game's own again from its next start
        constexpr int kMostNone = 3;      // calls in a row without a picture and without an error: the video decoder does not work any more
        constexpr int kCold = 3;
        constexpr int kMostTries = 2;     // after so many failures of the video decoder it is not asked for again

        Settings g_settings;

        struct Slot
        {
            uint32_t guest = 0;
            uint8_t* host = nullptr;
            uint32_t bytes = 0;
            int64_t picture = -1;
            uint32_t pass = 0;
            bool writing = false;
        };

        // The pictures the game is going through from one start or jump to the next.
        struct Pass
        {
            uint32_t number;
            uint32_t start; // a keyframe
            uint32_t keep;  // the pictures before it are only decoded on the way
            uint32_t last;  // the furthest picture heard of
        };

        struct Chunk
        {
            enum State
            {
                Empty,
                Reading,
                Full,
                Bad
            };
            uint32_t first = 0, last = 0;
            State state = Empty;
            bool stale = false;    // a jump while it was being read
            bool decoding = false; // the decoder has a picture of it at hand
            Buffer bytes;
        };

        struct Player
        {
            std::shared_ptr<Movie> movie;
            int64_t used = 0;
            uint32_t waiting = 0; // threads in Take or CanPlay

            // Of the decoder thread alone.
            NxvDecoder* decoder = nullptr;
            bool opened = false;
            int nothing = 0; // calls in a row that gave no picture
            int cold = 0;    // so many pictures of a decoder that took over are not timed: the first ones take longer, and CatchUp would give up on it

            bool broken = false, proven = false;
            bool replaced = false; // SwitchH265TestFail has stopped the decoder it started with
            std::string what; // the decoder, or why there is none

            std::deque<Pass> passes;
            uint32_t passNumber = 0;
            int64_t lastCoded = -1;
            int64_t next = -1; // the picture the decoder gives next; -1: start at the pass's keyframe

            Slot slots[kMostSlots];
            Slot* shown = nullptr;
            uint32_t askedPass = 0; // the picture the game asked for last,
            int64_t asked = -1;     // whether it was there or not
            bool behind = false; // the picture asked for last was not there
            bool flush = false;  // `next` was moved on: the decoder starts anew at that keyframe
            bool lost = false;   // a picture was damaged: the ones that build on it are left out, up to the next keyframe
            int64_t skipFrom = 0, skipTo = 0; // these pictures are left out: the decoder goes on at a keyframe that is still to come
            int failures = 0;

            // The picture against the sound (SwitchMediaLog): the movie's clock is the picture the game asks for, the sound's what the mixer has
            // handed over since the first picture of this pass.
            uint32_t clockPass = 0, clockPicture = 0;
            uint64_t clockSamples = 0, clocks = 0;
            double clockLeast = 0, clockMost = 0, clockLast = 0, lateMs = 0, lateMost = 0, stillMost = 0;
            uint32_t clockChanged = 0; // the picture asked for when the picture shown changed last
            int64_t clockShown = -1;
            uint64_t clockNew = 0, clockBreaks = 0;
            double offSum = 0, offWorst = 0; // each new picture against the sound
            uint32_t offWorstAt = 0;

            Chunk chunks[2];

            // For the log.
            double pictureMs = 0; // what the last few pictures took, each
            uint64_t decoded = 0, failed = 0, taken = 0, waited = 0, unseen = 0, chunkWaits = 0, late = 0, skipped = 0, none = 0;
            double decodeMs = 0, decodeMost = 0, copyMs = 0, waitMs = 0, waitMost = 0, readMs = 0, readMost = 0, openMs = 0;
            uint64_t reads = 0;
        };

        Mutex g_mutex;
        Signal g_work, g_read, g_ready; // for the decoder thread, for the reader thread, for whoever waits for a picture
        std::map<uint32_t, std::unique_ptr<Player>> g_players;
        std::vector<Slot> g_spareSlots; // frame buffers of closed movies
        bool g_forGame = false;         // the game reads a packed movie: something to unpack for it
        bool g_worked = false;          // some movie decoded in this session
        uint32_t g_pictures = 0;        // of all movies
        uint32_t g_timed = 0;           // pictures of all movies and what they took, but for each movie's first
        double g_timedMs = 0;
        int g_hardwareFailures = 0;     // of the decoder thread alone: the video decoder did not open, or stopped in the middle
        uint32_t g_hardwarePictures = 0; // of the decoder thread alone, for SwitchH265TestFail
        std::string g_no;               // why no movie is played from now on: the video decoder did not open, or is too slow
        int g_running = -1;             // the threads: 1 they run, 0 they could not be started

        double Ms(int64_t from, int64_t to) { return double(to - from) / 1e6; }

        void ReaderMain();
        void DecoderMain();

        // Under the lock.
        bool Running()
        {
            if (g_running < 0)
            {
                g_running = StartThread("movie read", ReaderMain, 0x10000, g_settings.priority - 1) && StartThread("movie decode", DecoderMain, 0x80000, g_settings.priority) ?
                    1 : 0;
                if (!g_running)
                    LogLine("[movie] the threads for the H.265 movies could not be started");
            }
            return g_running > 0;
        }

        uint32_t KeyframeOf(const Movie& movie, uint32_t picture)
        {
            while (picture > 0 && !movie.frames[picture].keyframe)
                --picture;
            return picture;
        }

        // Under the lock: the movie's player, made when there is none.
        Player* Of(uint32_t id)
        {
            const auto it = g_players.find(id);
            if (it != g_players.end())
            {
                it->second->used = NowNs();
                return it->second.get();
            }
            auto movie = FindMovie(id);
            if (!movie || !Running())
                return nullptr;
            auto player = std::make_unique<Player>();
            player->movie = std::move(movie);
            player->used = NowNs();
            return g_players.emplace(id, std::move(player)).first->second.get();
        }

        void Restart(Player& p)
        {
            p.next = -1;
            p.skipFrom = p.skipTo = 0;
            for (Chunk& chunk : p.chunks)
            {
                if (chunk.state == Chunk::Reading)
                    chunk.stale = true;
                else
                    chunk.state = Chunk::Empty;
            }
        }

        void AddPass(Player& p, uint32_t picture)
        {
            // (the first picture heard of can have some before it in the order of display)
            const uint32_t keep = picture > kBefore ? picture - kBefore : 0;
            p.passes.push_back({ ++p.passNumber, KeyframeOf(*p.movie, keep), keep, picture });
            if (p.passes.size() == 1)
                Restart(p);
        }

        // One picture was asked for and one is shown: where both are against the sound.
        void Clock(Player& p, uint32_t picture)
        {
            const uint64_t samples = g_settings.audioSamples();
            const double perPicture = 1e6 / double(std::max(1u, p.movie->fpsMilli));
            const auto clock = [&] { return double(int64_t(picture) - int64_t(p.clockPicture)) * perPicture - double(samples - p.clockSamples) / 48.0; };
            // A start, a jump, or a pause (the sound goes on, the pictures do not): from here on again. Each one is counted.
            if (p.clocks == 0 || p.clockPass != p.shown->pass || std::abs(clock() - p.clockLast) > 400)
            {
                p.clockPass = p.shown->pass;
                p.clockPicture = p.clockChanged = picture;
                p.clockSamples = samples;
                ++p.clockBreaks;
            }
            p.clockLast = clock();
            p.clockLeast = std::min(p.clockLeast, p.clockLast);
            p.clockMost = std::max(p.clockMost, p.clockLast);
            if (p.shown->picture != p.clockShown)
            {
                const double late = std::max(0.0, double(int64_t(picture) - p.shown->picture) * perPicture);
                p.lateMs += late;
                p.lateMost = std::max(p.lateMost, late);
                const double off = p.clockLast - double(int64_t(picture) - p.shown->picture) * perPicture;
                p.offSum += std::abs(off);
                if (std::abs(off) > std::abs(p.offWorst))
                {
                    p.offWorst = off;
                    p.offWorstAt = picture;
                }
                p.clockShown = p.shown->picture;
                p.clockChanged = picture;
                ++p.clockNew;
            }
            p.stillMost = std::max(p.stillMost, double(int64_t(picture) - int64_t(p.clockChanged)) * perPicture);
            ++p.clocks;
        }

        // The game is ahead of the decoder: it leaves out what is before the last keyframe up to the picture asked for. When the game would be at the
        // next keyframe before the decoder has overtaken it, everything up to that one.
        void CatchUp(Player& p, uint32_t picture)
        {
            const int64_t behind = int64_t(picture) - p.next;
            if (p.passes.size() != 1 || p.next < 0 || behind <= 0)
                return;
            const Movie& movie = *p.movie;
            const int64_t key = KeyframeOf(movie, picture);
            const double perPicture = 1e6 / double(std::max(1u, movie.fpsMilli));
            const double each = p.pictureMs;
            const double needed = each > 0.9 * perPicture ? 1e9 : double(int64_t(picture) - std::max(key, p.next) + 1) * each / (1 - each / perPicture);
            int64_t to = key;
            if (behind > kMostLate && int64_t(picture) - key > kMostLate)
            {
                int64_t after = int64_t(picture) + 1;
                while (after < int64_t(movie.frames.size()) && !movie.frames[size_t(after)].keyframe)
                    ++after;
                // (no keyframe any more: it goes on, and may still get there)
                if (after < int64_t(movie.frames.size()) && needed > double(after - int64_t(picture)) * perPicture)
                {
                    to = after;
                    p.skipFrom = p.next;
                    p.skipTo = to;
                }
            }
            if (to > p.next)
            {
                p.skipped += uint64_t(to - p.next);
                p.next = to;
                p.flush = true;
                g_read.Wake();
            }
        }

        // ---- the reader ------------------------------------------------------------------------------------------------------------------

        // The piece of the file a player needs next: the one its next picture is in, or the one after it.
        Chunk* Wanted(Player& p)
        {
            if (p.passes.empty() || p.broken)
                return nullptr;
            const uint32_t count = uint32_t(p.movie->frames.size());
            uint32_t at = p.next >= 0 ? uint32_t(p.next) : p.passes.front().start;
            const uint32_t now = at; // the picture the decoder takes next
            for (int ahead = 0; ahead < 2 && at < count; ++ahead)
            {
                Chunk* holds = nullptr;
                for (Chunk& chunk : p.chunks)
                {
                    if (chunk.state != Chunk::Empty && !chunk.stale && at >= chunk.first && at < chunk.last)
                        holds = &chunk;
                }
                if (holds)
                {
                    if (holds->state != Chunk::Full)
                        return nullptr; // on its way, or not to be had
                    at = holds->last;
                    continue;
                }
                for (Chunk& chunk : p.chunks)
                {
                    const bool needed = now >= chunk.first && now < chunk.last;
                    if (chunk.decoding || chunk.state == Chunk::Reading || (chunk.state != Chunk::Empty && needed))
                        continue;
                    uint32_t last = at + 1;
                    while (last < count && p.movie->FrameBytes(at, last + 1) <= kChunkBytes)
                        ++last;
                    chunk.first = at;
                    chunk.last = last;
                    chunk.state = Chunk::Reading;
                    chunk.stale = false;
                    return &chunk;
                }
                return nullptr;
            }
            return nullptr;
        }

        void ReaderMain()
        {
            Lock lock(g_mutex);
            for (;;)
            {
                if (g_forGame)
                {
                    g_forGame = false;
                    lock.unlock();
                    while (UnpackForGame()) {}
                    lock.lock();
                    continue;
                }
                Player* player = nullptr;
                Chunk* chunk = nullptr;
                for (auto& [id, p] : g_players)
                {
                    if ((chunk = Wanted(*p)) != nullptr)
                    {
                        player = p.get();
                        break;
                    }
                }
                if (!chunk)
                {
                    g_read.Wait(lock);
                    continue;
                }
                // (a player with a chunk being read is not closed)
                const uint32_t first = chunk->first, last = chunk->last;
                lock.unlock();
                const int64_t start = NowNs();
                uint8_t* const to = chunk->bytes.Need(size_t(player->movie->FrameBytes(first, last)));
                const bool good = player->movie->ReadFrames(first, last, to);
                const double ms = Ms(start, NowNs());
                lock.lock();
                chunk->state = chunk->stale ? Chunk::Empty : good ? Chunk::Full : Chunk::Bad;
                chunk->stale = false;
                ++player->reads;
                player->readMs += ms;
                player->readMost = std::max(player->readMost, ms);
                g_work.WakeAll();
            }
        }

        // ---- the decoder ------------------------------------------------------------------------------------------------------------------

        // Under the lock: a frame buffer to decode into. None: the game has to show one first.
        Slot* FreeSlot(Player& p, uint32_t bytes)
        {
            Slot* unmade = nullptr;
            Slot* old = nullptr;
            for (Slot& slot : p.slots)
            {
                if (slot.writing || &slot == p.shown)
                    continue;
                if (!slot.guest)
                {
                    unmade = unmade ? unmade : &slot;
                    continue;
                }
                if (slot.picture < 0)
                    return &slot;
                // Shown, or passed over: older than what is on the screen, or than what the game asks for by now.
                const auto before = [&](uint32_t pass, int64_t picture) { return slot.pass < pass || (slot.pass == pass && slot.picture < picture); };
                if ((p.shown && before(p.shown->pass, p.shown->picture)) || before(p.askedPass, p.asked))
                {
                    if (!old || slot.pass < old->pass || (slot.pass == old->pass && slot.picture < old->picture))
                        old = &slot;
                }
            }
            if (old)
                return old;
            if (!unmade)
                return nullptr;
            for (auto it = g_spareSlots.begin(); it != g_spareSlots.end(); ++it)
            {
                if (it->bytes == bytes)
                {
                    *unmade = *it;
                    g_spareSlots.erase(it);
                    return unmade;
                }
            }
            unmade->guest = g_settings.allocate(bytes, &unmade->host);
            unmade->bytes = bytes;
            unmade->picture = -1;
            return unmade->guest ? unmade : nullptr;
        }

        // The game waits for a picture that is not coming, with every frame buffer full: the ones it did not ask for make room.
        Slot* TakenSlot(Player& p)
        {
            Slot* least = nullptr;
            for (Slot& slot : p.slots)
            {
                if (slot.guest && !slot.writing && &slot != p.shown &&
                    (!least || slot.pass < least->pass || (slot.pass == least->pass && slot.picture < least->picture)))
                    least = &slot;
            }
            return least;
        }

        void CopyPicture(const NxvPicture& picture, uint32_t width, uint32_t height, uint8_t* to)
        {
            const Planes planes = PlanesOf(width, height);
            const uint32_t w = std::min<uint32_t>(width, uint32_t(picture.width)), h = std::min<uint32_t>(height, uint32_t(picture.height));
            for (uint32_t y = 0; y < h; ++y)
                memcpy(to + size_t(y) * planes.yPitch, picture.data[0] + ptrdiff_t(y) * picture.linesize[0], w);
            const uint32_t cw = w / 2, ch = h / 2;
            for (uint32_t y = 0; y < ch; ++y)
            {
                uint8_t* const u = to + planes.cb + size_t(y) * planes.cPitch;
                uint8_t* const v = to + planes.cr + size_t(y) * planes.cPitch;
                if (!picture.nv12)
                {
                    memcpy(u, picture.data[1] + ptrdiff_t(y) * picture.linesize[1], cw);
                    memcpy(v, picture.data[2] + ptrdiff_t(y) * picture.linesize[2], cw);
                    continue;
                }
                const uint8_t* const uv = picture.data[1] + ptrdiff_t(y) * picture.linesize[1];
                uint32_t x = 0;
#ifdef __aarch64__
                for (; x + 16 <= cw; x += 16)
                {
                    const uint8x16x2_t pair = vld2q_u8(uv + 2 * x);
                    vst1q_u8(u + x, pair.val[0]);
                    vst1q_u8(v + x, pair.val[1]);
                }
#endif
                for (; x < cw; ++x)
                {
                    u[x] = uv[2 * x];
                    v[x] = uv[2 * x + 1];
                }
            }
        }

        void Report(const Player& p, const char* when)
        {
            if (p.clocks)
                LogLine(fmt::format("[movie] {} ({}): picture against sound: a new picture {:.0f} ms apart on average, {:+.0f} ms at worst (at picture {}); {} pictures asked for, {} different ones shown, {:.1f} ms late on average, {:.0f} ms at most; one stood "
                    "still for {:.0f} ms at most; the movie's clock against the sound {:+.0f} to {:+.0f} ms, {:+.0f} ms at last, {} starts, jumps and pauses", p.movie->name,
                    when, p.offSum / double(std::max<uint64_t>(p.clockNew, 1)), p.offWorst, p.offWorstAt, p.clocks, p.clockNew, p.lateMs / double(std::max<uint64_t>(p.clockNew, 1)), p.lateMost, p.stillMost, p.clockLeast, p.clockMost, p.clockLast, p.clockBreaks));
            const double n = double(std::max<uint64_t>(p.decoded, 1));
            LogLine(fmt::format("[movie] {} ({}): {} pictures decoded ahead, {:.2f} ms each ({:.1f} the longest) and {:.2f} ms to lay out; {} shown, the "
                "game waited for {} of them, {:.1f} ms in all ({:.1f} the longest); {} came late, {} were passed over, {} times black; {} failed; {} reads of {:.1f} ms ({:.1f} the longest), {} waits for one",
                p.movie->name, when, p.decoded, p.decodeMs / n, p.decodeMost, p.copyMs / n, p.taken, p.waited, p.waitMs, p.waitMost, p.late, p.skipped, p.none, p.failed, p.reads,
                p.readMs / double(std::max<uint64_t>(p.reads, 1)), p.readMost, p.chunkWaits));
            if (const uint64_t bytes = g_unpackCost.bytes.load())
            {
                const double ms = double(g_unpackCost.ns.load()) / 1e6, seconds = double(std::max(1u, g_pictures)) / 30;
                LogLine(fmt::format("[movie] all movies so far: {:.1f} MB of packed files unpacked on the reader's thread in {:.1f} ms, {:.2f} ms for a second of movie ({:.1f} ms the longest "
                    "piece); the game waited for {} pieces, {:.1f} ms in all ({:.1f} the longest), and unpacked {} itself", double(bytes) / 1e6, ms, ms / seconds,
                    double(g_unpackCost.longest.load()) / 1e6, g_unpackCost.gameWaits.load(), double(g_unpackCost.gameWaitNs.load()) / 1e6,
                    double(g_unpackCost.gameWaitMost.load()) / 1e6, g_unpackCost.inGame.load()));
            }
            if (!g_settings.log || !p.decoder)
                return;
            NxvStats st;
            nxv_stats(p.decoder, &st);
            const double f = double(std::max<uint64_t>(st.frames, 1));
            LogLine(fmt::format("[movie] {}: a picture sent {:.2f} ms, received {:.2f} ms, taken out {:.2f} ms ({} by the VIC, {} by the CPU); NVDEC {} MHz, VIC "
                "{} MHz", p.movie->name, st.send_ms / f, st.receive_ms / f, st.transfer_ms / f, st.vic_frames, st.cpu_frames, st.nvdec_hz / 1000000,
                st.vic_hz / 1000000));
        }

        // The movie's decoder: the Switch's own, or FFmpeg's on the processor, which nxv_open takes by itself when the other one does not open.
        void OpenDecoder(Player& p, std::string& what)
        {
            const bool hardware = g_settings.hardware && g_hardwareFailures < kMostTries, test = hardware && g_settings.testFail == 1;
            char why[256] = {};
            p.decoder = nxv_open(NXV_HEVC, nullptr, 0, int(p.movie->width), int(p.movie->height), hardware && !test ? 1 : 0, why, sizeof(why));
            what = p.decoder ? why : "the H.265 decoder did not open";
            if (test)
                what += ", SwitchH265TestFail";
            else if (g_settings.hardware && !hardware)
                what += ", the Switch's video decoder failed before";
            if (hardware && p.decoder && !nxv_is_hw(p.decoder))
                ++g_hardwareFailures;
        }

        // The one that FFmpeg's on the processor can take over from: the Switch's own. With SwitchH265Hardware off, for SwitchH265TestFail (an emulator has no
        // H.265 of the Switch's), FFmpeg's plays its part up to the picture where it is to stop.
        bool Replaceable(const Player& p)
        {
            return p.decoder && (nxv_is_hw(p.decoder) || (g_settings.testFail > 1 && !g_settings.hardware && !p.replaced && g_hardwareFailures < kMostTries));
        }

        int Decode(Player& p, const uint8_t* bytes, uint32_t size, NxvPicture* out)
        {
            if (Replaceable(p) && ++g_hardwarePictures >= uint32_t(g_settings.testFail) && g_settings.testFail > 1)
                return -1;
            return nxv_decode(p.decoder, bytes, int(size), out);
        }

        // One picture of a player, if there is anything to do for it. Leaves the lock while it decodes.
        bool Step(Lock& lock, Player& p)
        {
            if (p.broken)
                return false;
            while (p.passes.size() > 1 && p.next > int64_t(p.passes.front().last))
            {
                p.passes.pop_front();
                Restart(p);
            }
            if (p.passes.empty() || p.next > int64_t(p.passes.front().last))
                return false;

            const Movie& movie = *p.movie;
            const Pass pass = p.passes.front();
            const uint32_t picture = p.next < 0 ? pass.start : uint32_t(p.next);
            if (picture >= movie.frames.size())
                return false;

            Chunk* chunk = nullptr;
            for (Chunk& c : p.chunks)
            {
                if (c.state != Chunk::Empty && !c.stale && picture >= c.first && picture < c.last)
                    chunk = &c;
            }
            if (!chunk || chunk->state == Chunk::Reading)
            {
                ++p.chunkWaits;
                g_read.Wake();
                return false; // the reader wakes this thread
            }

            const bool keep = picture >= pass.keep; // (before it: on the way from the keyframe)
            const Planes planes = PlanesOf(movie.width, movie.height);
            Slot* slot = nullptr;
            if (keep)
            {
                slot = FreeSlot(p, planes.bytes);
                if (!slot && p.waiting)
                    slot = TakenSlot(p);
                if (!slot)
                    return false;
                slot->writing = true;
                slot->picture = -1;
            }
            const Slot* const before = p.shown;
            chunk->decoding = true;
            const bool read = chunk->state == Chunk::Full;
            const bool restart = p.next < 0 || p.flush;
            p.flush = false;
            p.next = int64_t(picture) + 1;
            lock.unlock();

            const int64_t start = NowNs();
            double openMs = 0;
            std::string what = p.what;
            if (!p.opened)
            {
                p.opened = true;
                OpenDecoder(p, what);
                openMs = Ms(start, NowNs());
            }
            else if (restart && p.decoder)
            {
                nxv_flush(p.decoder);
            }

            const Movie::Frame& frame = movie.frames[picture];
            const uint8_t* const bytes = chunk->bytes.data() + (frame.offset - movie.frames[chunk->first].offset);
            const int64_t decodeStart = NowNs();
            NxvPicture out{};
            const bool whole = read && Crc32(bytes, frame.size) == frame.crc;
            bool lost = whole && p.lost && !frame.keyframe; // (`lost` is this thread's own)
            const bool hardware = Replaceable(p), asked = p.decoder && whole && !lost;
            int result = asked ? Decode(p, bytes, frame.size, &out) : -1;
            // The Switch's video decoder stops in the middle: FFmpeg's on the processor takes over. It knows none of the pictures so far, so it starts at
            // the last keyframe again; the last picture stays meanwhile and the sound goes on. CatchUp goes on at the next keyframe instead when the
            // decoder would not be back in time before it (4 seconds at most).
            bool changed = false;
            uint32_t unseen = picture; // the first one without a picture
            if (hardware && asked)
            {
                p.nothing = result == 0 ? p.nothing + 1 : 0;
                changed = result < 0 || p.nothing >= kMostNone || !Replaceable(p); // (nxv_decode changes by itself when the packet is not taken)
            }
            if (changed)
            {
                if (p.nothing)
                    unseen = picture - std::min(picture, uint32_t(p.nothing) - 1);
                p.nothing = 0;
                const bool replace = Replaceable(p);
                ++g_hardwareFailures;
                if (replace)
                {
                    char why[256] = {};
                    p.replaced = true;
                    nxv_close(p.decoder);
                    p.decoder = nxv_open(NXV_HEVC, nullptr, 0, int(movie.width), int(movie.height), 0, why, sizeof(why));
                    what = p.decoder ? why : "the H.265 decoder did not open again";
                    result = p.decoder && frame.keyframe ? nxv_decode(p.decoder, bytes, int(frame.size), &out) : -1;
                }
                else
                {
                    what = "FFmpeg on the CPU";
                }
                lost = !frame.keyframe;
                if (lost)
                    result = -1;
            }
            p.lost = !whole || lost;
            if (g_settings.testDelayMs > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(g_settings.testDelayMs));
            const int64_t decodeEnd = NowNs();
            const bool good = result == 1 && out.data[0] && out.width >= int(movie.width) && out.height >= int(movie.height);
            if (slot && good)
            {
                CopyPicture(out, movie.width, movie.height, slot->host);
            }
            else if (slot)
            {
                // The picture before it once more, or black.
                if (before && before->guest && before->bytes == slot->bytes)
                {
                    memcpy(slot->host, before->host, slot->bytes);
                }
                else
                {
                    memset(slot->host, 16, planes.cb);
                    memset(slot->host + planes.cb, 128, planes.bytes - planes.cb);
                }
            }
            const int64_t end = NowNs();

            lock.lock();
            chunk->decoding = false;
            p.what = what;
            bool again = false;
            const double decodeMs = Ms(decodeStart, decodeEnd);
            if (openMs > 0)
            {
                p.openMs = openMs;
                LogLine(fmt::format("[movie] {}: {}; opened in {:.1f} ms, the first picture in {:.1f} ms", movie.name, p.what, openMs, decodeMs));
            }
            if (changed)
            {
                p.pictureMs = 0; // (the other decoder's)
                p.cold = kCold;
                const uint32_t key = KeyframeOf(movie, unseen);
                LogLine(fmt::format("[movie] {}: the Switch's video decoder gave no picture {}{}: {} from here on, from the keyframe {} again", movie.name, unseen,
                    g_settings.testFail > 1 ? " (SwitchH265TestFail)" : "", p.what, key));
                // (`next` is another one when the game has started anew or jumped meanwhile: that begins at a keyframe anyway.)
                again = lost && p.decoder && !p.flush && !p.passes.empty() && p.next == int64_t(picture) + 1;
                if (again)
                {
                    Pass& front = p.passes.front();
                    front.start = key;
                    front.keep = std::max(front.keep, unseen);
                    Restart(p);
                    for (Slot& s : p.slots)
                    {
                        if (s.guest && &s != p.shown && s.pass == front.number && s.picture >= int64_t(unseen))
                            s.picture = -1; // (what stood in for a picture that did not come)
                    }
                }
            }
            ++p.decoded;
            ++g_pictures;
            p.decodeMs += decodeMs;
            p.decodeMost = std::max(p.decodeMost, decodeMs);
            p.copyMs += Ms(decodeEnd, end);
            if (good && p.cold > 0)
            {
                --p.cold;
            }
            else if (p.decoded > 1 && good)
            {
                // (the first one is not counted: it can take long)
                p.pictureMs = p.pictureMs == 0 ? Ms(decodeStart, end) : 0.75 * p.pictureMs + 0.25 * Ms(decodeStart, end);
                ++g_timed;
                g_timedMs += Ms(decodeStart, end);
            }
            if (good)
            {
                p.failures = 0;
                p.proven = true;
                g_worked = true;
                // Asked for the Switch's video decoder, and it did not open or stopped (the processor decodes instead) or is too slow: from the next movie
                // on the game plays its own files, those that are there. Not with SwitchH265Hardware off, which asks for the processor;
                // SwitchH265TestDelay makes it slow on purpose.
                if (g_no.empty() && (g_settings.hardware || g_settings.testDelayMs > 0))
                {
                    const double ms = g_timedMs / double(std::max(1u, g_timed));
                    if (g_settings.hardware && !nxv_is_hw(p.decoder))
                        g_no = fmt::format("the Switch's video decoder does not work ({})", p.what);
                    else if (g_timed >= (p.skipped ? kSlowSkipped : kSlowPictures) && ms > kMostPictureMs)
                        g_no = fmt::format("decoding is too slow, {:.1f} ms a picture ({})", ms, p.what);
                    // (That the processor decodes is in the log already.)
                    if (!g_no.empty() && (!movie.alone || nxv_is_hw(p.decoder)))
                        LogLine(fmt::format("[movie] {}: {}: {}", movie.name, g_no, movie.alone ? "it plays all the same, the game's own file is not there" :
                            "the game's own files play from the next movie on"));
                }
            }
            else if (lost)
            {
                ++p.failed;
            }
            else
            {
                if (!whole)
                {
                    // The game gets the bytes of its own file from its next read on, and at the next start.
                    p.movie->picturesDamaged = true;
                    p.movie->refused = true;
                }
                if (p.failed++ < 4)
                    LogLine(fmt::format("[movie] {}: picture {} {}", movie.name, picture, !p.decoder ? "has no decoder" : !whole ? "is damaged in the file" : "did not decode"));
                // (Without another file it is tried up to the end: a later keyframe may bring the pictures back.)
                if ((++p.failures >= kMostFailures && !movie.alone) || !p.decoder)
                {
                    p.broken = true;
                    p.movie->refused = true;
                    LogLine(fmt::format("[movie] {}: its H.265 pictures are given up; {}", movie.name, movie.alone ? "there is no other file, so only its sound plays" :
                        "the game's own file plays from its next start on"));
                }
            }
            if (slot)
            {
                slot->writing = false;
                slot->picture = again ? -1 : int64_t(picture);
                slot->pass = pass.number;
            }
            // A piece that is used up makes room for the one after the next.
            if (p.next == int64_t(chunk->last) && chunk->state != Chunk::Reading)
            {
                chunk->state = Chunk::Empty;
                g_read.Wake();
            }
            g_ready.WakeAll();
            if (g_settings.log && p.decoded % 300 == 0)
                Report(p, "so far");
            return true;
        }

        void CloseIdle(Lock& lock)
        {
            const int64_t now = NowNs();
            for (auto it = g_players.begin(); it != g_players.end();)
            {
                Player& p = *it->second;
                const bool busy = p.waiting || p.chunks[0].state == Chunk::Reading || p.chunks[1].state == Chunk::Reading;
                if (busy || now - p.used < kIdleNs)
                {
                    ++it;
                    continue;
                }
                if (p.taken || g_settings.log)
                    Report(p, "closed");
                for (const Slot& slot : p.slots)
                {
                    if (slot.guest)
                    {
                        g_spareSlots.push_back(slot);
                        g_spareSlots.back().picture = -1;
                    }
                }
                std::unique_ptr<Player> gone = std::move(it->second);
                it = g_players.erase(it);
                lock.unlock();
                if (gone->decoder)
                    nxv_close(gone->decoder);
                gone.reset();
                lock.lock();
                it = g_players.begin(); // (the map may have changed meanwhile)
            }
        }

        void DecoderMain()
        {
            Lock lock(g_mutex);
            for (;;)
            {
                bool any = false;
                std::vector<uint32_t> ids;
                for (const auto& [id, p] : g_players)
                {
                    // The ones somebody waits for first.
                    if (p->waiting)
                        ids.insert(ids.begin(), id);
                    else
                        ids.push_back(id);
                }
                for (const uint32_t id : ids)
                {
                    const auto it = g_players.find(id);
                    if (it != g_players.end() && Step(lock, *it->second))
                        any = true;
                }
                if (any)
                    continue;
                CloseIdle(lock);
                if (g_players.empty())
                    g_work.Wait(lock);
                else
                    g_work.WaitFor(lock, 1'000'000'000);
            }
        }
    }

    void SetUp(const Settings& settings)
    {
        g_settings = settings;
        g_wakeReader = []
            {
                Lock lock(g_mutex);
                if (!Running())
                    return false;
                g_forGame = true;
                g_read.Wake();
                return true;
            };
    }

    void TryOut(uint32_t movie)
    {
        Lock lock(g_mutex);
        Player* const p = Of(movie);
        if (!p || !p->passes.empty())
            return;
        AddPass(*p, 0);
        g_read.Wake();
        g_work.Wake();
    }

    bool CanPlay(uint32_t movie, std::string& why)
    {
        Lock lock(g_mutex);
        const auto file = FindMovie(movie);
        const bool alone = file && file->alone;
        if (!g_no.empty() && !alone)
        {
            why = g_no;
            return false;
        }
        Player* const p = Of(movie);
        if (!p)
        {
            why = "its threads did not start";
            return false;
        }
        if (p->broken && alone)
        {
            // A new start, and there is nothing else to play: the decoder is opened once more.
            p->broken = false;
            p->failures = 0;
            p->opened = p->decoder != nullptr;
            p->passes.clear();
            Restart(*p);
        }
        if (p->broken)
        {
            why = p->what;
            return false;
        }
        if (p->passes.empty())
        {
            AddPass(*p, 0);
            g_read.Wake();
            g_work.Wake();
        }
        if (!g_worked && !alone)
        {
            // TryOut's movie should have answered long ago.
            ++p->waiting;
            const int64_t end = NowNs() + kMostWaitNs;
            for (int64_t left; !g_worked && g_no.empty() && !p->failed && !p->broken && (left = end - NowNs()) > 0;)
                g_ready.WaitFor(lock, left);
            --p->waiting;
        }
        if (!g_no.empty())
            why = g_no;
        else if (!g_worked)
            why = p->failed ? p->decoder ? "its first picture did not decode" : p->what : "the decoder has not shown yet that it works";
        return g_worked && g_no.empty();
    }

    void Coming(uint32_t movie, uint32_t picture)
    {
        std::lock_guard lock(g_mutex);
        Player* const p = Of(movie);
        if (!p || p->broken || picture >= p->movie->frames.size())
            return;
        const int64_t coded = p->movie->codedPlace[picture];
        if (coded <= p->lastCoded || p->passes.empty())
        {
            AddPass(*p, picture); // the movie from its start again, or from somewhere else
        }
        else
        {
            Pass& pass = p->passes.back();
            // A jump ahead: from the last keyframe before it, when that is ahead of what is on its way already.
            if (picture > pass.last + 4 * kBefore && KeyframeOf(*p->movie, picture - kBefore) > pass.last)
                AddPass(*p, picture);
            else
                pass.last = std::max(pass.last, picture);
        }
        p->lastCoded = coded;
        g_read.Wake();
        g_work.Wake();
    }

    uint32_t Take(uint32_t movie, uint32_t picture, uint32_t width, uint32_t height)
    {
        Lock lock(g_mutex);
        Player* const p = Of(movie);
        if (!p || picture >= p->movie->frames.size() || width != p->movie->width || height != p->movie->height)
            return 0;

        const auto find = [&]() -> Slot*
            {
                Slot* found = nullptr;
                for (Slot& slot : p->slots)
                {
                    if (slot.guest && !slot.writing && slot.picture == int64_t(picture) && (!found || slot.pass < found->pass) &&
                        (!p->shown || slot.pass >= p->shown->pass))
                        found = &slot;
                }
                return found;
            };
        // The pass the picture is on its way in, 0: none.
        const auto coming = [&]() -> uint32_t
            {
                for (size_t i = 0; i < p->passes.size(); ++i)
                {
                    const Pass& pass = p->passes[i];
                    const int64_t from = i == 0 && p->next >= 0 ? p->next : int64_t(pass.start);
                    if (int64_t(picture) >= from && picture <= pass.last)
                        return pass.number;
                }
                for (const Slot& s : p->slots)
                {
                    if (s.writing)
                        return p->passes.empty() ? p->passNumber : p->passes.front().number;
                }
                return 0;
            };

        if (p->skipTo && (int64_t(picture) >= p->skipTo || int64_t(picture) < p->skipFrom))
        {
            p->skipTo = 0;
            p->behind = false;
        }
        Slot* slot = find();
        if (!slot && !p->broken && p->skipTo)
        {
            ++p->late; // left out: the picture before it stays
        }
        else if (!slot && !p->broken)
        {
            // One frame at most, and not at all while the decoder is behind already.
            const int64_t start = NowNs();
            const int64_t end = start + (p->behind ? 0 : kMostWaitNs);
            uint32_t pass = 0;
            ++p->waiting;
            while (!(slot = find()) && !p->broken)
            {
                if (!(pass = coming()))
                {
                    // Not there and not coming (its frame buffer was needed, or the player was closed meanwhile): from its keyframe again.
                    ++p->unseen;
                    AddPass(*p, picture);
                    pass = p->passNumber;
                }
                // The game is in a later pass than the decoder: what is left of the ones before is not wanted any more.
                const auto now = std::find_if(p->passes.begin(), p->passes.end(), [&](const Pass& a) { return a.number == pass; });
                if (now != p->passes.end() && now != p->passes.begin())
                {
                    p->passes.erase(p->passes.begin(), now);
                    Restart(*p);
                }
                p->askedPass = pass;
                p->asked = picture;
                g_read.Wake();
                g_work.Wake();
                const int64_t left = end - NowNs();
                if (left <= 0)
                    break;
                g_ready.WaitFor(lock, left);
            }
            --p->waiting;
            const double ms = Ms(start, NowNs());
            ++p->waited;
            p->waitMs += ms;
            p->waitMost = std::max(p->waitMost, ms);
            p->behind = !slot;
            if (!slot && !p->broken)
            {
                ++p->late;
                // The newest there is of this pass, when it is not too old.
                for (Slot& s : p->slots)
                {
                    if (s.guest && !s.writing && s.pass == pass && s.picture >= 0 && s.picture < int64_t(picture) && s.picture + kMostLate >= int64_t(picture) &&
                        (!slot || s.picture > slot->picture) && (!p->shown || s.pass > p->shown->pass || s.picture > p->shown->picture))
                        slot = &s;
                }
                CatchUp(*p, picture);
            }
        }
        else
        {
            p->behind = false;
        }
        if (slot)
        {
            p->shown = slot;
            p->askedPass = slot->pass;
            ++p->taken;
        }
        else if (p->shown)
        {
            slot = p->shown; // the one before, rather than nothing
        }
        else
        {
            ++p->none;
        }
        p->asked = picture;
        if (g_settings.log && slot && g_settings.audioSamples)
            Clock(*p, picture);
        g_work.Wake(); // a frame buffer may be free now
        return slot ? slot->guest : 0;
    }
}
