#pragma once

#include <cstdint>

#if defined(__SWITCH__)

// Publishes the game's FPS and render resolution where Status Monitor Overlay (and its forks, such
// as Horizon OC Monitor) read them: an NX-FPS block in SaltyNX's shared memory. NX-FPS itself cannot
// provide it for this port, because it hooks present calls that a deko3d program does not make. Does nothing without
// SaltyNX.
// Port of nfsmw-nx's sdk/src/ui/switch_saltynx.cpp; see os/switch/overlay_switch.cpp.
namespace os::switch_overlay
{
    // Starts the once-per-second publisher thread (connects to SaltyNX, keeps the block alive).
    void Start();

    // Call on every present, from the presenting thread, with the resolution the game renders at.
    void OnPresent(uint32_t width, uint32_t height);

    // Frame generation showed a picture of its own (from any thread): counted with the next OnPresent, so that the
    // overlays show the pictures on the screen (the renut ultimate base's port 2180).
    void OnGenerated();
}

#endif
