#pragma once
// What the renut ultimate base's frame generation asks of the rest of its engine, given by this port. The files beside this one are the base's (its
// commit fbc4abd99, app/src/renut_engine/gpu; GPL-3.0-or-later), changed only where a comment says "This port", so that a later state of
// them can be laid over these. Its keys (renut_lsfg_*) are this port's options (user/config_def.h, SwitchFrameGeneration and SwitchLsfg...);
// this header has no switch.h and no config.h in it: each of the two knows names the other one has too.
#include <atomic>
#include <cstdint>
#include <string>

namespace lsfg_port
{
    // The options, by the base's names for them. Read where the base reads them: some once, some every frame.
    int32_t renut_lsfg_mode();
    int32_t renut_lsfg_min_cap();
    int32_t renut_lsfg_dynamic_max();
    int32_t renut_lsfg_dynamic_hold();
    bool renut_lsfg_in_menu();
    bool renut_lsfg_performance();
    int32_t renut_lsfg_flow();
    int32_t renut_lsfg_height_handheld();
    int32_t renut_lsfg_height_docked();
    int32_t renut_lsfg_max_height();
    std::string renut_lsfg_folder();
    bool renut_lsfg_prepare_on_console();
    bool renut_lsfg_light();
    bool renut_lsfg_low_latency();
    bool renut_lsfg_interval_fix();
    bool renut_lsfg_usual_present();
    bool renut_lsfg_waves();
    bool renut_lsfg_direct_out();
    bool renut_lsfg_real_from_history();
    bool renut_lsfg_scale_at_present();
    bool renut_lsfg_draw_into_history();
    bool renut_lsfg_draw_into_slot();
    bool renut_lsfg_blit_copies();
    bool renut_lsfg_real_drawn(); // (this port's own)
    bool renut_lsfg_commands_wait(); // (this port's own)
    bool renut_lsfg_retry();
    bool renut_lsfg_recorded();
    int32_t renut_lsfg_present_cores();
    double renut_lsfg_profile();
    bool renut_lsfg_profile_passes();
    double renut_lsfg_check();
    int32_t renut_lsfg_dump();

    // One line in the log (stderr, as the renderer's others).
    void Log(const std::string& line);
    // The NRO's folder, without a slash at its end.
    std::string Folder();
    // The Frame Rate Limit in force, in pictures a second; 0: none.
    int32_t FrameCap();

    // The console is docked at 1080p (as GameWindow has it: a dock set to 720p counts as handheld). Set with each frame's size.
    inline std::atomic<bool> g_docked{ false };
    // Pictures a second that LSFG holds the game to (its real ones); 0: none.
    inline std::atomic<int> g_heldFrameRate{ 0 };
    // The options menu is open (ui/options_menu.cpp).
    inline std::atomic<bool> g_menuOpen{ false };

    // The options menu's (the game's thread; lsfg_present.cpp). One of the options has another value: what failed is tried again, and a
    // cache is made if there is none.
    void MenuChanged();
    // The options are looked at for the first time since the menu was opened. With frame generation on: a cache is made if there is none and
    // nothing failed. With it off, a look for its files' names on the SD card, so that the row says beforehand what is missing.
    void MenuOpened();
    // The program ends: what was handed over is shown, and nothing more is presented. (Its memory stays until the process ends: the thread
    // that draws goes on beside this.)
    void ProgramEnds();
}
