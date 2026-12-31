// The left stick's dead zones (UnleashedRecomp/hid/stick_response.h):  c++ -std=c++20 -I UnleashedRecomp tools/deko3d/stick_response_test.cpp && ./a.out
#include <hid/stick_response.h>
#include <cstdio>
#include <limits>

static int g_wrong;
static void Check(bool right, const char* what) { if (!right) { printf("WRONG: %s\n", what); g_wrong++; } }

int main()
{
    using namespace hid;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (int v = -32768; v <= 32767; v++)
        if (ShapeStickAxis(int16_t(v), MakeStickResponse(0, 0, 0)) != v || ShapeStickAxis(int16_t(v), MakeStickResponse(nan, -1, nan)) != v) { Check(false, "at 0 the stick is untouched"); break; }

    for (float dz : { 0.0f, 0.06f, 0.25f, 0.5f, 7.0f })
        for (float anti : { 0.0f, 0.24f, 0.9f })
            for (float outer : { 0.0f, 0.1f, 0.5f })
            {
                const auto r = MakeStickResponse(dz, anti, outer);
                int last = -40000; bool rises = true, odd = true;
                for (int v = -32768; v <= 32767; v++)
                {
                    const int out = ShapeStickAxis(int16_t(v), r);
                    rises &= out >= last; last = out;
                    odd &= v == -32768 || out == -ShapeStickAxis(int16_t(-v), r);
                }
                Check(rises, "a further push never gives less"); Check(odd, "both directions the same");
                if (r.IsIdentity()) continue;
                Check(ShapeStickAxis(32767, r) == 32767 && ShapeStickAxis(-32768, r) == -32767, "full stays full");
                Check(ShapeStickAxis(int16_t(r.deadzone * 32767.0f), r) == 0, "nothing inside the dead zone");
                Check(r.deadzone + r.outerDeadzone >= 1.0f || ShapeStickAxis(int16_t(std::lround((1.0f - r.outerDeadzone) * 32767.0f)), r) >= 32760, "full from the outer dead zone on");
                Check(ShapeStickAxis(int16_t(r.deadzone * 32767.0f + 40), r) >= int(r.antiDeadzone * 32767.0f) - 1, "the anti dead zone's first step");
            }
    Check(ScaleMotorSpeed(65535, 1.0f) == 65535 && ScaleMotorSpeed(65535, 0.0f) == 0 && ScaleMotorSpeed(40000, 0.5f) == 20000 && ScaleMotorSpeed(500, nan) == 500 &&
        ScaleMotorSpeed(65535, 9.0f) == 65535 && ScaleMotorSpeed(65535, -3.0f) == 0, "the motors' strength");
    printf(g_wrong == 0 ? "right\n" : "%d wrong\n", g_wrong);
    return g_wrong != 0;
}
