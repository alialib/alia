#include <alia/platforms/win32/input_glue.h>

#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/input/scroll.h>
#include <alia/impl/events.hpp>
#include <alia/ui/system/object.h>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

namespace {

// Make the `lParam` of a key message for a key with the given scancode.
// `extended` is whether the scancode has a prefix.
LPARAM
key_lparam(unsigned scancode, bool extended)
{
    return LPARAM(1u | scancode << 16 | (extended ? 1u << 24 : 0u));
}

alia_key_info
key_info(WPARAM vk, unsigned scancode, bool extended)
{
    return alia_win32_key_info_from_msg(vk, key_lparam(scancode, extended));
}

} // namespace

TEST_CASE("win32: left and right modifier keys")
{
    struct modifier
    {
        WPARAM vk;
        unsigned scancode;
        bool extended;
        alia_key_code_t logical;
        alia_hid_key_t hid;
    };
    modifier const modifiers[] = {
        {VK_CONTROL, 0x1d, false, ALIA_KEY_LEFT_CONTROL, ALIA_HID_LEFT_CTRL},
        {VK_CONTROL, 0x1d, true, ALIA_KEY_RIGHT_CONTROL, ALIA_HID_RIGHT_CTRL},
        {VK_MENU, 0x38, false, ALIA_KEY_LEFT_ALT, ALIA_HID_LEFT_ALT},
        {VK_MENU, 0x38, true, ALIA_KEY_RIGHT_ALT, ALIA_HID_RIGHT_ALT},
        {VK_SHIFT, 0x2a, false, ALIA_KEY_LEFT_SHIFT, ALIA_HID_LEFT_SHIFT},
        {VK_SHIFT, 0x36, false, ALIA_KEY_RIGHT_SHIFT, ALIA_HID_RIGHT_SHIFT},
    };
    for (modifier const& m : modifiers)
    {
        CAPTURE(m.logical);
        alia_key_info const info = key_info(m.vk, m.scancode, m.extended);
        CHECK(info.logical == m.logical);
        CHECK(info.hid == m.hid);
    }
}

TEST_CASE("win32: other keys with prefixed scancodes")
{
    CHECK(key_info(VK_RETURN, 0x1c, false).logical == ALIA_KEY_ENTER);
    CHECK(key_info(VK_RETURN, 0x1c, true).logical == ALIA_KEY_KP_ENTER);
    CHECK(key_info(VK_DELETE, 0x53, true).logical == ALIA_KEY_DEL);
    CHECK(key_info(VK_DIVIDE, 0x35, true).logical == ALIA_KEY_KP_DIVIDE);
    CHECK(key_info(VK_LEFT, 0x4b, true).logical == ALIA_KEY_LEFT_ARROW);
}

TEST_CASE("win32: wheel directions")
{
    alia::test::ui_system_rig rig({100, 100}, [](alia_ui_context*) {});
    auto delta = [&](short wheel_delta, bool horizontal) {
        alia_win32_enqueue_wheel(rig.ui, 10.f, 20.f, wheel_delta, horizontal);
        return alia::as_scroll_input_event(rig.ui->event_queue.back()).delta;
    };
    float const notch = ALIA_SCROLL_PIXELS_PER_WHEEL_NOTCH;

    // Turning the wheel away from the user scrolls up.
    CHECK(delta(WHEEL_DELTA, false).x == 0.f);
    CHECK(delta(WHEEL_DELTA, false).y == -notch);
    // Tilting it to the right scrolls right.
    CHECK(delta(WHEEL_DELTA, true).x == notch);
    CHECK(delta(WHEEL_DELTA, true).y == 0.f);
    CHECK(delta(-WHEEL_DELTA / 2, true).x == -notch / 2);
}
