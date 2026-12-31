#pragma once

// SwitchSkipUnseenInWalk: what the hooks of the game's walk over its meshes (gpu/unseen_walk.inl, patches/native_hot_patches.cpp) and
// video.cpp's functions before that file share.
#include <atomic>
#include <cstdint>

// The game's function that a hook of unseen_walk.inl stands before: the one place that says where it is. (A build with machine copies names
// the copy here: 82E29020, 82E2C698 and 82E2C1B8 are among the game's busiest, and the hooks only choose what they get. 82E294A8 and 82E2CBB8
// are the walks themselves.)
#define UNSEEN_ORIGINAL(address) __imp__sub_##address

// (Used in unseen_setup.inl, before the hooks declare them. Without this it only compiled with direct-call lists older than those hooks.)
PPC_FUNC_IMPL(__imp__sub_82E2C698);
PPC_FUNC_IMPL(__imp__sub_82E29020);
PPC_FUNC_IMPL(__imp__sub_82E2C1B8);

namespace unseen_walk
{
    // What the walk knows of a draw; goes with the draw's command to the render thread.
    enum Verdict : uint8_t
    {
        UNKNOWN, // not looked at, or it cannot be told: the render thread tests it as before
        SEEN,    // the box reaches into the view: not tested again
        UNSEEN,  // the mesh lies outside the view: not drawn (drawn and counted with SwitchSkipUnseenCheck)
        HIDDEN   // the game itself does not draw it in this pass
    };

    // Goes up when what a mesh was made of may have changed: a buffer or a declaration made or destroyed, a buffer written again. Any thread.
    inline std::atomic<uint32_t> g_epoch{ 1 };
    inline void NewEpoch() { g_epoch.fetch_add(1, std::memory_order_acq_rel); }

    inline uint32_t g_frame = 1; // the game's thread's, in Present

    // The answers for the entries of the terrain bundle that the game's thread is walking (82E29020), which 82E26498 then gives one by one.
    struct Entries
    {
        static constexpr uint32_t SIZE = 24, MOST = 1024; // bytes of an entry; entries of a bundle that is looked at
        uint32_t first = 0, bytes = 0;
        bool check = false, whole = false; // the second: the check, and nothing of the bundle would be drawn
        Verdict verdicts[MOST];
        uint32_t matrices[MOST]; // guest addresses, for the check
    };
    extern Entries g_entries;
    extern Verdict g_drawn;   // of the draw that comes next
    extern uint32_t g_matrix; // and its matrix, for the check; 0: not known

    // In the walk's renderer: four bytes that say which of the lights are off ("Lights" in gpu/unseen_walk.inl).
    inline constexpr uint32_t LIGHTS = 4, LIGHTS_OFF = 266, LIGHT_REGISTERS = 258;

    // The check of the state (gpu/unseen_state.inl): on; what is set from here on is for draws that would be left out; a palette.
    inline bool g_watch = false;
    void Skipping(bool on);
    void WatchWalk(uint32_t context, uint32_t flags);
    void WatchPalette(uint32_t first, uint32_t end);

    // 82E26498 for an entry whose answer is known: false when it is not.
    inline bool Answer(uint32_t entry, uint64_t& visible)
    {
        const uint32_t offset = entry - g_entries.first;
        if (offset >= g_entries.bytes)
        {
            g_drawn = UNKNOWN;
            return false;
        }
        const Verdict verdict = g_entries.verdicts[offset / Entries::SIZE];
        g_drawn = verdict;
        g_matrix = g_entries.matrices[offset / Entries::SIZE];
        if (g_watch)
            Skipping(g_entries.whole || verdict == UNSEEN);
        visible = verdict == UNKNOWN || verdict == SEEN || (verdict == UNSEEN && g_entries.check);
        return true;
    }
}
