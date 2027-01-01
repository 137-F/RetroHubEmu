#include "input_config.hpp"

#include <libretro.h>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace retrohub {

namespace {

constexpr int kTriggerThreshold = 12000;

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

float clampedDeadzone(float dz) {
    return std::clamp(dz, 0.05f, 0.45f);
}

} // namespace

InputBindings InputBindings::makeDefault() {
    InputBindings bindings;
    bindings.resetKeyboardDefaults();
    bindings.resetGamepadDefaults();
    bindings.leftStickToDpad = true;
    bindings.stickDeadzone = 0.20f;
    bindings.preferredControllerIndex = 0;
    return bindings;
}

void InputBindings::resetKeyboardDefaults() {
    keyScancodes[static_cast<size_t>(RetroButton::Up)] = SDL_SCANCODE_UP;
    keyScancodes[static_cast<size_t>(RetroButton::Down)] = SDL_SCANCODE_DOWN;
    keyScancodes[static_cast<size_t>(RetroButton::Left)] = SDL_SCANCODE_LEFT;
    keyScancodes[static_cast<size_t>(RetroButton::Right)] = SDL_SCANCODE_RIGHT;
    keyScancodes[static_cast<size_t>(RetroButton::A)] = SDL_SCANCODE_X;
    keyScancodes[static_cast<size_t>(RetroButton::B)] = SDL_SCANCODE_Z;
    keyScancodes[static_cast<size_t>(RetroButton::X)] = SDL_SCANCODE_C;
    keyScancodes[static_cast<size_t>(RetroButton::Y)] = SDL_SCANCODE_V;
    keyScancodes[static_cast<size_t>(RetroButton::L)] = SDL_SCANCODE_Q;
    keyScancodes[static_cast<size_t>(RetroButton::R)] = SDL_SCANCODE_E;
    keyScancodes[static_cast<size_t>(RetroButton::L2)] = SDL_SCANCODE_1;
    keyScancodes[static_cast<size_t>(RetroButton::R2)] = SDL_SCANCODE_3;
    keyScancodes[static_cast<size_t>(RetroButton::L3)] = SDL_SCANCODE_F;
    keyScancodes[static_cast<size_t>(RetroButton::R3)] = SDL_SCANCODE_G;
    keyScancodes[static_cast<size_t>(RetroButton::Start)] = SDL_SCANCODE_RETURN;
    keyScancodes[static_cast<size_t>(RetroButton::Select)] = SDL_SCANCODE_BACKSPACE;
}

void InputBindings::resetGamepadDefaults() {
    padButtons[static_cast<size_t>(RetroButton::Up)] = SDL_CONTROLLER_BUTTON_DPAD_UP;
    padButtons[static_cast<size_t>(RetroButton::Down)] = SDL_CONTROLLER_BUTTON_DPAD_DOWN;
    padButtons[static_cast<size_t>(RetroButton::Left)] = SDL_CONTROLLER_BUTTON_DPAD_LEFT;
    padButtons[static_cast<size_t>(RetroButton::Right)] = SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
    padButtons[static_cast<size_t>(RetroButton::A)] = SDL_CONTROLLER_BUTTON_B;
    padButtons[static_cast<size_t>(RetroButton::B)] = SDL_CONTROLLER_BUTTON_A;
    padButtons[static_cast<size_t>(RetroButton::X)] = SDL_CONTROLLER_BUTTON_Y;
    padButtons[static_cast<size_t>(RetroButton::Y)] = SDL_CONTROLLER_BUTTON_X;
    padButtons[static_cast<size_t>(RetroButton::L)] = SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
    padButtons[static_cast<size_t>(RetroButton::R)] = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
    padButtons[static_cast<size_t>(RetroButton::L2)] = kPadBindTriggerLeft;
    padButtons[static_cast<size_t>(RetroButton::R2)] = kPadBindTriggerRight;
    padButtons[static_cast<size_t>(RetroButton::L3)] = SDL_CONTROLLER_BUTTON_LEFTSTICK;
    padButtons[static_cast<size_t>(RetroButton::R3)] = SDL_CONTROLLER_BUTTON_RIGHTSTICK;
    padButtons[static_cast<size_t>(RetroButton::Start)] = SDL_CONTROLLER_BUTTON_START;
    padButtons[static_cast<size_t>(RetroButton::Select)] = SDL_CONTROLLER_BUTTON_BACK;
}

const char* InputBindings::buttonKeyName(RetroButton btn) {
    switch (btn) {
        case RetroButton::Up: return "up";
        case RetroButton::Down: return "down";
        case RetroButton::Left: return "left";
        case RetroButton::Right: return "right";
        case RetroButton::A: return "a";
        case RetroButton::B: return "b";
        case RetroButton::X: return "x";
        case RetroButton::Y: return "y";
        case RetroButton::L: return "l";
        case RetroButton::R: return "r";
        case RetroButton::L2: return "l2";
        case RetroButton::R2: return "r2";
        case RetroButton::L3: return "l3";
        case RetroButton::R3: return "r3";
        case RetroButton::Start: return "start";
        case RetroButton::Select: return "select";
        case RetroButton::Count: break;
    }
    return "unknown";
}

const char* InputBindings::buttonLabelPtBr(RetroButton btn) {
    switch (btn) {
        case RetroButton::Up: return "Cima";
        case RetroButton::Down: return "Baixo";
        case RetroButton::Left: return "Esquerda";
        case RetroButton::Right: return "Direita";
        case RetroButton::A: return "A (Confirmar)";
        case RetroButton::B: return "B (Voltar)";
        case RetroButton::X: return "X";
        case RetroButton::Y: return "Y";
        case RetroButton::L: return "L1 / L";
        case RetroButton::R: return "R1 / R";
        case RetroButton::L2: return "L2 / LT";
        case RetroButton::R2: return "R2 / RT";
        case RetroButton::L3: return "L3";
        case RetroButton::R3: return "R3";
        case RetroButton::Start: return "Start";
        case RetroButton::Select: return "Select";
        case RetroButton::Count: break;
    }
    return "Desconhecido";
}

unsigned InputBindings::toLibretroJoypadId(RetroButton btn) {
    switch (btn) {
        case RetroButton::Up: return RETRO_DEVICE_ID_JOYPAD_UP;
        case RetroButton::Down: return RETRO_DEVICE_ID_JOYPAD_DOWN;
        case RetroButton::Left: return RETRO_DEVICE_ID_JOYPAD_LEFT;
        case RetroButton::Right: return RETRO_DEVICE_ID_JOYPAD_RIGHT;
        case RetroButton::A: return RETRO_DEVICE_ID_JOYPAD_A;
        case RetroButton::B: return RETRO_DEVICE_ID_JOYPAD_B;
        case RetroButton::X: return RETRO_DEVICE_ID_JOYPAD_X;
        case RetroButton::Y: return RETRO_DEVICE_ID_JOYPAD_Y;
        case RetroButton::L: return RETRO_DEVICE_ID_JOYPAD_L;
        case RetroButton::R: return RETRO_DEVICE_ID_JOYPAD_R;
        case RetroButton::L2: return RETRO_DEVICE_ID_JOYPAD_L2;
        case RetroButton::R2: return RETRO_DEVICE_ID_JOYPAD_R2;
        case RetroButton::L3: return RETRO_DEVICE_ID_JOYPAD_L3;
        case RetroButton::R3: return RETRO_DEVICE_ID_JOYPAD_R3;
        case RetroButton::Start: return RETRO_DEVICE_ID_JOYPAD_START;
        case RetroButton::Select: return RETRO_DEVICE_ID_JOYPAD_SELECT;
        case RetroButton::Count: break;
    }
    return RETRO_DEVICE_ID_JOYPAD_B;
}

std::string InputBindings::scancodeLabel(int scancode) {
    if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_NUM_SCANCODES) {
        return "Nenhum";
    }
    switch (scancode) {
        case SDL_SCANCODE_UP: return "Seta Cima";
        case SDL_SCANCODE_DOWN: return "Seta Baixo";
        case SDL_SCANCODE_LEFT: return "Seta Esq.";
        case SDL_SCANCODE_RIGHT: return "Seta Dir.";
        case SDL_SCANCODE_RETURN: return "Enter";
        case SDL_SCANCODE_SPACE: return "Espaco";
        default: break;
    }
    const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode));
    if (name == nullptr || name[0] == '\0') {
        return "Key " + std::to_string(scancode);
    }
    return std::string(name);
}

std::string InputBindings::scancodeToIni(int scancode) {
    if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_NUM_SCANCODES) {
        return "None";
    }
    const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode));
    if (name == nullptr || name[0] == '\0') {
        return "None";
    }
    return std::string(name);
}

int InputBindings::scancodeFromIni(const std::string& name, int fallback) {
    if (name.empty()) {
        return fallback;
    }
    const std::string lower = toLowerAscii(name);
    if (lower == "none") {
        return SDL_SCANCODE_UNKNOWN;
    }
    const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
    if (sc != SDL_SCANCODE_UNKNOWN) {
        return static_cast<int>(sc);
    }
    return fallback;
}

std::string InputBindings::padBindingLabel(int bind) {
    if (bind == kPadBindNone) {
        return "Nenhum";
    }
    if (bind == kPadBindTriggerLeft) {
        return "LT / L2";
    }
    if (bind == kPadBindTriggerRight) {
        return "RT / R2";
    }
    if (bind < 0 || bind >= SDL_CONTROLLER_BUTTON_MAX) {
        return "Nenhum";
    }
    switch (static_cast<SDL_GameControllerButton>(bind)) {
        case SDL_CONTROLLER_BUTTON_A: return "A";
        case SDL_CONTROLLER_BUTTON_B: return "B";
        case SDL_CONTROLLER_BUTTON_X: return "X";
        case SDL_CONTROLLER_BUTTON_Y: return "Y";
        case SDL_CONTROLLER_BUTTON_BACK: return "Back / Select";
        case SDL_CONTROLLER_BUTTON_GUIDE: return "Guide";
        case SDL_CONTROLLER_BUTTON_START: return "Start";
        case SDL_CONTROLLER_BUTTON_LEFTSTICK: return "L3";
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return "R3";
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return "LB / L1";
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "RB / R1";
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return "D-Pad Cima";
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return "D-Pad Baixo";
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return "D-Pad Esq.";
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return "D-Pad Dir.";
        default: break;
    }
    const char* str = SDL_GameControllerGetStringForButton(static_cast<SDL_GameControllerButton>(bind));
    if (str == nullptr || str[0] == '\0') {
        return "Nenhum";
    }
    return std::string(str);
}

std::string InputBindings::padBindingToIni(int bind) {
    if (bind == kPadBindNone) {
        return "none";
    }
    if (bind == kPadBindTriggerLeft) {
        return "triggerleft";
    }
    if (bind == kPadBindTriggerRight) {
        return "triggerright";
    }
    if (bind < 0 || bind >= SDL_CONTROLLER_BUTTON_MAX) {
        return "none";
    }
    const char* str = SDL_GameControllerGetStringForButton(static_cast<SDL_GameControllerButton>(bind));
    if (str == nullptr || str[0] == '\0') {
        return "none";
    }
    return std::string(str);
}

int InputBindings::padBindingFromIni(const std::string& name, int fallback) {
    if (name.empty()) {
        return fallback;
    }
    const std::string lower = toLowerAscii(name);
    if (lower == "none") {
        return kPadBindNone;
    }
    if (lower == "triggerleft") {
        return kPadBindTriggerLeft;
    }
    if (lower == "triggerright") {
        return kPadBindTriggerRight;
    }
    const SDL_GameControllerButton btn = SDL_GameControllerGetButtonFromString(lower.c_str());
    if (btn != SDL_CONTROLLER_BUTTON_INVALID) {
        return static_cast<int>(btn);
    }
    return fallback;
}

bool InputBindings::isDigitalPressed(RetroButton btn, const Uint8* keys, SDL_GameController* pad) const {
    const size_t idx = static_cast<size_t>(btn);
    if (idx >= kRetroButtonCount) {
        return false;
    }

    if (keys != nullptr) {
        const int sc = keyScancodes[idx];
        if (sc > SDL_SCANCODE_UNKNOWN && sc < SDL_NUM_SCANCODES && keys[sc] != 0) {
            return true;
        }
    }

    if (pad != nullptr) {
        const int bind = padButtons[idx];
        if (bind == kPadBindTriggerLeft) {
            if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > kTriggerThreshold) {
                return true;
            }
        } else if (bind == kPadBindTriggerRight) {
            if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > kTriggerThreshold) {
                return true;
            }
        } else if (bind >= 0 && bind < SDL_CONTROLLER_BUTTON_MAX) {
            if (SDL_GameControllerGetButton(pad, static_cast<SDL_GameControllerButton>(bind)) != 0) {
                return true;
            }
        }

        if (leftStickToDpad) {
            const float dz = clampedDeadzone(stickDeadzone);
            const int stickThreshold = static_cast<int>(std::lround(dz * 32767.0f));
            switch (btn) {
                case RetroButton::Up:
                    return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY) < -stickThreshold;
                case RetroButton::Down:
                    return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY) > stickThreshold;
                case RetroButton::Left:
                    return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX) < -stickThreshold;
                case RetroButton::Right:
                    return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX) > stickThreshold;
                default:
                    break;
            }
        }
    }

    return false;
}

int16_t InputBindings::pollAnalog(unsigned index, unsigned id, SDL_GameController* pad) const {
    if (pad == nullptr) {
        return 0;
    }

    SDL_GameControllerAxis axis = SDL_CONTROLLER_AXIS_INVALID;
    if (index == RETRO_DEVICE_INDEX_ANALOG_LEFT) {
        if (id == RETRO_DEVICE_ID_ANALOG_X) axis = SDL_CONTROLLER_AXIS_LEFTX;
        else if (id == RETRO_DEVICE_ID_ANALOG_Y) axis = SDL_CONTROLLER_AXIS_LEFTY;
    } else if (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT) {
        if (id == RETRO_DEVICE_ID_ANALOG_X) axis = SDL_CONTROLLER_AXIS_RIGHTX;
        else if (id == RETRO_DEVICE_ID_ANALOG_Y) axis = SDL_CONTROLLER_AXIS_RIGHTY;
    }

    if (axis == SDL_CONTROLLER_AXIS_INVALID) {
        return 0;
    }

    const int16_t raw = SDL_GameControllerGetAxis(pad, axis);
    const float norm = std::clamp(static_cast<float>(raw) / 32767.0f, -1.0f, 1.0f);
    const float dz = clampedDeadzone(stickDeadzone);
    const float absVal = std::fabs(norm);
    if (absVal <= dz) {
        return 0;
    }

    const float scaled = std::clamp((absVal - dz) / (1.0f - dz), 0.0f, 1.0f);
    const float signedVal = (norm < 0.0f) ? -scaled : scaled;
    return static_cast<int16_t>(std::lround(signedVal * 32767.0f));
}

} // namespace retrohub
