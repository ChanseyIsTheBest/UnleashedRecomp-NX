#pragma once
// SwitchSkipUnseenWalkJudge: is SwitchSkipUnseenInWalk worth its look at this place of the game? The look costs the game's thread 2 to 3.4 ms a
// frame and saves it what the meshes that are left out would have cost: on the console 1 ms better in the town by day, 1 ms worse in the stage by
// night (30 December 2026). The picture is the same either way, so the game tries both on itself: for 64 frames, in blocks of 8 that go
// off on on off off on on off, it reads the CPU time of the thread, then stays with the cheaper for 480 frames and tries again.
// Of each block the first two frames do not count, and of the others the middle: a frame that loads something is no verdict. What changes steadily while
// the player moves is the same for both, by the order of the blocks. No std but these: tools/deko3d/walk_judge_test.cpp runs it on a PC.
#include <algorithm>
#include <array>
#include <cstdint>

class WalkJudge
{
public:
    static constexpr uint32_t BLOCK = 8, SETTLE = 2, BLOCKS = 8, HOLD = 480;
    static constexpr double MARGIN = 0.005; // of the thread's frame: less than that is no reason to change

    // At the end of each frame: the CPU time that the thread has had so far, in any unit. Whether the next frame leaves out what is not seen.
    bool Next(uint64_t cpuTime)
    {
        const double frame = m_known && cpuTime >= m_last ? double(cpuTime - m_last) : 0.0;
        m_last = cpuTime;
        if (!m_known)
        {
            m_known = true;
            return Begin();
        }

        if (m_hold != 0)
            return --m_hold == 0 ? Begin() : m_choice;

        const uint32_t inBlock = m_frame % BLOCK;
        if (inBlock >= SETTLE)
            m_samples[inBlock - SETTLE] = frame;
        if (++m_frame % BLOCK == 0)
        {
            const uint32_t block = m_frame / BLOCK - 1;
            std::sort(m_samples.begin(), m_samples.end());
            m_sum[On(block)] += (m_samples[m_samples.size() / 2 - 1] + m_samples[m_samples.size() / 2]) / 2;
            if (block + 1 == BLOCKS)
                return Decide();
        }
        return On(m_frame / BLOCK);
    }

    // The way was not free for some frames (switched off by a key): what was read so far is worth nothing.
    void Forget() { m_known = false; }

    bool Choice() const { return m_choice; }
    uint32_t Verdicts() const { return m_verdicts; }
    // The last trial, a frame: with the look and without it.
    double LastOn() const { return m_result[1]; }
    double LastOff() const { return m_result[0]; }

private:
    static bool On(uint32_t block) { return ((block + 1) / 2) % 2 != 0; } // off on on off off on on off

    bool Begin()
    {
        m_frame = 0;
        m_hold = 0;
        m_sum = {};
        return On(0);
    }

    bool Decide()
    {
        for (size_t i = 0; i < 2; i++)
            m_result[i] = m_sum[i] / (BLOCKS / 2);
        if (m_result[!m_choice] < m_result[m_choice] * (1.0 - MARGIN))
            m_choice = !m_choice;
        m_verdicts++;
        m_hold = HOLD;
        return m_choice;
    }

    std::array<double, BLOCK - SETTLE> m_samples{};
    std::array<double, 2> m_sum{}, m_result{};
    uint64_t m_last = 0;
    uint32_t m_frame = 0, m_hold = 0, m_verdicts = 0;
    bool m_known = false, m_choice = false;
};
