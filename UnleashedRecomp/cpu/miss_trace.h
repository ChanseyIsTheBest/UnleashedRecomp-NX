#pragma once

#include <cstdint>

// The recorder of the memory predictor's rules (UNLEASHED_RECOMP_MISS_TRACE, a test build): from each frame that the hidden
// option SwitchMissTrace names, every guest memory access of the recompiled code goes into miss_trace_<n>.bin next to the
// NRO until the file is full (docs/SWITCH-DEKO3D.md, "The memory predictor").
void AdvanceMissTrace(uint64_t frame);
