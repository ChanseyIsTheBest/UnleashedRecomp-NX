#pragma once

#include <kernel/xam.h>

// Tests only: buttons pressed at the frames that the hidden option SwitchInputScript names (empty: nothing).
void AdvanceInputScript(uint64_t frame);

// Adds the buttons of the present frame; false without a script.
bool ApplyInputScript(XAMINPUT_GAMEPAD& pad);
