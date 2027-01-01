#pragma once

#include <SDL.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace retrohub {

enum class RetroButton : size_t {
    Up = 0,
    Down,
    Left,
    Right,
    A,
    B,
    X,
    Y,
    L,
    R,
    L2,
    R2,
    L3,
    R3,
    Start,
    Select,
    Count
};

constexpr size_t kRetroButtonCount = static_cast<size_t>(RetroButton::Count);

constexpr int kPadBindNone = -1;
constexpr int kPadBindTriggerLeft = -2;
constexpr int kPadBindTriggerRight = -3;

struct InputBindings {
    std::array<int, kRetroButtonCount> keyScancodes{};
    std::array<int, kRetroButtonCount> padButtons{};
    bool leftStickToDpad = true;
    float stickDeadzone = 0.20f; // clamped 0.05f..0.45f
    int preferredControllerIndex = 0;

    static InputBindings makeDefault();
    void resetKeyboardDefaults();
    void resetGamepadDefaults();

    static const char* buttonKeyName(RetroButton btn);
    static const char* buttonLabelPtBr(RetroButton btn);
    static unsigned toLibretroJoypadId(RetroButton btn);

    static std::string scancodeLabel(int scancode);
    static std::string scancodeToIni(int scancode);
    static int scancodeFromIni(const std::string& name, int fallback);

    static std::string padBindingLabel(int bind);
    static std::string padBindingToIni(int bind);
    static int padBindingFromIni(const std::string& name, int fallback);

    bool isDigitalPressed(RetroButton btn, const Uint8* keys, SDL_GameController* pad) const;
    int16_t pollAnalog(unsigned index, unsigned id, SDL_GameController* pad) const;
};

} // namespace retrohub
