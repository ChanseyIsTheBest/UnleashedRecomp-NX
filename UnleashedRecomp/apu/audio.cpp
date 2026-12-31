#include <stdafx.h>

#include "audio.h"
#include <kernel/memory.h>
#include <user/config.h>
#include <user/paths.h>

#define AUDIO_DRIVER_KEY (uint32_t)('DAUD')

// Use to dump raw audio captures to the game folder.
//#define AUDIO_DUMP_SAMPLES_PATH "audio.pcm"

#ifdef AUDIO_DUMP_SAMPLES_PATH
std::ofstream g_audioDumpStream;
#endif

#if defined(__SWITCH__)
static std::atomic<bool> g_dumpWanted{ false };
static std::atomic<uint32_t> g_dumpAsked{ 0 };

void XAudioStartDump()
{
    if (Config::SwitchAudioDump <= 0)
        return;
    g_dumpAsked.fetch_add(1);
    g_dumpWanted = true;
}

// On the mixer's thread. A test's: the card may hold the sound up.
static void DumpFrame(const void* samples)
{
    static std::FILE* s_file = nullptr;
    static int64_t s_left = 0;
    static uint32_t s_asked = 0;
    if (const uint32_t asked = g_dumpAsked.load(); asked != s_asked)
    {
        s_asked = asked;
        if (s_file)
            std::fclose(s_file);
        s_left = int64_t(Config::SwitchAudioDump) * XAUDIO_SAMPLES_HZ / XAUDIO_NUM_SAMPLES;
        s_file = std::fopen((GetUserPath() / "audio_dump.f32").string().c_str(), "wb");
        if (!s_file)
        {
            g_dumpWanted = false;
            return;
        }
        std::setvbuf(s_file, nullptr, _IOFBF, 1 << 20);
    }

    static float s_frame[XAUDIO_NUM_SAMPLES * XAUDIO_NUM_CHANNELS];
    const auto* const from = static_cast<const be<float>*>(samples);
    for (size_t i = 0; i < XAUDIO_NUM_SAMPLES; i++)
    {
        for (size_t j = 0; j < XAUDIO_NUM_CHANNELS; j++)
            s_frame[i * XAUDIO_NUM_CHANNELS + j] = from[j * XAUDIO_NUM_SAMPLES + i];
    }
    std::fwrite(s_frame, sizeof(s_frame), 1, s_file);
    if (--s_left == 0)
    {
        std::fclose(s_file);
        s_file = nullptr;
        g_dumpWanted = g_dumpAsked.load() != s_asked;
        fprintf(stderr, "[audio] audio_dump.f32 is written\n");
    }
}
#else
void XAudioStartDump() {}
#endif

uint32_t XAudioRegisterRenderDriverClient(be<uint32_t>* callback, be<uint32_t>* driver)
{
#ifdef AUDIO_DUMP_SAMPLES_PATH
    g_audioDumpStream.open(AUDIO_DUMP_SAMPLES_PATH, std::ios::binary);
#endif

    *driver = AUDIO_DRIVER_KEY;
    XAudioRegisterClient(g_memory.FindFunction(*callback), callback[1]);
    return 0;
}

uint32_t XAudioUnregisterRenderDriverClient(uint32_t driver)
{
    return 0;
}

uint32_t XAudioSubmitRenderDriverFrame(uint32_t driver, void* samples)
{
#ifdef AUDIO_DUMP_SAMPLES_PATH
    static uint32_t xaudioSamplesBuffer[XAUDIO_NUM_SAMPLES * XAUDIO_NUM_CHANNELS];
    for (size_t i = 0; i < XAUDIO_NUM_SAMPLES; i++)
    {
        for (size_t j = 0; j < XAUDIO_NUM_CHANNELS; j++)
        {
            xaudioSamplesBuffer[i * XAUDIO_NUM_CHANNELS + j] = ByteSwap(((uint32_t *)samples)[j * XAUDIO_NUM_SAMPLES + i]);
        }
    }

    g_audioDumpStream.write((const char *)(xaudioSamplesBuffer), sizeof(xaudioSamplesBuffer));
#endif

#if defined(__SWITCH__)
    if (g_dumpWanted.load(std::memory_order_relaxed)) [[unlikely]]
        DumpFrame(samples);
#endif

    XAudioSubmitFrame(samples);
    g_xaudioFrames.fetch_add(1, std::memory_order_relaxed);
    return 0;
}
