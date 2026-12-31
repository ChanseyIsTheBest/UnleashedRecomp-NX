// Plays UnleashedRecomp/gpu/walk_judge.h on made-up frames: does it stay with the cheaper way, through noise, loading and a moving player?
//     g++ -std=c++20 -O2 -I UnleashedRecomp/gpu tools/deko3d/walk_judge_test.cpp -o t && ./t
#include "walk_judge.h"

#include <cmath>
#include <cstdio>
#include <random>

int main()
{
    std::mt19937 random(5);
    std::normal_distribution<double> noise(0.0, 1.0);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    int faults = 0;
    // gain: what the look saves a frame, ms (negative: it costs more than it saves). sway: how much the scene itself changes while the player moves.
    struct Case { const char* name; double gain, sd, spikes, sway; double least; };
    const Case cases[] = {
        { "town by day, standing", 1.0, 0.4, 0.0, 0.0, 0.99 }, { "stage by night, standing", -1.05, 0.4, 0.0, 0.0, 0.99 },
        { "saves 1 ms, a frame in 30 loads", 1.0, 0.6, 0.033, 0.0, 0.99 }, { "costs 1 ms, a frame in 30 loads", -1.0, 0.6, 0.033, 0.0, 0.99 },
        { "saves 1 ms, moving", 1.0, 0.6, 0.02, 4.0, 0.95 }, { "costs 1 ms, moving", -1.0, 0.6, 0.02, 4.0, 0.95 },
        { "saves 0.4 ms", 0.4, 0.5, 0.01, 1.0, 0.85 }, { "costs 0.4 ms", -0.4, 0.5, 0.01, 1.0, 0.85 },
    };
    for (const Case& c : cases)
    {
        uint32_t right = 0, held = 0;
        double paid = 0.0, frames = 0.0;
        for (int run = 0; run < 200; run++)
        {
            WalkJudge judge;
            double time = 1e6;
            const double phase = unit(random) * 6.28;
            bool on = judge.Next(uint64_t(time * 19200));
            for (int frame = 0; frame < 6000; frame++)
            {
                double ms = 19.0 + c.sway * std::sin(phase + frame / 200.0) + c.sd * noise(random) - (on ? c.gain : 0.0);
                if (unit(random) < c.spikes)
                    ms += 5 + 30 * unit(random);
                time += ms;
                paid += on == (c.gain > 0) ? 0.0 : std::abs(c.gain);
                frames++;
                const uint32_t before = judge.Verdicts();
                on = judge.Next(uint64_t(time * 19200));
                if (judge.Verdicts() != before)
                {
                    held++;
                    right += judge.Choice() == (c.gain > 0);
                }
            }
        }
        const bool good = double(right) / held >= c.least;
        faults += !good;
        std::printf("%-34s right in %5.1f %% of %u verdicts; %.3f ms a frame lost against always knowing%s\n", c.name, 100.0 * right / held, held, paid / frames, good ? "" : "   FAULT");
    }
    // Neither better: it stays as it is, off. And a clock that goes back or stands still does no harm.
    WalkJudge same;
    uint64_t t = 0;
    for (int i = 0; i < 6000; i++)
        same.Next(t += 19000);
    faults += same.Choice() || same.Verdicts() < 10;
    for (int i = 0; i < 6000; i++)
        same.Next(i % 3 ? 0 : 5);
    same.Forget();
    same.Next(1);
    std::printf("%s\n", faults ? "FAULTS" : "all right");
    return faults != 0;
}
