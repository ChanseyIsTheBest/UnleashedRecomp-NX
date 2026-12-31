#pragma once

// FSR 3.1 (deko3d_fsr3.h): what needs no renderer. The jitter, the matrices, the depth's terms and the sharpening's weight are
// the renut ultimate base's (GPL-3.0, its ports 1340 to 1342, render/fsr3_rules.h). The base learns a game's camera from all
// its draws; this game hands every scene shader the projection in c0 to c3 and the view in c4 to c7, so SceneCamera takes
// them from there. Tested by tools/deko3d/fsr3_rules_test.cpp.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace deko3d_port::fsr3
{
    // AMD's jitter: Halton (2, 3) less one half, 8 phases times the square of the scale, in the scene's pixels.
    inline float Halton(uint32_t index, uint32_t base)
    {
        float f = 1.0f, r = 0.0f;
        for (; index > 0; index /= base)
        {
            f /= float(base);
            r += f * float(index % base);
        }
        return r;
    }

    inline uint32_t JitterPhases(uint32_t renderWidth, uint32_t outputWidth)
    {
        if (renderWidth == 0 || outputWidth == 0)
            return 1;
        const double r = double(outputWidth) / double(renderWidth);
        return uint32_t(std::clamp(8.0 * r * r, 1.0, 128.0));
    }

    inline std::array<float, 2> Jitter(uint32_t index, uint32_t phases)
    {
        const uint32_t i = index % std::max(phases, 1u) + 1;
        return { Halton(i, 2) - 0.5f, Halton(i, 3) - 0.5f };
    }

    // The sharpening's share of AMD's while the picture moves (the shader goes to 0.92 where it stands).
    constexpr float MOVING_SHARE = 0.70f;

    // RCAS's weight for a sharpness in stops (0: AMD's strongest, each stop halves it). Its filter divides by
    // 1 - 0.75 * weight, so it ends before 1.33.
    inline float SharpenWeight(double stops, float share)
    {
        if (!(stops >= -4.0)) // (Not a number too.)
            stops = -4.0;
        return std::clamp(float(std::exp2(-stops)) * share, 0.0f, 1.1f);
    }

    // The number of a frame in the buffer of moved depths (fsr3_moved_cs): a key is the number << 15 | the depth's 15 bits,
    // the least one stays. It counts down, so a key of an earlier frame never hides one of this frame, and the buffer is
    // cleared only when it is new and when the numbers are used up.
    struct MovedFrame
    {
        static constexpr uint32_t TOP = 0x1FFFE; // (0x1FFFF: cleared.)
        uint32_t number = 0;

        // The next frame; true: the buffer has to be cleared before it.
        bool Next()
        {
            const bool clear = number == 0;
            number = clear ? TOP : number - 1;
            return clear;
        }
    };

    // clip = m * (position, 1), m[row][column].
    using Mat4 = std::array<std::array<double, 4>, 4>;

    inline Mat4 Mul(const Mat4& a, const Mat4& b)
    {
        Mat4 r{};
        for (int i = 0; i < 4; i++)
            for (int k = 0; k < 4; k++)
                for (int j = 0; j < 4; j++)
                    r[i][j] += a[i][k] * b[k][j];
        return r;
    }

    inline bool Finite(const Mat4& m)
    {
        for (const auto& row : m)
            for (double v : row)
                if (!std::isfinite(v))
                    return false;
        return true;
    }

    // Gauss-Jordan with row pivots; false: singular.
    inline bool Inverse(const Mat4& m, Mat4& out)
    {
        double a[4][8] = {};
        for (int i = 0; i < 4; i++)
        {
            for (int j = 0; j < 4; j++)
                a[i][j] = m[i][j];
            a[i][4 + i] = 1.0;
        }
        for (int c = 0; c < 4; c++)
        {
            int p = c;
            for (int i = c + 1; i < 4; i++)
                if (std::fabs(a[i][c]) > std::fabs(a[p][c]))
                    p = i;
            if (!(std::fabs(a[p][c]) > 1e-30))
                return false;
            if (p != c)
                for (int j = 0; j < 8; j++)
                    std::swap(a[p][j], a[c][j]);
            const double d = 1.0 / a[c][c];
            for (int j = 0; j < 8; j++)
                a[c][j] *= d;
            for (int i = 0; i < 4; i++)
            {
                if (i == c || a[i][c] == 0.0)
                    continue;
                const double f = a[i][c];
                for (int j = 0; j < 8; j++)
                    a[i][j] -= f * a[c][j];
            }
        }
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                out[i][j] = a[i][4 + j];
        return Finite(out);
    }

    // Four registers of the game's: register j is what the position's component j adds (clip = x * r0 + y * r1 + z * r2 + r3).
    inline Mat4 FromRegisters(const float r[16])
    {
        Mat4 m;
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                m[i][j] = r[j * 4 + i];
        return m;
    }

    // Whether a matrix is a perspective projection, with a camera before it or without: w grows along a direction, and z is
    // w's own row but for a constant (z = a * w + b, so depth = a + b / w), from the near to the far plane or reversed.
    struct Perspective
    {
        bool ok = false;
        double a = 0.0, b = 0.0;
    };

    inline Perspective PerspectiveOf(const Mat4& m)
    {
        Perspective p;
        if (!Finite(m))
            return p;
        const auto &z = m[2], &w = m[3];
        const double ww = w[0] * w[0] + w[1] * w[1] + w[2] * w[2], zz = z[0] * z[0] + z[1] * z[1] + z[2] * z[2];
        if (!(ww > 1e-12))
            return p;
        const double a = (z[0] * w[0] + z[1] * w[1] + z[2] * w[2]) / ww;
        double rest = 0.0;
        for (int i = 0; i < 3; i++)
            rest += (z[i] - a * w[i]) * (z[i] - a * w[i]);
        if (rest > 1e-10 * ww + 1e-8 * zz)
            return p;
        // x and y must be rows of their own, or it is no picture.
        const auto area = [&](const std::array<double, 4>& r)
            {
                const double rr = r[0] * r[0] + r[1] * r[1] + r[2] * r[2], d = r[0] * w[0] + r[1] * w[1] + r[2] * w[2];
                return rr > 1e-12 * ww && rr * ww - d * d > 1e-6 * rr * ww;
            };
        if (!area(m[0]) || !area(m[1]))
            return p;
        const double b = z[3] - a * w[3];
        if (!(a > -0.5 && a < 1.5) || !(std::fabs(b) > 1e-9) || (a > 0.5) != (b < 0.0))
            return p;
        p.ok = true;
        p.a = a;
        p.b = b;
        return p;
    }

    // A camera's view matrix: turned and moved, nothing else.
    inline bool RigidView(const Mat4& v)
    {
        if (!Finite(v) || std::fabs(v[3][0]) + std::fabs(v[3][1]) + std::fabs(v[3][2]) > 1e-6 || std::fabs(v[3][3] - 1.0) > 1e-6)
            return false;
        for (int i = 0; i < 3; i++)
        {
            for (int j = i; j < 3; j++)
            {
                const double d = v[i][0] * v[j][0] + v[i][1] * v[j][1] + v[i][2] * v[j][2];
                if (std::fabs(d - (i == j ? 1.0 : 0.0)) > 1e-3)
                    return false;
            }
        }
        return true;
    }

    // The scene's viewport as a part of its target (0 to 1). x, y: where its corner is; the game's vertex shaders shift all by
    // half a pixel, as Direct3D 9 needs it.
    struct Window
    {
        double x = 0.0, y = 0.0, w = 1.0, h = 1.0;
    };

    // The three rows that pass 1 takes: (u, v, depth, 1) of now to (u, v, 1) * w of the frame before. The depths are 0 to 1 as
    // the matrices give them.
    inline bool MotionRows(const Mat4& before, const Mat4& now, const Window& v, float rows[12])
    {
        Mat4 inverse;
        if (!(v.w > 0.0) || !(v.h > 0.0) || !Inverse(now, inverse))
            return false;
        Mat4 ndc{};
        ndc[0] = { 2.0 / v.w, 0.0, 0.0, -2.0 * v.x / v.w - 1.0 };
        ndc[1] = { 0.0, -2.0 / v.h, 0.0, 2.0 * v.y / v.h + 1.0 };
        ndc[2] = { 0.0, 0.0, 1.0, 0.0 };
        ndc[3] = { 0.0, 0.0, 0.0, 1.0 };
        const Mat4 m = Mul(Mul(before, inverse), ndc);
        if (!Finite(m))
            return false;
        // Scaled so that w is about 1 in the middle of the picture (floats in the shader).
        double scale = std::fabs(m[3][0] * 0.5 + m[3][1] * 0.5 + m[3][2] * 0.5 + m[3][3]);
        scale = scale > 1e-30 && std::isfinite(scale) ? 1.0 / scale : 1.0;
        for (int j = 0; j < 4; j++)
        {
            rows[j] = float((0.5 * v.w * m[0][j] + (v.x + 0.5 * v.w) * m[3][j]) * scale);
            rows[4 + j] = float((-0.5 * v.h * m[1][j] + (v.y + 0.5 * v.h) * m[3][j]) * scale);
            rows[8 + j] = float(m[3][j] * scale);
        }
        return true;
    }

    // Pass 1's depth constants: view depth = y / (depth - x), in units of the near plane's distance; z: 0.05 of a metre in that
    // unit (AMD narrows the colour box for what is near).
    struct DepthTerms
    {
        bool ok = false;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float nearPlane = 0.0f; // In the game's units.
    };

    inline DepthTerms DepthTermsOf(const Perspective& p, double unitsPerMetre)
    {
        DepthTerms t;
        if (!p.ok)
            return t;
        double nearPlane = 0.0;
        for (double d : { 0.0, 1.0 })
        {
            const double w = p.b / (d - p.a);
            if (std::isfinite(w) && w > 0.0 && (nearPlane == 0.0 || w < nearPlane))
                nearPlane = w;
        }
        if (!(nearPlane > 0.0))
            return t;
        double x = p.a;
        const double y = p.b / nearPlane;
        // The far end (the clear's depth) must stay in front of the eye: an infinite far plane has it at x itself.
        const double end = y < 0.0 ? 1.0 : 0.0;
        const double least = std::fabs(y) * 1e-5;
        if (y < 0.0 ? x < end + least : x > end - least)
            x = y < 0.0 ? end + least : end - least;
        t.x = float(x);
        t.y = float(y);
        t.nearPlane = float(nearPlane);
        t.z = unitsPerMetre > 0.0 ? float(0.05 * nearPlane / unitsPerMetre) : 1e6f;
        t.ok = std::isfinite(t.x) && std::isfinite(t.y) && t.y != 0.0f;
        return t;
    }

    // The camera that a frame's scene is drawn with, out of the draws' own constants: a projection and a view (c0 to c7) and
    // the depth buffer they are drawn against. A frame may have several (another projection for the sky or a model of the
    // menu): the one with the most draws is the scene's.
    struct SceneCamera
    {
        struct One
        {
            const void* depth = nullptr;
            bool reversed = false;
            uint32_t words[32]{}; // c0 to c7.
            uint32_t draws = 0;
        };
        static constexpr uint32_t MOST = 8;
        One list[MOST];
        uint32_t count = 0;
        uint32_t last = 0; // The one of the draw before: nearly always this draw's too.

        void Clear()
        {
            count = 0;
            last = 0;
        }

        // The depth buffer is cleared: what was drawn against it is no more the picture's.
        void Cleared(const void* depth)
        {
            for (uint32_t i = 0; i < count; i++)
            {
                if (list[i].depth == depth)
                    list[i].draws = 0;
            }
        }

        static bool Same(const One& one, const void* depth, bool reversed, const uint32_t* constants)
        {
            return one.depth == depth && one.reversed == reversed && memcmp(one.words, constants, sizeof(one.words)) == 0;
        }

        // A draw of the scene's size. False: its constants are no camera (it is not counted, and not to be shifted).
        bool Note(const void* depth, bool reversed, const uint32_t* constants)
        {
            if (last < count && Same(list[last], depth, reversed, constants))
            {
                list[last].draws++;
                return true;
            }
            for (uint32_t i = 0; i < count; i++)
            {
                if (Same(list[i], depth, reversed, constants))
                {
                    list[i].draws++;
                    last = i;
                    return true;
                }
            }

            float registers[32];
            memcpy(registers, constants, sizeof(registers));
            if (!PerspectiveOf(FromRegisters(registers)).ok || !RigidView(FromRegisters(registers + 16)))
                return false;
            if (count < MOST) // (Past them: shifted as the others are, not counted.)
            {
                One& one = list[count];
                one.depth = depth;
                one.reversed = reversed;
                memcpy(one.words, constants, sizeof(one.words));
                one.draws = 1;
                last = count++;
            }
            return true;
        }

        const One* Most() const
        {
            const One* most = nullptr;
            for (uint32_t i = 0; i < count; i++)
            {
                if (list[i].draws != 0 && (most == nullptr || list[i].draws > most->draws))
                    most = &list[i];
            }
            return most;
        }
    };

    // What the upscaler has to know of a frame.
    struct Scene
    {
        bool ok = false;
        bool fresh = true; // No history: the first frame, a cut, a pause.
        float rows[12]{};
        DepthTerms terms;
        float jitter[2]{}, jitterBefore[2]{};
        uint32_t phases = 1;
    };

    // The frame before, as far as this one needs it.
    struct History
    {
        bool ok = false;
        Mat4 view{}, clip{};
        double tangents[2]{}; // The projection's.
        double time = 0.0;
        uint32_t width = 0, height = 0;
        float jitter[2]{};
        uint32_t index = 0; // The jitter's place in its round.

        // A camera that goes further than this between two frames, or turns or zooms more, is another shot.
        static constexpr double CUT_METRES = 25.0, CUT_COSINE = 0.5, CUT_ZOOM = 1.25, PAUSE_SECONDS = 0.25;
    };

    inline bool Cut(const History& h, const Mat4& view, const double tangents[2])
    {
        // The turn between two cameras: the trace of one's axes by the other's is 1 + 2 cos. The way: between their places.
        double trace = 0.0, way = 0.0;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
                trace += h.view[i][j] * view[i][j];
        for (int j = 0; j < 3; j++)
        {
            double a = 0.0, b = 0.0;
            for (int i = 0; i < 3; i++)
            {
                a -= h.view[i][j] * h.view[i][3];
                b -= view[i][j] * view[i][3];
            }
            way += (a - b) * (a - b);
        }
        const double zoom = tangents[0] / h.tangents[0];
        return !(way < History::CUT_METRES * History::CUT_METRES) || !((trace - 1.0) * 0.5 > History::CUT_COSINE) ||
            !(zoom < History::CUT_ZOOM && zoom > 1.0 / History::CUT_ZOOM);
    }

    // The frame's camera into what the upscaler takes, and the history on to the next frame. `jitter`: the shift that the
    // frame's scene was drawn with, in its pixels. The matrices give a depth of 0 to 1; a draw with a reversed viewport is
    // stored as 1 less that.
    inline Scene SceneOf(const SceneCamera::One& camera, History& h, uint32_t width, uint32_t height, uint32_t outputWidth, const float jitter[2],
        double now)
    {
        Scene s;
        float registers[32];
        memcpy(registers, camera.words, sizeof(registers));
        Mat4 projection = FromRegisters(registers);
        const Mat4 view = FromRegisters(registers + 16);
        if (camera.reversed)
        {
            for (int j = 0; j < 4; j++)
                projection[2][j] = projection[3][j] - projection[2][j];
        }

        s.terms = DepthTermsOf(PerspectiveOf(projection), 1.0);
        if (!s.terms.ok || width == 0 || height == 0)
        {
            h.ok = false;
            return s;
        }

        const Mat4 clip = Mul(projection, view);
        const double tangents[2] = { projection[0][0], projection[1][1] };
        const Window window = { 0.5 / double(width), 0.5 / double(height), 1.0, 1.0 };
        s.fresh = !h.ok || h.width != width || h.height != height || !(now - h.time < History::PAUSE_SECONDS) || Cut(h, view, tangents);
        if (s.fresh || !MotionRows(h.clip, clip, window, s.rows))
        {
            static constexpr float STILL[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1 };
            std::copy(std::begin(STILL), std::end(STILL), s.rows);
            s.fresh = true;
        }

        s.phases = JitterPhases(width, outputWidth);
        for (int i = 0; i < 2; i++)
        {
            s.jitter[i] = jitter[i];
            s.jitterBefore[i] = h.jitter[i];
            h.jitter[i] = jitter[i];
            h.tangents[i] = tangents[i];
        }
        s.ok = true;

        h.ok = true;
        h.view = view;
        h.clip = clip;
        h.time = now;
        h.width = width;
        h.height = height;
        return s;
    }

    // The passes' constants, fsr3_common.glsli's, as in the base's render/fsr3.cpp.
    struct Constants
    {
        float lr[4], hr[4], jit[4], dep[4], k0[4], k1[4], k2[4], cam[12], acc0[4], acc1[4], acc2[4];
    };
    static_assert(sizeof(Constants) == 208);

    // `velocity`: there is a velocity map. `rounding`, 0 to 1: where this frame's rounding of the history begins (its 10 bits
    // are right on average over the frames). `number`: MovedFrame's.
    inline Constants ConstantsOf(const Scene& scene, uint32_t width, uint32_t height, uint32_t outputWidth, uint32_t outputHeight, float sharpness,
        bool velocity, bool fresh, float rounding, uint32_t number)
    {
        Constants k{};
        const float w = float(width), h = float(height), ow = float(outputWidth), oh = float(outputHeight);
        const auto put = [](float (&to)[4], float a, float b, float c, float d) { to[0] = a, to[1] = b, to[2] = c, to[3] = d; };
        put(k.lr, w, h, 1.0f / w, 1.0f / h);
        put(k.hr, ow, oh, 1.0f / ow, 1.0f / oh);
        put(k.jit, scene.jitter[0], scene.jitter[1], scene.jitterBefore[0], scene.jitterBefore[1]);
        put(k.dep, scene.terms.x, scene.terms.y, scene.terms.z, velocity && !fresh ? 1.0f : 0.0f);
        put(k.k0, fresh ? 1.0f : 0.0f, 0.1f / float(scene.phases), rounding, float(number));
        const uint32_t w2 = (width + 1) / 2, h2 = (height + 1) / 2, w4 = (w2 + 1) / 2, h4 = (h2 + 1) / 2, w8 = (w4 + 1) / 2, h8 = (h4 + 1) / 2;
        put(k.k1, 1.0f / float(w8), SharpenWeight(sharpness, MOVING_SHARE), 1.0f / float(h8), 1.37e-5f * 0.5f * std::sqrt(w * w + h * h));
        put(k.k2, 1.0f / float(w2), 1.0f / float(h2), 1.0f / float(w4), 1.0f / float(h4));
        std::copy(std::begin(scene.rows), std::end(scene.rows), k.cam);
        put(k.acc0, scene.jitter[0] - 0.5f, scene.jitter[1] - 0.5f, -0.5f * w / ow, -0.5f * h / oh);
        put(k.acc1, scene.jitter[0] / w, scene.jitter[1] / h, std::min(ow / w, 1.99f) - 1.0f, 0.0f);
        put(k.acc2, w / ow, h / oh, 0.0f, 0.0f);
        return k;
    }
}
