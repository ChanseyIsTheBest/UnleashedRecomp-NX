// The rules of SwitchFsr3 (UnleashedRecomp/gpu/deko3d_fsr3_rules.h) on made-up cameras in the game's form.
//     cl /std:c++20 /EHsc fsr3_rules_test.cpp, or g++ -std=c++20 fsr3_rules_test.cpp
//     fsr3_rules_test                                                    the checks
//     fsr3_rules_test <file> <scene> <frames> <w> <h> <out w> <out h>    a camera's frames for fsr3_check.py: c0 to c7, the
//                                                                        jitter and the passes' constants, all floats
#include "../../UnleashedRecomp/gpu/deko3d_fsr3_rules.h"

#include <cstdio>
#include <cstdlib>

using namespace deko3d_port::fsr3;

static int g_failed = 0;
#define CHECK(CONDITION) do { if (!(CONDITION)) { printf("line %d: %s\n", __LINE__, #CONDITION); g_failed++; } } while (0)

struct Camera
{
    double x = 0.0, y = 3.0, z = 0.0, yaw = 0.0, pitch = -0.15, zoom = 1.6;

    // c0 to c7: a right-handed projection (near 0.1, far 2000), the view.
    std::array<float, 32> Registers() const
    {
        const double nearPlane = 0.1, farPlane = 2000.0;
        Mat4 p{}, v{};
        p[0][0] = zoom / (16.0 / 9.0);
        p[1][1] = zoom;
        p[2][2] = farPlane / (nearPlane - farPlane);
        p[2][3] = nearPlane * farPlane / (nearPlane - farPlane);
        p[3][2] = -1.0;

        const double cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
        const double axes[3][3] = { { cy, 0.0, -sy }, { sy * sp, cp, cy * sp }, { sy * cp, -sp, cy * cp } };
        const double eye[3] = { x, y, z };
        for (int i = 0; i < 3; i++)
        {
            for (int j = 0; j < 3; j++)
            {
                v[i][j] = axes[i][j];
                v[i][3] -= axes[i][j] * eye[j];
            }
        }
        v[3][3] = 1.0;

        std::array<float, 32> r;
        for (int i = 0; i < 4; i++)
        {
            for (int j = 0; j < 4; j++)
            {
                r[j * 4 + i] = float(p[i][j]);
                r[16 + j * 4 + i] = float(v[i][j]);
            }
        }
        return r;
    }
};

static Camera CameraAt(int scene, int frame)
{
    Camera c;
    if (scene & 1) // It runs ahead and turns, 30 frames a second.
    {
        c.x = 0.10 * frame;
        c.z = -0.45 * frame;
        c.yaw = 0.25 * std::sin(frame * 0.05);
    }
    return c;
}

static SceneCamera::One One(const Camera& camera, bool reversed)
{
    SceneCamera::One one;
    const auto registers = camera.Registers();
    memcpy(one.words, registers.data(), sizeof(one.words));
    one.reversed = reversed;
    one.draws = 100;
    return one;
}

// Where a point of the world is in the picture (u, v, stored depth).
static std::array<double, 3> Project(const Camera& camera, bool reversed, double x, double y, double z, double width, double height)
{
    const auto r = camera.Registers();
    const Mat4 m = Mul(FromRegisters(r.data()), FromRegisters(r.data() + 16));
    double clip[4];
    for (int i = 0; i < 4; i++)
        clip[i] = m[i][0] * x + m[i][1] * y + m[i][2] * z + m[i][3];
    const double depth = clip[2] / clip[3];
    return { 0.5 + 0.5 * clip[0] / clip[3] + 0.5 / width, 0.5 - 0.5 * clip[1] / clip[3] + 0.5 / height, reversed ? 1.0 - depth : depth };
}

static void Checks()
{
    // The rows take a place of this frame to where that point of the world was the frame before.
    for (const bool reversed : { true, false })
    {
        History h;
        const float none[2] = {};
        double worst = 0.0;
        for (int frame = 0; frame < 60; frame++)
        {
            const Scene s = SceneOf(One(CameraAt(1, frame), reversed), h, 960, 540, 1280, none, frame / 30.0);
            CHECK(s.ok && s.fresh == (frame == 0));
            CHECK((s.terms.y > 0.0f) == reversed);
            if (frame == 0)
                continue;
            for (double ahead : { 3.0, 12.0, 80.0, 900.0 })
            {
                for (double aside : { -0.4, 0.1, 0.5 })
                {
                    const double x = CameraAt(1, frame).x + ahead * aside, y = 1.0, z = CameraAt(1, frame).z - ahead;
                    const auto now = Project(CameraAt(1, frame), reversed, x, y, z, 960, 540), before = Project(CameraAt(1, frame - 1), reversed, x, y, z, 960, 540);
                    const double w = s.rows[8] * now[0] + s.rows[9] * now[1] + s.rows[10] * now[2] + s.rows[11];
                    const double u = (s.rows[0] * now[0] + s.rows[1] * now[1] + s.rows[2] * now[2] + s.rows[3]) / w;
                    const double v = (s.rows[4] * now[0] + s.rows[5] * now[1] + s.rows[6] * now[2] + s.rows[7]) / w;
                    worst = std::max(worst, std::max(std::fabs(u - before[0]) * 960, std::fabs(v - before[1]) * 540));
                }
            }
            // The view depth out of a stored one, in near planes.
            const auto place = Project(CameraAt(0, 0), reversed, 0.0, 3.0, -50.0, 960, 540);
            const double view = s.terms.y / (place[2] - s.terms.x) * s.terms.nearPlane;
            CHECK(std::fabs(view - 50.0 * std::cos(0.15)) < 0.2);
        }
        printf("%s depth: the camera's motion within %.4f pixels\n", reversed ? "reversed" : "plain", worst);
        CHECK(worst < 0.02);
    }

    // Cuts, pauses and other sizes start anew; a run and a turn do not.
    {
        History h;
        const float none[2] = {};
        Camera c;
        double t = 0.0;
        const auto fresh = [&](uint32_t width = 960) { t += 1.0 / 30.0; return SceneOf(One(c, true), h, width, width * 9 / 16, 1280, none, t).fresh; };
        CHECK(fresh());
        CHECK(!fresh());
        c.z -= 10.0; // 300 m/s
        CHECK(!fresh());
        c.yaw += 0.5;
        CHECK(!fresh());
        c.z -= 30.0;
        CHECK(fresh());
        CHECK(!fresh());
        c.yaw += 1.2;
        CHECK(fresh());
        c.zoom *= 1.4;
        CHECK(fresh());
        CHECK(!fresh());
        t += 0.5;
        CHECK(fresh());
        CHECK(!fresh());
        CHECK(fresh(854));
        CHECK(!fresh(854));
    }

    // Which draws have a camera, and which camera is the scene's.
    {
        SceneCamera s;
        int scene = 0, other = 0;
        const auto words = [](const Camera& c) { std::array<uint32_t, 32> w; const auto r = c.Registers(); memcpy(w.data(), r.data(), sizeof(w)); return w; };
        Camera sky;
        sky.zoom = 1.2;
        CHECK(s.Most() == nullptr);
        for (int i = 0; i < 5; i++)
            CHECK(s.Note(&scene, true, words(sky).data()));
        for (int i = 0; i < 90; i++)
            CHECK(s.Note(i % 9 == 0 ? &other : &scene, true, words(Camera()).data()));
        CHECK(s.count == 3 && s.Most()->depth == &scene && s.Most()->draws == 80);
        s.Cleared(&scene);
        CHECK(s.Most()->depth == &other);

        std::array<uint32_t, 32> flat{}; // A picture's own matrices: not a perspective.
        const float one = 1.0f;
        for (int i : { 0, 5, 10, 15, 16, 21, 26, 31 })
            memcpy(&flat[i], &one, 4);
        CHECK(!s.Note(&scene, true, flat.data()));
        auto broken = words(Camera());
        broken[3] = 0x7FC00000;
        CHECK(!s.Note(&scene, true, broken.data()));
        auto scaled = words(Camera()); // A view that scales is no camera's.
        float v;
        memcpy(&v, &scaled[16], 4);
        v *= 2.0f;
        memcpy(&scaled[16], &v, 4);
        CHECK(!s.Note(&scene, true, scaled.data()));
        for (int i = 0; i < 20; i++) // More cameras than there is room for.
        {
            Camera c;
            c.x = i + 1;
            CHECK(s.Note(&scene, true, words(c).data()));
        }
        CHECK(s.count == SceneCamera::MOST);
        s.Clear();
        CHECK(s.Most() == nullptr);
    }

    // The jitter: 14 places for 960 to 1280, within half a pixel, their mean near nothing.
    {
        const uint32_t phases = JitterPhases(960, 1280);
        CHECK(phases == 14 && JitterPhases(1280, 1280) == 8 && JitterPhases(0, 0) == 1);
        double x = 0.0, y = 0.0;
        for (uint32_t i = 0; i < phases; i++)
        {
            const auto j = Jitter(i, phases);
            CHECK(std::fabs(j[0]) <= 0.5f && std::fabs(j[1]) <= 0.5f);
            x += j[0], y += j[1];
        }
        CHECK(std::fabs(x / phases) < 0.05 && std::fabs(y / phases) < 0.05);
        CHECK(SharpenWeight(NAN, 1.0f) <= 1.1f && SharpenWeight(0.0, 1.0f) == 1.0f && SharpenWeight(-9.0, 1.0f) <= 1.1f);
        MovedFrame m;
        CHECK(m.Next() && m.number == MovedFrame::TOP && !m.Next() && m.number == MovedFrame::TOP - 1);
    }
}

static int Frames(char** a)
{
    FILE* file = fopen(a[1], "wb");
    if (file == nullptr)
        return 1;
    const int scene = atoi(a[2]), frames = atoi(a[3]);
    const uint32_t w = atoi(a[4]), h = atoi(a[5]), ow = atoi(a[6]), oh = atoi(a[7]);
    History history;
    MovedFrame moved;
    float rounding = 0.0f;
    for (int frame = 0; frame < frames; frame++)
    {
        float jitter[2] = {};
        if (history.ok) // As BeginTemporalFrame in gpu/video.cpp.
        {
            const auto j = Jitter(history.index++, JitterPhases(w, ow));
            jitter[0] = j[0], jitter[1] = j[1];
        }
        const auto camera = One(CameraAt(scene, frame), true);
        const Scene s = SceneOf(camera, history, w, h, ow, jitter, frame / 30.0);
        moved.Next();
        rounding += 0.61803398875f;
        rounding -= std::floor(rounding);
        const Constants k = ConstantsOf(s, w, h, ow, oh, -0.25f, (scene & 2) != 0, s.fresh, rounding, moved.number);
        fwrite(camera.words, 4, 32, file);
        fwrite(jitter, 4, 2, file);
        fwrite(&k, sizeof(k), 1, file);
    }
    fclose(file);
    return 0;
}

int main(int argc, char** argv)
{
    if (argc == 8)
        return Frames(argv);
    Checks();
    printf(g_failed != 0 ? "%d checks failed\n" : "all right\n", g_failed);
    return g_failed != 0;
}
