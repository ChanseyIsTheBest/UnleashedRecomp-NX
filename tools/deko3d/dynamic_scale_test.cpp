// The rules of SwitchDynamicSceneScale and SwitchSceneScale (UnleashedRecomp/gpu/deko3d_dynamic_scale.h, deko3d_scene_scale.h)
// on made-up scenes. Any C++20 compiler: cl /std:c++20 /EHsc dynamic_scale_test.cpp, g++ -std=c++20 dynamic_scale_test.cpp
#include "../../UnleashedRecomp/gpu/deko3d_dynamic_scale.h"
#include "../../UnleashedRecomp/gpu/deko3d_scene_scale.h"

#include <cmath>
#include <cstdio>
#include <functional>

using namespace deko3d_port::dynamic_scale;

static int g_failed = 0;
#define CHECK(CONDITION) do { if (!(CONDITION)) { printf("line %d: %s\n", __LINE__, #CONDITION); g_failed++; } } while (0)

struct Run
{
    int changes = 0;
    double firstChange = -1.0;
    float last = 0.0f;
    double shortest = 1e9; // s between two changes
};

// `cost(t)`: the GPU's time at the full size, ms; `fixed` of it does not follow the pixels.
static Run Play(float low, float high, double budget, double share, double seconds, const std::function<double(double)>& cost, double fixed)
{
    Governor g;
    g.Start(low, high, 0.0);
    Run run;
    double changed = 0.0;
    for (double t = 0.0; t < seconds;)
    {
        const double full = cost(t);
        const double ms = full * (fixed + (1.0 - fixed) * g.Scale() * g.Scale() / (high * high));
        t += std::max(ms, 1000.0 / 60.0) / 1000.0;
        if (g.Frame(ms, budget, share, t))
        {
            if (run.changes++ == 0)
                run.firstChange = t;
            else
                run.shortest = std::min(run.shortest, t - changed);
            changed = t;
        }
        CHECK(g.step >= 0 && g.step < g.count);
        CHECK(g.Scale() >= low && g.Scale() <= high);
    }
    run.last = g.Scale();
    return run;
}

int main()
{
    float s[MAX_STEPS];
    CHECK(Steps(0.667f, 1.0f, s) == 3 && s[0] == 0.667f && std::fabs(s[1] - 0.8335f) < 1e-6f && s[2] == 1.0f);
    CHECK(Steps(0.75f, 0.85f, s) == 2 && s[0] == 0.75f && s[1] == 0.85f);
    CHECK(Steps(0.75f, 0.75f, s) == 1);

    // Room all the time: never a change. Too slow all the time: down to the lowest, and it stays.
    Run r = Play(0.667f, 1.0f, 32.0, 1.0, 120.0, [](double) { return 25.0; }, 0.0);
    CHECK(r.changes == 0 && r.last == 1.0f);
    r = Play(0.667f, 1.0f, 20.0, 1.0, 300.0, [](double) { return 60.0; }, 0.0);
    CHECK(r.changes == 1 && r.last == 0.667f && r.firstChange >= DOWN_AFTER_S);
    // 36 ms against 32: one step is enough, and the next step up, predicted not to fit, is not tried.
    r = Play(0.667f, 1.0f, 32.0, 1.0, 300.0, [](double) { return 36.0; }, 0.0);
    CHECK(r.changes == 1 && std::fabs(r.last - 0.8335f) < 1e-6f);
    // A heavy place for a minute, then a light one: down, and up again by one step at a time.
    r = Play(0.667f, 1.0f, 32.0, 1.0, 400.0, [](double t) { return t < 60.0 ? 60.0 : 20.0; }, 0.0);
    CHECK(r.last == 1.0f && r.changes == 3 && r.shortest >= UP_AFTER_S);
    // The prediction is wrong (three quarters of the time do not follow the pixels, and the key says all does): the steps
    // back and forth become rare.
    r = Play(0.667f, 1.0f, 32.0, 0.05, 1800.0, [](double) { return 33.5; }, 0.5);
    CHECK(r.changes <= 24 && r.shortest >= DOWN_AFTER_S);
    printf("wrong prediction: %d changes in half an hour\n", r.changes);
    // Stalls and nonsense do not count.
    Governor g;
    g.Start(0.667f, 1.0f, 0.0);
    for (int i = 0; i < 1000; i++)
        CHECK(!g.Frame(i % 3 == 0 ? 0.0 : i % 3 == 1 ? 1000.0 : std::nan(""), 32.0, 1.0, 10.0 + i));
    CHECK(!g.Frame(50.0, 0.0, 1.0, 5000.0) && !Governor{}.Frame(50.0, 32.0, 1.0, 10.0));

    // The scene's sizes: even, never above the screen, the same shape within a pixel and a half.
    namespace scene = deko3d_port::scene_scale;
    for (uint32_t screen : { 1280u, 720u, 1920u, 1080u, 1600u, 900u })
    {
        for (int i = 0; i <= 120; i++)
        {
            const float scale = scene::Effective(i / 100.0f);
            const uint32_t side = scene::Side(screen, scale);
            CHECK(side <= screen && side >= screen / 2 && side % 2 == 0 && std::fabs(side - double(screen) * scale) <= 1.01);
        }
    }

    printf(g_failed == 0 ? "all right\n" : "%d failed\n", g_failed);
    return g_failed != 0;
}
