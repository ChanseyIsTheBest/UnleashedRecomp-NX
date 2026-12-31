// What plume's Switch interface and the deko3d back end expect from the program around them, for UnleashedRecomp-NX's
// deko3d build. The base has these in its own SDK; the calls of the interface for its other back ends are not made here.
#include <switch.h>

#include "plume_render_interface.h"
#include "plume_deko3d.h"

// plume_deko3d.cpp sets it to its log; the base's libnx wrapper calls it when a kickoff is sent again. No wrapper here.
extern "C" { void (*RexSwitchNvRetryLogHook)(const char *line) = nullptr; }

// The base's asynchronous present keeps a dequeued buffer; this port has none.
extern "C" void RexSwitchPerfPresentQuiesce(NWindow *) {}

namespace plume {
    void SetSwitchSwapChainSize(uint32_t width, uint32_t height) { Deko3DSetSwapChainSize(width, height); }
}  // namespace plume
