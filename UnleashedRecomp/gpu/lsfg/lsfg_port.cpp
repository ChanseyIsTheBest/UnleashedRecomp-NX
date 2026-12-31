// See lsfg_port_keys.h: the frame generation's options under the base's names, its log and its folder.
#include "lsfg_port_keys.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <user/config.h>
#include <user/paths.h>

namespace lsfg_port
{
    // A key the base keeps to a range by itself (its .range()).
    static int32_t Within(int32_t value, int32_t low, int32_t high)
    {
        return std::clamp(value, low, high);
    }

    static double Seconds(float value)
    {
        return std::isfinite(value) ? std::clamp(double(value), 0.0, 3600.0) : 0.0;
    }

    int32_t renut_lsfg_mode() { return Within(int32_t(EFrameGeneration(Config::SwitchFrameGeneration)), 0, 4); }
    bool renut_lsfg_performance() { return Config::SwitchLsfgNetwork != ELsfgNetwork::Quality; }
    int32_t renut_lsfg_flow() { return Within(int32_t(ELsfgFlow(Config::SwitchLsfgFlow)), 1, 4); }
    int32_t renut_lsfg_height_handheld() { return int32_t(ELsfgFrameSize(Config::SwitchLsfgFrameSizeHandheld)); }
    int32_t renut_lsfg_height_docked() { return int32_t(ELsfgFrameSize(Config::SwitchLsfgFrameSizeDocked)); }
    int32_t renut_lsfg_max_height() { return int32_t(ELsfgFrameSize::x720); } // (The base's key for both modes: here the default of the two.)

    int32_t renut_lsfg_min_cap() { return Within(Config::SwitchLsfgLeastFrameRateLimit, 0, 60); }
    int32_t renut_lsfg_dynamic_max() { return Within(Config::SwitchLsfgDynamicMost, 1, 3); }
    int32_t renut_lsfg_dynamic_hold() { return Within(Config::SwitchLsfgDynamicHold, 0, 60); }
    bool renut_lsfg_in_menu() { return Config::SwitchLsfgInMenu; }
    std::string renut_lsfg_folder() { return Config::SwitchLsfgFolder; }
    bool renut_lsfg_prepare_on_console() { return Config::SwitchLsfgPrepareOnConsole; }

    bool renut_lsfg_light() { return Config::SwitchLsfgLight; }
    bool renut_lsfg_low_latency() { return Config::SwitchLsfgLowLatency; }
    bool renut_lsfg_interval_fix() { return Config::SwitchLsfgIntervalFix; }
    bool renut_lsfg_usual_present() { return Config::SwitchLsfgUsualPresent; }
    bool renut_lsfg_waves() { return Config::SwitchLsfgWaves; }
    bool renut_lsfg_direct_out() { return Config::SwitchLsfgDirectOut; }
    bool renut_lsfg_real_from_history() { return Config::SwitchLsfgRealFromHistory; }
    bool renut_lsfg_scale_at_present() { return Config::SwitchLsfgScaleAtPresent; }
    bool renut_lsfg_draw_into_history() { return Config::SwitchLsfgDrawIntoHistory; }
    bool renut_lsfg_draw_into_slot() { return Config::SwitchLsfgDrawIntoSlot; }
    bool renut_lsfg_blit_copies() { return Config::SwitchLsfgBlitCopies; }
    bool renut_lsfg_real_drawn() { return Config::SwitchLsfgRealDrawn; }
    bool renut_lsfg_commands_wait() { return Config::SwitchLsfgCommandsWait; }
    bool renut_lsfg_retry() { return Config::SwitchLsfgRetry; }
    bool renut_lsfg_recorded() { return Config::SwitchLsfgRecorded; }

    int32_t renut_lsfg_present_cores() { return Within(Config::SwitchLsfgPresentCores, 0, 7); }
    double renut_lsfg_profile() { return Seconds(Config::SwitchLsfgProfile); }
    bool renut_lsfg_profile_passes() { return Config::SwitchLsfgProfilePasses; }
    double renut_lsfg_check() { return Seconds(Config::SwitchLsfgCheck); }
    int32_t renut_lsfg_dump() { return Within(Config::SwitchLsfgDump, 0, 10); }

    void Log(const std::string& line)
    {
        fprintf(stderr, "%s\n", line.c_str());
    }

    std::string Folder()
    {
        std::string folder = GetGamePath().generic_string();
        while (!folder.empty() && folder.back() == '/')
            folder.pop_back();
        return folder;
    }

    int32_t FrameCap()
    {
        return Config::FPS >= FPS_MIN && Config::FPS < FPS_MAX ? int32_t(Config::FPS) : 0;
    }
}
