#include <stdafx.h>
#include <hid/input_script.h>
#include <user/config.h>

// SwitchInputScript: "start@900-3000/60 a@3200 lup@3300-3600": a button (or a direction of a stick) at a frame, from one frame
// to another, or again and again in between, held for eight frames each time.
namespace
{
    constexpr uint32_t kHeldFrames = 8;
    std::atomic<uint32_t> g_frame;

    struct Step
    {
        uint16_t buttons = 0;
        int16_t XAMINPUT_GAMEPAD::* axis = nullptr;
        int16_t value = 0;
        uint8_t XAMINPUT_GAMEPAD::* trigger = nullptr;
        uint32_t from = 0, to = 0, period = 0;
    };

    bool SetControl(Step& step, std::string_view name)
    {
        static const std::pair<std::string_view, uint16_t> s_buttons[] = {
            { "up", XAMINPUT_GAMEPAD_DPAD_UP }, { "down", XAMINPUT_GAMEPAD_DPAD_DOWN }, { "left", XAMINPUT_GAMEPAD_DPAD_LEFT },
            { "right", XAMINPUT_GAMEPAD_DPAD_RIGHT }, { "start", XAMINPUT_GAMEPAD_START }, { "back", XAMINPUT_GAMEPAD_BACK },
            { "lb", XAMINPUT_GAMEPAD_LEFT_SHOULDER }, { "rb", XAMINPUT_GAMEPAD_RIGHT_SHOULDER },
            { "a", XAMINPUT_GAMEPAD_A }, { "b", XAMINPUT_GAMEPAD_B }, { "x", XAMINPUT_GAMEPAD_X }, { "y", XAMINPUT_GAMEPAD_Y } };
        for (auto& [button, mask] : s_buttons)
        {
            if (name == button)
            {
                step.buttons = mask;
                return true;
            }
        }

        if (name == "lt" || name == "rt")
        {
            step.trigger = name == "lt" ? &XAMINPUT_GAMEPAD::bLeftTrigger : &XAMINPUT_GAMEPAD::bRightTrigger;
            return true;
        }

        const bool left = name.starts_with('l');
        if (name.size() < 3 || (!left && !name.starts_with('r')))
            return false;
        const auto way = name.substr(1);
        const bool vertical = way == "up" || way == "down";
        if (!vertical && way != "left" && way != "right")
            return false;
        step.axis = left ? (vertical ? &XAMINPUT_GAMEPAD::sThumbLY : &XAMINPUT_GAMEPAD::sThumbLX)
                         : (vertical ? &XAMINPUT_GAMEPAD::sThumbRY : &XAMINPUT_GAMEPAD::sThumbRX);
        step.value = way == "up" || way == "right" ? 32767 : -32768;
        return true;
    }

    std::vector<Step> Parse(const std::string& script)
    {
        std::vector<Step> steps;
        std::istringstream words(script);
        for (std::string word; words >> word;)
        {
            Step step;
            const size_t at = word.find('@');
            if (at == std::string::npos || !SetControl(step, std::string_view(word).substr(0, at)))
            {
                fprintf(stderr, "[input script] not understood: %s\n", word.c_str());
                continue;
            }
            const int read = sscanf(word.c_str() + at + 1, "%u-%u/%u", &step.from, &step.to, &step.period);
            if (read < 2)
                step.to = step.from + kHeldFrames;
            steps.push_back(step);
        }
        return steps;
    }
}

void AdvanceInputScript(uint64_t frame)
{
    g_frame.store(uint32_t(frame), std::memory_order_relaxed);
}

bool ApplyInputScript(XAMINPUT_GAMEPAD& pad)
{
    static const std::vector<Step> s_steps = Parse(Config::SwitchInputScript);
    const uint32_t frame = g_frame.load(std::memory_order_relaxed);
    for (auto& step : s_steps)
    {
        if (frame < step.from || frame >= step.to || (step.period != 0 && (frame - step.from) % step.period >= kHeldFrames))
            continue;
        pad.wButtons = uint16_t(pad.wButtons | step.buttons);
        if (step.axis != nullptr)
            pad.*step.axis = step.value;
        if (step.trigger != nullptr)
            pad.*step.trigger = 255;
    }
    return !s_steps.empty();
}
