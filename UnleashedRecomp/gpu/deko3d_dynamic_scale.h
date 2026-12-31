#pragma once

// SwitchDynamicSceneScale: the scene's size (deko3d_scene_scale.h) by the GPU's time a frame. The rules are the renut ultimate
// base's dynamic resolution (its ports 52, 119, 719, 1072, 1224; from banjo-nx, sasrt-nx, smwos-nx and KazekiKitten's fh1-nx),
// with longer waits: this game makes all its targets anew at a change of size, where the base keeps a set for each height.
#include <algorithm>
#include <cstdint>

namespace deko3d_port::dynamic_scale
{
    static constexpr int MAX_STEPS = 3;
    static constexpr double AVERAGE_WEIGHT = 0.06; // half a second at 30 frames a second
    static constexpr double DOWN_AFTER_S = 5.0;    // since the last change
    static constexpr double UP_AFTER_S = 10.0;     // with room all the time
    static constexpr double UP_ROOM_MS = 1.0;
    static constexpr double WRONG_UP_S = 20.0;     // a step down so soon after a step up: that step was wrong
    static constexpr double LONGEST_WAIT_S = 240.0;
    static constexpr double LONGEST_FRAME_MS = 200.0; // longer: no frame of the game's, but a stall

    // The scales from the lowest to the highest: the ends, and their middle when they are far enough apart.
    inline int Steps(float low, float high, float (&out)[MAX_STEPS])
    {
        int n = 0;
        out[n++] = low;
        if (high - low >= 0.15f)
            out[n++] = (low + high) * 0.5f;
        if (high > low)
            out[n++] = high;
        return n;
    }

    struct Governor
    {
        float steps[MAX_STEPS]{};
        int count = 0;
        int step = 0;
        double average = 0.0;    // ms, 0: none yet
        double changedAt = 0.0;  // s
        double roomSince = -1.0; // s, below 0: none
        double upAt = -1e9;
        double upWait = 0.0;     // s from the last change to the next step up

        // Begins (or begins again: another range) at the highest scale.
        void Start(float low, float high, double now)
        {
            *this = Governor{};
            count = Steps(low, high, steps);
            step = count - 1;
            changedAt = now;
        }

        // How long the GPU would take at another step: `share` of its time follows the number of pixels.
        double Predicted(int other, double share) const
        {
            const double ratio = double(steps[other]) / double(steps[step]);
            return average * ((1.0 - share) + share * ratio * ratio);
        }

        void Change(int to, double now, bool up)
        {
            if (up)
            {
                upAt = now;
            }
            else
            {
                // (fh1-nx's NuevaEspera.)
                upWait = now - upAt < WRONG_UP_S ? std::clamp(upWait * 2.0, 30.0, LONGEST_WAIT_S) : 30.0;
            }
            step = to;
            changedAt = now;
            roomSince = -1.0;
            average = 0.0; // The frames to come are of another size.
        }

        // One frame of `gpuMs`; whether the step changed.
        bool Frame(double gpuMs, double budgetMs, double share, double now)
        {
            if (count < 2 || !(gpuMs > 0.0) || gpuMs > LONGEST_FRAME_MS || !(budgetMs > 0.0))
                return false;

            // The first frames after a change are those of the size before it, and of the change itself.
            if (now - changedAt < 1.0)
                return false;

            average = average > 0.0 ? average + (gpuMs - average) * AVERAGE_WEIGHT : gpuMs;

            if (average > budgetMs && step > 0)
            {
                roomSince = -1.0;
                if (now - changedAt < DOWN_AFTER_S)
                    return false;
                // The highest step that is predicted to fit, or the lowest.
                int to = step - 1;
                while (to > 0 && Predicted(to, share) > budgetMs)
                    to--;
                Change(to, now, false);
                return true;
            }

            if (step + 1 < count && Predicted(step + 1, share) <= budgetMs - UP_ROOM_MS)
            {
                if (roomSince < 0.0)
                    roomSince = now;
                if (now - roomSince < UP_AFTER_S || now - changedAt < upWait)
                    return false;
                Change(step + 1, now, true);
                return true;
            }

            roomSince = -1.0;
            return false;
        }

        float Scale() const { return count > 0 ? steps[step] : 1.0f; }
    };
}
