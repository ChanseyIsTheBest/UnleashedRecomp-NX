// The movies' pictures from H.265 (NAME.hevc, media/movie_file.h; SwitchH265Movies): the two places where the game's movie player (CRI
// Sofdec: MWSFD 4.57 over CRI MPV 2.033) meets the port's (media/movie_player.h).
//
// After rr6-nx's movie hooks (Ridge Racer 6, MWSFD 3.71 over MPV 1.976; app/src/cpu/rr6_hevc_movies.cpp, GPL-3.0), which did it at the first
// slice of a picture and decoded on the game's thread when it took a picture. Here:
//
//   sub_831A32D8(mpv, sj)    MPV: all slices of one picture. `sj` is CRI's stream joint with the picture's bytes; its functions are
//                            GetChunk +24, UngetChunk +28 and PutChunk +32, line 1 the bytes not read yet and line 0 those done with. A picture
//                            whose first slice carries the tag is done with at once: the bytes up to the tag's end are taken from the stream
//                            as the slice decoder takes its slice header (the rest of the picture is zeros, which the search for the next
//                            start code passes over), the picture's state is what it is after its last macroblock, and the tag is written
//                            at the start of its Y plane.
//   sub_83180F10(ply, frm)   MWSFD: mwPlyGetCurFrm, the picture to show: frm +0 its frame buffer (Y; Cb and Cr after it), +12 / +16 its width and
//                            height. A frame buffer that starts with a tag is exchanged for the H.265 picture's, in frm only: the player goes
//                            on with its own (mwPlyRelCurFrm). The game copies the planes out of it (sub_82AE3250, or mwPlyFx in sub_82AE2900).
//
// Which picture is due, the sound, pausing, skipping and looping stay CRI's.
#include <stdafx.h>

#if defined(__SWITCH__)

#include <apu/audio.h>
#include <kernel/function.h>
#include <kernel/heap.h>
#include <kernel/memory.h>
#include <media/movie_file.h>
#include <media/movie_player.h>
#include <media/stand_in.h>
#include <user/config.h>
#include "movie_hevc_patches.h"

namespace
{
#ifdef UNLEASHED_RECOMP_NXVIDEO
    // Fields of MPV 2.033's decoder.
    constexpr uint32_t kSlices = 5040;         // u16, this picture's slices so far
    constexpr uint32_t kPlaneY = 5052;         // the picture's planes: Cb, Cr, Y at +5044, +5048, +5052
    constexpr uint32_t kLastDone = 5208;       // the macroblock done last
    constexpr uint32_t kLastOfPicture = 5220;  // the picture's last macroblock

    constexpr uint32_t kLook = 64; // where a picture's first slice start code can be (zeros before it)

    // Two of CRI's chunks (address, length) in the game's memory, for the stream joint's functions. Two movies can play at once, each on
    // whichever thread the game decodes it.
    thread_local be<uint32_t>* t_chunks = nullptr;

    bool TaggedPicture(uint32_t mpv, uint32_t sj, uint8_t* base)
    {
        if (!t_chunks)
        {
            t_chunks = reinterpret_cast<be<uint32_t>*>(g_userHeap.Alloc(16));
            if (!t_chunks)
                return false;
        }

        const uint32_t functions = PPC_LOAD_U32(sj);
        const uint32_t getChunk = PPC_LOAD_U32(functions + 24), ungetChunk = PPC_LOAD_U32(functions + 28), putChunk = PPC_LOAD_U32(functions + 32);
        be<uint32_t>* const taken = t_chunks;
        be<uint32_t>* const rest = t_chunks + 2;

        GuestToHostFunction<void>(getChunk, sj, 1u, 0x7FFFFFFFu, taken);
        const uint32_t address = taken[0], length = taken[1];

        uint32_t movie = 0, picture = 0, used = 0;
        if (address != 0 && length >= 5 + media::kMovieTagBytes)
        {
            const uint8_t* const bytes = base + address;
            const uint32_t end = std::min(length - (5 + media::kMovieTagBytes), kLook);
            for (uint32_t at = 0; at <= end; at++)
            {
                if (bytes[at] != 0)
                    break;
                if (bytes[at + 1] == 0 && bytes[at + 2] == 1)
                {
                    // A slice (01 to AF), its quantiser byte, the tag.
                    if (bytes[at + 3] >= 0x01 && bytes[at + 3] <= 0xAF && media::ParseMovieTag(bytes + at + 5, &movie, &picture))
                        used = at + 5 + media::kMovieTagBytes;
                    break;
                }
            }
        }

        if (used == 0)
        {
            GuestToHostFunction<void>(ungetChunk, sj, 1u, taken);
            return false;
        }

        rest[0] = address + used;
        rest[1] = length - used;
        taken[1] = used;
        GuestToHostFunction<void>(putChunk, sj, 0u, taken);
        GuestToHostFunction<void>(ungetChunk, sj, 1u, rest);

        PPC_STORE_U16(mpv + kSlices, 1);
        PPC_STORE_U32(mpv + kLastDone, PPC_LOAD_U32(mpv + kLastOfPicture));
        if (const uint32_t y = PPC_LOAD_U32(mpv + kPlaneY))
            media::MakeMovieTag(movie, picture, base + y);

        media::player::Coming(movie, picture);
        return true;
    }

    uint32_t AllocateFrame(size_t bytes, uint8_t** host)
    {
        void* const memory = g_userHeap.AllocPhysical(bytes, 128);
        *host = static_cast<uint8_t*>(memory);
        return memory ? g_memory.MapVirtual(memory) : 0;
    }
#endif
}

void InitMovies()
{
#ifdef UNLEASHED_RECOMP_NXVIDEO
    media::player::Settings settings;
    settings.hardware = Config::SwitchH265Hardware;
    settings.priority = Config::SwitchH265ThreadPriority;
    settings.log = Config::SwitchMediaLog;
    if (settings.log)
    {
        media::g_countCost = true;
        media::MeasureWaits();
    }
    settings.testDelayMs = std::clamp<int32_t>(Config::SwitchH265TestDelay, 0, 1000);
    settings.testFail = std::max<int32_t>(Config::SwitchH265TestFail, 0);
    settings.allocate = AllocateFrame;
    settings.audioSamples = [] { return g_xaudioFrames.load(std::memory_order_relaxed) * XAUDIO_NUM_SAMPLES; };
    media::player::SetUp(settings);
    media::g_canPlayMovie = media::player::CanPlay;
    if (const auto movie = media::SomeMovie())
        media::player::TryOut(movie->id);
#else
    media::g_canPlayMovie = [](uint32_t, std::string& why)
        {
            why = "this build has no H.265 decoder";
            return false;
        };
#endif
}

#ifdef UNLEASHED_RECOMP_NXVIDEO
PPC_FUNC_IMPL(__imp__sub_831A32D8);
PPC_FUNC(sub_831A32D8)
{
    if (media::g_anyMovie.load(std::memory_order_relaxed) && ctx.r3.u32 != 0 && ctx.r4.u32 != 0 && TaggedPicture(ctx.r3.u32, ctx.r4.u32, base))
    {
        ctx.r3.u64 = 0;
        return;
    }

    __imp__sub_831A32D8(ctx, base);
}

PPC_FUNC_IMPL(__imp__sub_83180F10);
PPC_FUNC(sub_83180F10)
{
    const uint32_t frame = ctx.r4.u32;
    __imp__sub_83180F10(ctx, base);

    if (!media::g_anyMovie.load(std::memory_order_relaxed) || frame == 0)
        return;

    const uint32_t buffer = PPC_LOAD_U32(frame);
    uint32_t movie, picture;
    if (buffer == 0 || !media::ParseMovieTag(base + buffer, &movie, &picture))
        return;

    const uint32_t width = PPC_LOAD_U32(frame + 12), height = PPC_LOAD_U32(frame + 16);
    if (const uint32_t decoded = media::player::Take(movie, picture, width, height))
    {
        PPC_STORE_U32(frame, decoded);
    }
    else if (width != 0 && height != 0 && width <= 4096 && height <= 4096)
    {
        // Nothing to show: black, not what the frame buffer held.
        const auto planes = media::player::PlanesOf(width, height);
        memset(base + buffer + media::kMovieTagBytes, 16, planes.cb - media::kMovieTagBytes);
        memset(base + buffer + planes.cb, 128, planes.bytes - planes.cb);
    }
}
#endif

#else

void InitMovies()
{
}

#endif
