// The game's ADX sounds from Opus (NAME.adxo, media/sound_file.h; SwitchOpusSound): the place where CRI's decoder in the game turns ADX blocks
// into samples.
//
// After Sonic Adventure 2's port on the renut ultimate base (app/src/sa2_adx_opus.cpp, GPL-3.0), whose ADXT has another decoder.
//
//   sub_8316AFE0(state, samples, input, input bytes, consumed*, channels, output**, output samples)
//       The one decoder of all ADX in this game, for the banks in memory and for the streamed sounds, on the sound mixer's thread. Frames of 18
//       bytes a channel; it decodes min(input bytes / (18 * channels), output samples / 32, (samples + 31) / 32) of them, or up to a block with
//       the end mark; 32 floats a block to output[channel], 1.0 for 32768; the bytes used to *consumed; returns the samples of a channel.
//       state: u8 channels, u16 key at +2, the last two samples of each channel from +44 on.
//
// Blocks that carry a tag get their samples from media/sound_player.h, which has them ready. The blocks' order, loops, the end, streaming, volume and
// pitch stay the game's.
//
// The movies' sound (NAME.sfd.hevc, media/movie_file.h; SwitchOpusMovieSound) goes through CRI's older ADXT 10.45, which decodes to 16 bits on a thread
// of its own, a quarter of a second ahead of the mixer:
//
//   sub_831421C0(decoder)
//       One piece of an ADX layer. decoder: +12 its state (0 nothing to do, 1 asked, 2 at work, 3 done), +16 the blocks it decoded, +20 channels,
//       +24 the input, +28 its blocks (of all channels), +32 / +36 the samples of the left and the right one (16 bits), +40 / +44 the last two
//       samples of each. Its caller asks again as long as the state is not 3, so a piece that is not there yet just stays at work.
#include <stdafx.h>

#include <apu/audio.h>
#include <kernel/function.h>
#include <kernel/heap.h>
#include <kernel/memory.h>
#include <media/common.h>
#include <media/movie_file.h>
#include <media/sound_file.h>
#include <media/sound_player.h>
#include <user/config.h>
#include "sound_opus_patches.h"

#if defined(__SWITCH__)

namespace
{
    constexpr uint32_t kHistory = 44;
    constexpr uint32_t kMostOriginal = 64; // frames of the game's own at a time

    // How many frames from `input` on are blocks `block`, `block + 1` and so on of one sound.
    uint32_t TaggedFrames(const uint8_t* input, uint32_t frames, uint32_t channels, uint32_t& id, uint32_t& block)
    {
        uint32_t channel;
        if (!media::ParseSoundTag(input, &id, &block, &channel) || channel != 0)
            return 0;

        uint32_t count = 1;
        for (; count < frames; count++)
        {
            uint32_t nextId, nextBlock;
            if (!media::ParseSoundTag(input + size_t(count) * channels * media::kAdxBlockBytes, &nextId, &nextBlock, &channel) || nextId != id ||
                nextBlock != block + count)
                break;
        }

        return count;
    }
}

// A piece of a movie's sound: false when it is not one of the port's.
static bool DecodeOpusMovieSound(uint32_t decoder, uint8_t* base)
{
    if (!media::g_anySound.load(std::memory_order_relaxed) || decoder == 0)
        return false;
    const uint32_t state = PPC_LOAD_U32(decoder + 12), channels = PPC_LOAD_U32(decoder + 20), input = PPC_LOAD_U32(decoder + 24);
    const uint32_t asked = PPC_LOAD_U32(decoder + 28);
    if ((state != 1 && state != 2) || channels < 1 || channels > 2 || input == 0 || asked < channels || asked > 0x10000)
        return false;
    const uint32_t to[2] = { PPC_LOAD_U32(decoder + 32), channels == 2 ? PPC_LOAD_U32(decoder + 36) : 0 };
    if (to[0] == 0 || (channels == 2 && to[1] == 0))
        return false;

    static thread_local std::vector<int16_t> samples[2];
    int16_t* out[2] = {};
    for (uint32_t c = 0; c < channels; c++)
    {
        samples[c].resize(size_t(asked / channels) * media::kAdxBlockSamples);
        out[c] = samples[c].data();
    }
    uint32_t frames = 0;
    switch (media::sound::MoviePiece(base + input, asked / channels, channels, out, &frames))
    {
    case media::sound::Piece::NotOurs:
        return false;
    case media::sound::Piece::Later:
        PPC_STORE_U32(decoder + 12, 2);
        return true;
    case media::sound::Piece::Done:
        break;
    }

    const size_t total = size_t(frames) * media::kAdxBlockSamples;
    for (uint32_t c = 0; c < channels; c++)
    {
        auto* const written = reinterpret_cast<be<int16_t>*>(base + to[c]);
        for (size_t i = 0; i < total; i++)
            written[i] = out[c][i];
        // The decoder's memory of the sound, in case the game's own blocks follow.
        PPC_STORE_U16(decoder + 40 + 4 * c, uint16_t(out[c][total - 1]));
        PPC_STORE_U16(decoder + 42 + 4 * c, uint16_t(out[c][total - 2]));
    }
    PPC_STORE_U32(decoder + 16, frames * channels);
    PPC_STORE_U32(decoder + 12, 3);
    return true;
}

PPC_FUNC_IMPL(__imp__sub_831421C0);
PPC_FUNC(sub_831421C0)
{
    if (Config::SwitchAudioDump > 0) [[unlikely]]
    {
        // Each movie anew: the first call after three seconds without one.
        static std::atomic<int64_t> s_last{ 0 };
        const int64_t now = media::NowNs();
        if (now - s_last.exchange(now) > 3'000'000'000)
            XAudioStartDump();
    }
    if (!DecodeOpusMovieSound(ctx.r3.u32, base))
        __imp__sub_831421C0(ctx, base);
}

void InitOpusSounds()
{
    media::sound::Settings settings;
    settings.priority = Config::SwitchOpusThreadPriority;
    settings.log = Config::SwitchMediaLog;
    media::sound::SetUp(settings);
    media::g_noOpusInMovies = []() -> const char*
        {
            if (!Config::SwitchOpusMovieSound)
                return "SwitchOpusMovieSound is off";
            return XAudioIsStereo() ? nullptr : "surround sound is on";
        };
}

bool DecodeOpusSound(PPCContext& ctx, uint8_t* base)
{
    if (!media::g_anySound.load(std::memory_order_relaxed))
        return false;

    const uint32_t state = ctx.r3.u32, input = ctx.r5.u32, channels = ctx.r8.u32;
    if (state == 0 || input == 0 || ctx.r7.u32 == 0 || ctx.r9.u32 == 0 || channels < 1 || channels > 2 || PPC_LOAD_U8(state) != channels)
        return false;

    const uint32_t frames = std::min({ ctx.r6.u32 / (media::kAdxBlockBytes * channels), ctx.r10.u32 / media::kAdxBlockSamples,
        (ctx.r4.u32 + 31) / media::kAdxBlockSamples });
    if (frames == 0 || int32_t(ctx.r4.u32) <= 0)
        return false;

    uint32_t id, block;
    const uint32_t tagged = TaggedFrames(base + input, frames, channels, id, block);
    if (tagged == 0)
        return false;

    uint8_t* out[2] = {};
    for (uint32_t c = 0; c < channels; c++)
    {
        const uint32_t address = PPC_LOAD_U32(ctx.r9.u32 + 4 * c);
        if (address == 0)
            return false;
        out[c] = base + address;
    }

    uint32_t done = media::sound::Take(id, block, tagged, out);
    if (done == 0)
    {
        // Its Opus is damaged: the game's own blocks, for the game's own decoder.
        static thread_local uint8_t* t_blocks = nullptr;
        if (t_blocks == nullptr)
            t_blocks = static_cast<uint8_t*>(g_userHeap.Alloc(size_t(kMostOriginal) * 2 * media::kAdxBlockBytes));
        const uint32_t count = std::min(tagged, kMostOriginal);
        if (t_blocks != nullptr && media::sound::OriginalBlocks(id, block, count, t_blocks))
        {
            ctx.r5.u64 = g_memory.MapVirtual(t_blocks);
            ctx.r6.u64 = count * channels * media::kAdxBlockBytes;
            return false;
        }

        // Nor are they there: silence, in time.
        for (uint32_t c = 0; c < channels; c++)
            memset(out[c], 0, size_t(tagged) * media::kAdxBlockSamples * sizeof(float));
        done = tagged;
    }

    // The decoder's memory of the sound, in case the game's own blocks follow.
    for (uint32_t c = 0; c < channels; c++)
    {
        const uint8_t* const end = out[c] + size_t(done) * media::kAdxBlockSamples * sizeof(float);
        memcpy(base + state + kHistory + 8 * c, end - 4, 4);
        memcpy(base + state + kHistory + 8 * c + 4, end - 8, 4);
    }

    PPC_STORE_U32(ctx.r7.u32, done * channels * media::kAdxBlockBytes);
    ctx.r3.u64 = done * media::kAdxBlockSamples;
    return true;
}

#if defined(UNLEASHED_RECOMP_BASE_CODE)
// The build with the base's code generator leaves audio_dsp_patches.cpp out.
PPC_FUNC_IMPL(__imp__sub_8316AFE0);
PPC_FUNC(sub_8316AFE0)
{
    if (!DecodeOpusSound(ctx, base))
        __imp__sub_8316AFE0(ctx, base);
}
#endif

#else

void InitOpusSounds()
{
}

bool DecodeOpusSound(PPCContext&, uint8_t*)
{
    return false;
}

#endif
