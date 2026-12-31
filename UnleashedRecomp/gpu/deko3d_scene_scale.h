#pragma once

// The scene's size in pixels, by SwitchSceneScale (a part of the screen's size, the interface at the screen's own) or by the
// Resolution Scale option, and whether it is enlarged (SwitchUpscaler, deko3d_upscale.h).
#include <cstdint>

namespace deko3d_port::scene_scale
{
    static constexpr float LOWEST = 0.5f;

    // The key as it takes effect: 1.0 is off (the Resolution Scale option decides, as before), and so is anything that is no
    // part of the screen: 0, below, 1 and above (the menu adds hundredths: its 1 may come out a little below), not a number.
    // Too small a part becomes the smallest that is allowed.
    constexpr float Effective(float key)
    {
        if (!(key > 0.0f && key < 0.995f))
            return 1.0f;
        return key < LOWEST ? LOWEST : key;
    }

    constexpr bool On(float effective)
    {
        return effective < 1.0f;
    }

    // One side of the scene. Even, so that the game's half-size targets are half of it.
    constexpr uint32_t Side(uint32_t screen, float effective)
    {
        if (!On(effective) || screen < 16)
            return screen;
        const uint32_t side = 2 * uint32_t(double(screen) * double(effective) * 0.5 + 0.5);
        return side < 8 ? 8 : side > screen ? screen : side;
    }

    // One side of the scene by the Resolution Scale option, for SwitchSceneScale at 1.
    constexpr uint32_t OptionSide(uint32_t screen, float option)
    {
        return uint32_t(__builtin_roundf(float(screen) * option));
    }

    // Whether a picture is enlarged for the screen: by its pixels, never by a scale, which may miss 1 by a rounding (a config.toml
    // that has 0.9999999 or 1.000001 means the screen's size).
    constexpr bool Enlarges(uint32_t width, uint32_t height, uint32_t screenWidth, uint32_t screenHeight)
    {
        return width <= screenWidth && height <= screenHeight && (width != screenWidth || height != screenHeight);
    }

    constexpr bool Enlarges(float option, uint32_t screenWidth, uint32_t screenHeight)
    {
        return Enlarges(OptionSide(screenWidth, option), OptionSide(screenHeight, option), screenWidth, screenHeight);
    }

    static_assert(OptionSide(1280, 0.9999999f) == 1280 && OptionSide(720, 0.9999999f) == 720 && OptionSide(1920, 0.9999999f) == 1920 &&
        OptionSide(1080, 0.9999999f) == 1080);
    static_assert(OptionSide(1920, 0.8333333f) == 1600 && OptionSide(1080, 0.8333333f) == 900); // [Switch] SwitchDockedResolutionScale
    static_assert(OptionSide(1280, 1.000001f) == 1280 && OptionSide(720, 1.000001f) == 720 && OptionSide(1920, 1.000001f) == 1920 &&
        OptionSide(1080, 1.000001f) == 1080);
    static_assert(!Enlarges(0.9999999f, 1280, 720) && !Enlarges(0.9999999f, 1920, 1080) && !Enlarges(1.000001f, 1280, 720) &&
        !Enlarges(1.000001f, 1920, 1080) && !Enlarges(1.0f, 1280, 720) && !Enlarges(2.0f, 1280, 720));
    static_assert(Enlarges(0.9f, 1280, 720) && Enlarges(0.8f, 1920, 1080) && Enlarges(0.999f, 1920, 1080));

    static_assert(Side(1280, 0.75f) == 960 && Side(720, 0.75f) == 540);
    static_assert(Side(1920, 0.75f) == 1440 && Side(1080, 0.75f) == 810);
    static_assert(Side(1280, 0.667f) == 854 && Side(720, 0.667f) == 480); // 2/3: 853.3 is no width.
    static_assert(Side(1920, 0.667f) == 1280 && Side(1080, 0.667f) == 720);
    static_assert(Side(1280, 0.5f) == 640 && Side(1080, 0.5f) == 540);
    static_assert(Side(1280, 1.0f) == 1280 && Side(0, 0.5f) == 0);
    static_assert(Effective(1.0f) == 1.0f && Effective(0.99f + 0.01f) == 1.0f && Effective(3.0f) == 1.0f && Effective(0.0f) == 1.0f &&
        Effective(-1.0f) == 1.0f && Effective(__builtin_nanf("")) == 1.0f && Effective(0.1f) == LOWEST && Effective(0.75f) == 0.75f);
}
