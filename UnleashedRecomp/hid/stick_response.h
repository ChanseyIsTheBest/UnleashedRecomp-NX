// One stick's response, after the renut ultimate base's sdk/include/rex/input/stick_response_rule.h (nfsmw-nx, StevensND and RandomTask-1).
// A worn stick rests off its centre or no longer reaches its edge, and a game ignores the first part of the travel (its own dead zone). The
// numbers are "as the game has it" at 0:
//   dead zone        the part of the travel around the centre that gives nothing
//   anti dead zone   what the game sees right past it (near the game's own dead zone, the first small push already counts)
//   outer dead zone  the part at the edge that already counts as fully pushed
// Each axis on its own. Header only: tools/deko3d/stick_response_test.cpp checks it.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace hid
{
    struct StickResponse
    {
        float deadzone = 0.0f;      // 0 to 0.5 of the travel
        float antiDeadzone = 0.0f;  // 0 to 0.9 of what the game sees
        float outerDeadzone = 0.0f; // 0 to 0.5 of the travel

        bool IsIdentity() const { return !(deadzone > 0.0f) && !(antiDeadzone > 0.0f) && !(outerDeadzone > 0.0f); }
    };

    // A config file's own numbers held to what makes sense (a NaN would give a dead stick).
    inline StickResponse MakeStickResponse(float deadzone, float antiDeadzone, float outerDeadzone)
    {
        const auto held = [](float value, float high) { return std::isfinite(value) ? std::clamp(value, 0.0f, high) : 0.0f; };
        return { held(deadzone, 0.5f), held(antiDeadzone, 0.9f), held(outerDeadzone, 0.5f) };
    }

    // One axis. Untouched when the response is the identity.
    inline int16_t ShapeStickAxis(int16_t value, const StickResponse& response)
    {
        if (response.IsIdentity())
            return value;

        const float pushed = std::min(std::abs(float(value)) / 32767.0f, 1.0f);
        if (pushed <= response.deadzone)
            return 0;

        const float span = std::max(1.0f - response.deadzone - response.outerDeadzone, 0.01f);
        const float travel = std::min((pushed - response.deadzone) / span, 1.0f);
        const float out = std::min(response.antiDeadzone + (1.0f - response.antiDeadzone) * travel, 1.0f);
        const int32_t shaped = int32_t(std::lround(out * 32767.0f));
        return int16_t(value < 0 ? -shaped : shaped);
    }

    // The motors' speed at a strength of 0 to 1 (1: the game's own).
    inline uint16_t ScaleMotorSpeed(uint16_t speed, float strength)
    {
        if (!(strength < 1.0f)) // (a NaN too)
            return speed;
        return uint16_t(std::lround(float(speed) * std::max(strength, 0.0f)));
    }
}
