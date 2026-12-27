#include <alia/abi/ui/input/constants.h>

#include <emscripten/html5.h>

#include <cstring>

namespace {

alia_kmods_t
web_mods_from_keyboard_event(EmscriptenKeyboardEvent const* event)
{
    alia_kmods_t mods = 0;
    if (event->shiftKey)
        mods |= ALIA_KMOD_SHIFT;
    if (event->ctrlKey)
        mods |= ALIA_KMOD_CTRL;
    if (event->altKey)
        mods |= ALIA_KMOD_ALT;
    if (event->metaKey)
        mods |= ALIA_KMOD_WIN;
    return mods;
}

// key as the browser names it (in the `code` of a keyboard event)
struct web_key
{
    char const* code;
    alia_key_code_t logical;
    alia_hid_key_t hid;
};

constexpr web_key web_keys[] = {
    {"KeyA", ALIA_KEY_A, ALIA_HID_A},
    {"KeyB", ALIA_KEY_B, ALIA_HID_B},
    {"KeyC", ALIA_KEY_C, ALIA_HID_C},
    {"KeyD", ALIA_KEY_D, ALIA_HID_D},
    {"KeyE", ALIA_KEY_E, ALIA_HID_E},
    {"KeyF", ALIA_KEY_F, ALIA_HID_F},
    {"KeyG", ALIA_KEY_G, ALIA_HID_G},
    {"KeyH", ALIA_KEY_H, ALIA_HID_H},
    {"KeyI", ALIA_KEY_I, ALIA_HID_I},
    {"KeyJ", ALIA_KEY_J, ALIA_HID_J},
    {"KeyK", ALIA_KEY_K, ALIA_HID_K},
    {"KeyL", ALIA_KEY_L, ALIA_HID_L},
    {"KeyM", ALIA_KEY_M, ALIA_HID_M},
    {"KeyN", ALIA_KEY_N, ALIA_HID_N},
    {"KeyO", ALIA_KEY_O, ALIA_HID_O},
    {"KeyP", ALIA_KEY_P, ALIA_HID_P},
    {"KeyQ", ALIA_KEY_Q, ALIA_HID_Q},
    {"KeyR", ALIA_KEY_R, ALIA_HID_R},
    {"KeyS", ALIA_KEY_S, ALIA_HID_S},
    {"KeyT", ALIA_KEY_T, ALIA_HID_T},
    {"KeyU", ALIA_KEY_U, ALIA_HID_U},
    {"KeyV", ALIA_KEY_V, ALIA_HID_V},
    {"KeyW", ALIA_KEY_W, ALIA_HID_W},
    {"KeyX", ALIA_KEY_X, ALIA_HID_X},
    {"KeyY", ALIA_KEY_Y, ALIA_HID_Y},
    {"KeyZ", ALIA_KEY_Z, ALIA_HID_Z},
    {"Digit0", ALIA_KEY_DIGIT_0, ALIA_HID_DIGIT_0},
    {"Digit1", ALIA_KEY_DIGIT_1, ALIA_HID_DIGIT_1},
    {"Digit2", ALIA_KEY_DIGIT_2, ALIA_HID_DIGIT_2},
    {"Digit3", ALIA_KEY_DIGIT_3, ALIA_HID_DIGIT_3},
    {"Digit4", ALIA_KEY_DIGIT_4, ALIA_HID_DIGIT_4},
    {"Digit5", ALIA_KEY_DIGIT_5, ALIA_HID_DIGIT_5},
    {"Digit6", ALIA_KEY_DIGIT_6, ALIA_HID_DIGIT_6},
    {"Digit7", ALIA_KEY_DIGIT_7, ALIA_HID_DIGIT_7},
    {"Digit8", ALIA_KEY_DIGIT_8, ALIA_HID_DIGIT_8},
    {"Digit9", ALIA_KEY_DIGIT_9, ALIA_HID_DIGIT_9},
    {"F1", ALIA_KEY_F1, ALIA_HID_F1},
    {"F2", ALIA_KEY_F2, ALIA_HID_F2},
    {"F3", ALIA_KEY_F3, ALIA_HID_F3},
    {"F4", ALIA_KEY_F4, ALIA_HID_F4},
    {"F5", ALIA_KEY_F5, ALIA_HID_F5},
    {"F6", ALIA_KEY_F6, ALIA_HID_F6},
    {"F7", ALIA_KEY_F7, ALIA_HID_F7},
    {"F8", ALIA_KEY_F8, ALIA_HID_F8},
    {"F9", ALIA_KEY_F9, ALIA_HID_F9},
    {"F10", ALIA_KEY_F10, ALIA_HID_F10},
    {"F11", ALIA_KEY_F11, ALIA_HID_F11},
    {"F12", ALIA_KEY_F12, ALIA_HID_F12},
    {"F13", ALIA_KEY_F13, ALIA_HID_UNKNOWN},
    {"F14", ALIA_KEY_F14, ALIA_HID_UNKNOWN},
    {"F15", ALIA_KEY_F15, ALIA_HID_UNKNOWN},
    {"F16", ALIA_KEY_F16, ALIA_HID_UNKNOWN},
    {"F17", ALIA_KEY_F17, ALIA_HID_UNKNOWN},
    {"F18", ALIA_KEY_F18, ALIA_HID_UNKNOWN},
    {"F19", ALIA_KEY_F19, ALIA_HID_UNKNOWN},
    {"F20", ALIA_KEY_F20, ALIA_HID_UNKNOWN},
    {"F21", ALIA_KEY_F21, ALIA_HID_UNKNOWN},
    {"F22", ALIA_KEY_F22, ALIA_HID_UNKNOWN},
    {"F23", ALIA_KEY_F23, ALIA_HID_UNKNOWN},
    {"F24", ALIA_KEY_F24, ALIA_HID_UNKNOWN},
    {"Space", ALIA_KEY_SPACE, ALIA_HID_SPACE},
    {"Minus", ALIA_KEY_MINUS, ALIA_HID_MINUS},
    {"Equal", ALIA_KEY_EQUAL, ALIA_HID_EQUAL},
    {"Quote", ALIA_KEY_APOSTROPHE, ALIA_HID_APOSTROPHE},
    {"Comma", ALIA_KEY_COMMA, ALIA_HID_COMMA},
    {"Period", ALIA_KEY_PERIOD, ALIA_HID_PERIOD},
    {"Slash", ALIA_KEY_SLASH, ALIA_HID_SLASH},
    {"Semicolon", ALIA_KEY_SEMICOLON, ALIA_HID_SEMICOLON},
    {"Escape", ALIA_KEY_ESCAPE, ALIA_HID_ESCAPE},
    {"Enter", ALIA_KEY_ENTER, ALIA_HID_ENTER},
    {"Tab", ALIA_KEY_TAB, ALIA_HID_TAB},
    {"Backspace", ALIA_KEY_BACKSPACE, ALIA_HID_BACKSPACE},
    {"Insert", ALIA_KEY_INSERT, ALIA_HID_INSERT},
    {"Delete", ALIA_KEY_DEL, ALIA_HID_DELETE_FORWARD},
    {"ArrowRight", ALIA_KEY_RIGHT_ARROW, ALIA_HID_RIGHT_ARROW},
    {"ArrowLeft", ALIA_KEY_LEFT_ARROW, ALIA_HID_LEFT_ARROW},
    {"ArrowDown", ALIA_KEY_DOWN_ARROW, ALIA_HID_DOWN_ARROW},
    {"ArrowUp", ALIA_KEY_UP_ARROW, ALIA_HID_UP_ARROW},
    {"PageUp", ALIA_KEY_PAGE_UP, ALIA_HID_PAGE_UP},
    {"PageDown", ALIA_KEY_PAGE_DOWN, ALIA_HID_PAGE_DOWN},
    {"Home", ALIA_KEY_HOME, ALIA_HID_HOME},
    {"End", ALIA_KEY_END, ALIA_HID_END},
    {"CapsLock", ALIA_KEY_CAPS_LOCK, ALIA_HID_CAPS_LOCK},
    {"ShiftLeft", ALIA_KEY_LEFT_SHIFT, ALIA_HID_LEFT_SHIFT},
    {"ControlLeft", ALIA_KEY_LEFT_CONTROL, ALIA_HID_LEFT_CTRL},
    {"AltLeft", ALIA_KEY_LEFT_ALT, ALIA_HID_LEFT_ALT},
    {"MetaLeft", ALIA_KEY_LEFT_SUPER, ALIA_HID_LEFT_GUI},
    {"ShiftRight", ALIA_KEY_RIGHT_SHIFT, ALIA_HID_RIGHT_SHIFT},
    {"ControlRight", ALIA_KEY_RIGHT_CONTROL, ALIA_HID_RIGHT_CTRL},
    {"AltRight", ALIA_KEY_RIGHT_ALT, ALIA_HID_RIGHT_ALT},
    {"MetaRight", ALIA_KEY_RIGHT_SUPER, ALIA_HID_RIGHT_GUI},
    {"ContextMenu", ALIA_KEY_MENU, ALIA_HID_APPLICATION},
    {"NumpadDecimal", ALIA_KEY_KP_DECIMAL, ALIA_HID_KP_DECIMAL},
    {"NumpadDivide", ALIA_KEY_KP_DIVIDE, ALIA_HID_KP_DIVIDE},
    {"NumpadMultiply", ALIA_KEY_KP_MULTIPLY, ALIA_HID_KP_MULTIPLY},
    {"NumpadSubtract", ALIA_KEY_KP_SUBTRACT, ALIA_HID_KP_MINUS},
    {"NumpadAdd", ALIA_KEY_KP_ADD, ALIA_HID_KP_PLUS},
    {"NumpadEnter", ALIA_KEY_KP_ENTER, ALIA_HID_KP_ENTER},
    {"NumpadEqual", ALIA_KEY_KP_EQUAL, ALIA_HID_KEYPAD_EQUAL},
    {"Numpad0", ALIA_KEY_KP_0, ALIA_HID_KP_0},
    {"Numpad1", ALIA_KEY_KP_1, ALIA_HID_KP_1},
    {"Numpad2", ALIA_KEY_KP_2, ALIA_HID_KP_2},
    {"Numpad3", ALIA_KEY_KP_3, ALIA_HID_KP_3},
    {"Numpad4", ALIA_KEY_KP_4, ALIA_HID_KP_4},
    {"Numpad5", ALIA_KEY_KP_5, ALIA_HID_KP_5},
    {"Numpad6", ALIA_KEY_KP_6, ALIA_HID_KP_6},
    {"Numpad7", ALIA_KEY_KP_7, ALIA_HID_KP_7},
    {"Numpad8", ALIA_KEY_KP_8, ALIA_HID_KP_8},
    {"Numpad9", ALIA_KEY_KP_9, ALIA_HID_KP_9},
    {"Clear", ALIA_KEY_CLEAR, ALIA_HID_UNKNOWN},
    {"Help", ALIA_KEY_HELP, ALIA_HID_UNKNOWN},
    // The logical codes for these are GLFW's, since Alia has no names for
    // them.
    {"BracketLeft", 91, ALIA_HID_LEFT_BRACKET},
    {"Backslash", 92, ALIA_HID_BACKSLASH},
    {"BracketRight", 93, ALIA_HID_RIGHT_BRACKET},
    {"Backquote", 96, ALIA_HID_GRAVE_ACCENT},
    // These only have HID codes.
    {"IntlBackslash", ALIA_KEY_UNKNOWN, ALIA_HID_INTL_BACKSLASH},
    {"PrintScreen", ALIA_KEY_UNKNOWN, ALIA_HID_PRINT_SCREEN},
    {"ScrollLock", ALIA_KEY_UNKNOWN, ALIA_HID_SCROLL_LOCK},
    {"Pause", ALIA_KEY_UNKNOWN, ALIA_HID_PAUSE},
    {"NumLock", ALIA_KEY_UNKNOWN, ALIA_HID_NUM_LOCK},
};

web_key const*
find_web_key(char const* code)
{
    for (web_key const& key : web_keys)
    {
        if (std::strcmp(key.code, code) == 0)
            return &key;
    }
    return nullptr;
}

// Get the key that `event` is about, or null if Alia has no code for it.
web_key const*
web_key_from_keyboard_event(EmscriptenKeyboardEvent const* event)
{
    // When Num Lock is off, most of the keypad's keys act as other keys (e.g.,
    // Home), and `key` has the name of that one.
    if (std::strncmp(event->code, "Numpad", 6) == 0)
    {
        if (web_key const* key = find_web_key(event->key))
        {
            if (key->logical != ALIA_KEY_ENTER)
                return key;
        }
    }
    return find_web_key(event->code);
}

alia_key_info
web_key_info_from_keyboard_event(EmscriptenKeyboardEvent const* event)
{
    alia_key_info info{};
    info.mods = web_mods_from_keyboard_event(event);
    if (web_key const* key = web_key_from_keyboard_event(event))
    {
        info.logical = key->logical;
        info.hid = key->hid;
        if (key->logical != ALIA_KEY_UNKNOWN)
            info.fields_present |= ALIA_KEY_FIELD_LOGICAL;
        if (key->hid != ALIA_HID_UNKNOWN)
            info.fields_present |= ALIA_KEY_FIELD_HID;
    }
    return info;
}

} // namespace

extern "C" {

// Get the key that `event` is about. If Alia has no code for it, none of its
// fields are present.
alia_key_info
alia_web_key_info_from_keyboard_event(EmscriptenKeyboardEvent const* event)
{
    return web_key_info_from_keyboard_event(event);
}

} // extern "C"
