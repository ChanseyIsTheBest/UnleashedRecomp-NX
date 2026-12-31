// Decodes the pictures of NAME.hevc (movie_file.h) ahead of the game on a thread of its own (os/switch/movie_player_switch.cpp).
//
// The game's movie player goes on as it always did: it reads the file, plays the sound, keeps the time, decides which picture is due. Its
// MPEG decoder is told that each picture is done (patches/movie_hevc_patches.cpp), about five pictures before it is shown, and that place is
// also where this player hears of the picture (Coming). When the game takes a picture to show it, it is given this player's (Take).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace media::player
{
    struct Settings
    {
        bool hardware = true;   // NVDEC; false: FFmpeg's software decoder (Ryujinx has no H.265 on its NVDEC)
        int32_t priority = 0x2C; // of the two threads: above the game's, which Horizon does not time-slice against each other
        bool log = false;
        int32_t testDelayMs = 0; // SwitchH265TestDelay: every picture takes so much longer
        int32_t testFail = 0;    // SwitchH265TestFail: 1: the video decoder does not open; n: from its n-th picture on it gives none
        // A piece of the game's memory: its address there, and here.
        uint32_t (*allocate)(size_t bytes, uint8_t** host) = nullptr;
        // Samples of 48 kHz that the game's mixer has handed over so far (for the log).
        uint64_t (*audioSamples)() = nullptr;
    };
    void SetUp(const Settings& settings);

    // Decodes a movie's first picture in the background, long before the game wants one: whether the decoder opens and works.
    void TryOut(uint32_t movie);

    // Whether the movie can be played here: some picture was decoded, and the decoder is the one asked for and fast enough. Its first picture is
    // decoded meanwhile. Never takes longer than a frame. A movie that is `alone` (movie_file.h) plays whatever this says: with FFmpeg's decoder on
    // the processor when the Switch's does not open or stops in the middle, however slow that is.
    bool CanPlay(uint32_t movie, std::string& why);

    // The game's decoder has come to this picture (its place in display order). In coded order, as the game does.
    void Coming(uint32_t movie, uint32_t picture);

    // The picture to show: the address in the game's memory of a frame buffer as CRI lays them out for width x height, valid until the next
    // Take of this movie. Waits for it when it is not ready yet, a frame at most; then it is the newest there is, and the decoder goes on
    // from the last keyframe before the one asked for. 0: there is none.
    uint32_t Take(uint32_t movie, uint32_t picture, uint32_t width, uint32_t height);

    // CRI's frame buffer: Y (its rows a multiple of 128 bytes apart), Cb, Cr.
    struct Planes
    {
        uint32_t yPitch, cPitch, cb, cr, bytes;
    };
    inline Planes PlanesOf(uint32_t width, uint32_t height)
    {
        const uint32_t w = (width + 15) & ~15u, h = (height + 15) & ~15u;
        Planes p;
        p.yPitch = (w + 127) & ~127u;
        p.cPitch = (w / 2 + 127) & ~127u;
        p.cb = p.yPitch * h;
        p.cr = p.cb + p.cPitch * (h / 2);
        p.bytes = p.cr + p.cPitch * (h / 2);
        return p;
    }
}
