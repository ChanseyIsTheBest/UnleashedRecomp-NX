#pragma once

struct PPCContext;

// The Opus sounds' player with its keys; once, after the configuration is loaded and before the game opens a file.
void InitOpusSounds();

// CRI's ADX decoder (sub_8316AFE0) is about to run: true when the blocks were a converted sound's and the call is done. The decoder's hook asks
// first: patches/audio_dsp_patches.cpp, or this file's own where that one is not built.
bool DecodeOpusSound(PPCContext& ctx, uint8_t* base);
