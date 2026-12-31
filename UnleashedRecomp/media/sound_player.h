// The samples of NAME.adxo's sounds (sound_file.h), decoded ahead of the game's sound mixer on a thread of its own.
//
// The game's mixer holds a lock that its main thread waits for, so nothing is decoded in the mixer: it finds the next half second ready and
// copies it. What it asks for without warning is a sound's start: each sound's first 160 ms are decoded when the game reads the file (a bank's
// when it is loaded, a streamed one's when its first blocks are read) and kept, which is also what makes a loop's jump back free. Only a start
// somewhere else, or one that comes before that is done, has to be waited for.
#pragma once

#include <cstdint>

namespace media::sound
{
    struct Settings
    {
        int32_t priority = 0x2D;
        bool log = false; // SwitchMediaLog
    };
    // Before the game opens its first file.
    void SetUp(const Settings& settings);

    // The samples of `blocks` blocks from `block` on, for each channel of the sound 32 a block to out[channel]: big-endian floats, 1.0 for ADX's
    // 32768. Returns how many blocks were written: fewer (0 too) when the rest cannot be had from the Opus file, then or ever after
    // (OriginalBlocks).
    uint32_t Take(uint32_t id, uint32_t block, uint32_t blocks, uint8_t* const* out);

    // The same for a movie's sound, which another thread asks for (CRI's ADXT, a movie's quarter of a second ahead of the mixer): nothing is waited
    // for. False: some of them are not there yet, ask again soon (nothing was written). True: all of them are in out[channel], 1.0 for 32768 and
    // more than that where the fold goes beyond it; a damaged packet is 20 ms of silence.
    bool TakeMovie(uint32_t id, uint32_t block, uint32_t blocks, float* const* out);

    // A piece of an ADX layer of a movie, `frames` of a block for each of its 1 or 2 channels, as 16 bits: Done with how many of them from the first
    // on are the port's (the rest is for another call), Later (TakeMovie's false), or NotOurs. What has
    // not come after two seconds of asking for the same piece is silence, so that a movie never stops for its sound.
    enum class Piece { NotOurs, Later, Done };
    Piece MoviePiece(const uint8_t* in, uint32_t frames, uint32_t channels, int16_t* const* out, uint32_t* done);

    // The same blocks as the game's own file has them, when it is still there: `blocks` for every channel in turn, 18 bytes each.
    bool OriginalBlocks(uint32_t id, uint32_t block, uint32_t blocks, uint8_t* to);

    struct Counts
    {
        uint64_t packets = 0, blocks = 0, waits = 0, late = 0, starts = 0, jumps = 0, heads = 0, damaged = 0, reads = 0;
        double decodeMs = 0, waitMs = 0, waitMost = 0, readMs = 0, soundSeconds = 0;
    };
    Counts GetCounts();
}
