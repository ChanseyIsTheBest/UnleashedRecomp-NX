#pragma once

#include <atomic>

#define XAUDIO_SAMPLES_HZ 48000
#define XAUDIO_NUM_CHANNELS 6
#define XAUDIO_SAMPLE_BITS 32

// Number of samples in a frame
#define XAUDIO_NUM_SAMPLES 256

void XAudioInitializeSystem();
void XAudioRegisterClient(PPCFunc* callback, uint32_t param);
void XAudioSubmitFrame(void* samples);

// Whether the six channels are folded to two on their way out (sdl2_driver.cpp).
bool XAudioIsStereo();

// Frames of XAUDIO_NUM_SAMPLES the game's mixer has handed over.
inline std::atomic<uint64_t> g_xaudioFrames{ 0 };

// SwitchAudioDump: from this call on so many seconds of the mixer's six channels go into audio_dump.f32, which starts anew.
void XAudioStartDump();

uint32_t XAudioRegisterRenderDriverClient(be<uint32_t>* callback, be<uint32_t>* driver);
uint32_t XAudioUnregisterRenderDriverClient(uint32_t driver);
uint32_t XAudioSubmitRenderDriverFrame(uint32_t driver, void* samples);
