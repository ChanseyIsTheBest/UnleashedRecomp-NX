#pragma once

#if defined(__SWITCH__)

// [Switch] A page of plain text on the screen before the renderer starts, for what the player has to put right. Nothing of the game or of the
// renderer may run yet. Returns when + is pressed, or the HOME menu closes the program.
namespace os::switch_message
{
    void Show(const char* title, const char* text);
}

#endif
