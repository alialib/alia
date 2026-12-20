#ifndef ALIA_ABI_UI_INPUT_STATE_H
#define ALIA_ABI_UI_INPUT_STATE_H

#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/input/constants.h>

#include <string.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_input_state
{
    // Is the mouse inside the window associated with this UI?
    bool mouse_inside_window;

    // the state of the mouse buttons (one bit per button)
    unsigned mouse_button_state;

    // the raw mouse position inside the window
    alia_vec2f mouse_position;

    // the tick count corresponding to the last press of each mouse button
    alia_nanosecond_count last_mouse_press_time[ALIA_MAX_SUPPORTED_BUTTONS];

    // the element that the pointer is over - This is the raw result of hit
    // testing, so it's set even while another element has the mouse
    // captured. (See `alia_element_is_hovered`.)
    alia_element_id element_under_pointer;

    // the element that has the mouse captured - Note that this isn't
    // necessarily the same as `element_under_pointer`.
    alia_element_id element_with_capture;

    // the element that has the keyboard focus
    alia_element_id element_with_focus;

    // Is the user currently dragging the mouse (with a button pressed)?
    bool dragging;

    // Does the window have focus?
    bool window_has_focus;

    // Is the user currently interacting with the UI via the keyboard? - This
    // is used as a hint to display focus indicators.
    bool keyboard_interaction;

    // If an element is hovered, this is the time at which the hovering
    // started. Note that hovering is only possible if no element has captured
    // the mouse.
    alia_nanosecond_count hover_start_time;

    // the mouse cursor that's currently set for our window
    alia_cursor_t current_cursor;
} alia_input_state;

// Return the input state of a UI that hasn't seen any input yet.
static inline alia_input_state
alia_input_state_default(void)
{
    // Everything starts out zeroed (so the element IDs are none), except that
    // the window has focus and the cursor is the default one.
    alia_input_state state;
    memset(&state, 0, sizeof(state));
    state.window_has_focus = true;
    state.current_cursor = ALIA_CURSOR_DEFAULT;
    return state;
}

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_INPUT_STATE_H
