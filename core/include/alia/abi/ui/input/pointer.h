#ifndef ALIA_ABI_UI_INPUT_POINTER_H
#define ALIA_ABI_UI_INPUT_POINTER_H

#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/kernel/timing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/events.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/input/state.h>

ALIA_EXTERN_C_BEGIN

// Get the pointer position in the current frame of reference.
alia_vec2f
alia_input_pointer_position(alia_ui_context* ctx);

static inline bool
alia_input_pointer_in_surface(alia_ui_context* ctx)
{
    return alia_ctx_input(ctx)->mouse_inside_window;
}

bool
alia_input_pointer_in_box(alia_ui_context* ctx, alia_box const* box);

static inline bool
alia_input_button_is_down(alia_ui_context* ctx, alia_button_t button)
{
    return (alia_ctx_input(ctx)->mouse_button_state
            & (1u << (unsigned) button))
        != 0;
}

static inline alia_nanosecond_count
alia_input_click_start_time(alia_ui_context* ctx, alia_button_t button)
{
    return alia_ctx_input(ctx)->last_mouse_press_time[(unsigned) button];
}

static inline alia_nanosecond_count
alia_input_click_duration(alia_ui_context* ctx, alia_button_t button)
{
    return alia_timing_tick_count(alia_ctx_kernel(ctx))
         - alia_input_click_start_time(ctx, button);
}

// Detect if the element with the given ID is under the pointer, regardless of
// whether another element has captured the mouse.
static inline bool
alia_element_is_under_pointer(alia_ui_context* ctx, alia_element_id id)
{
    return alia_element_id_equal(
        alia_ctx_input(ctx)->element_under_pointer, id);
}

static inline bool
alia_no_element_has_capture(alia_ui_context* ctx)
{
    return !alia_element_id_is_valid(
        alia_ctx_input(ctx)->element_with_capture);
}

// Detect if an element has captured the mouse. - Capture is implicitly
// acquired when a mouse button is pressed down while the mouse is over an
// element, and it stays acquired as long as the mouse button is held down.
static inline bool
alia_element_has_capture(alia_ui_context* ctx, alia_element_id id)
{
    return alia_element_id_equal(
        alia_ctx_input(ctx)->element_with_capture, id);
}

// Detect if the element with the given ID is hovered. An element is hovered
// when it's under the pointer and no other element has captured the mouse.
// (While a slider is being dragged, for example, passing over other elements
// doesn't hover them.)
static inline bool
alia_element_is_hovered(alia_ui_context* ctx, alia_element_id id)
{
    return alia_element_is_under_pointer(ctx, id)
        && (alia_no_element_has_capture(ctx)
            || alia_element_has_capture(ctx, id));
}

bool
alia_element_detect_mouse_press(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

bool
alia_element_detect_mouse_release(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

bool
alia_element_detect_mouse_motion(alia_ui_context* ctx, alia_element_id id);

bool
alia_element_detect_double_click(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

bool
alia_element_detect_click(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

bool
alia_element_is_click_possible(alia_ui_context* ctx, alia_element_id id);

bool
alia_element_is_click_in_progress(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

bool
alia_element_detect_drag(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

bool
alia_element_detect_press_or_drag(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

alia_vec2f
alia_element_get_mouse_motion_delta(alia_ui_context* ctx, alia_element_id id);

bool
alia_element_is_drag_in_progress(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

bool
alia_element_detect_drag_release(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

bool
alia_element_detect_stationary_click(
    alia_ui_context* ctx, alia_element_id id, alia_button_t button);

bool
alia_element_detect_mouse_gain(alia_ui_context* ctx, alia_element_id id);

bool
alia_element_detect_mouse_loss(alia_ui_context* ctx, alia_element_id id);

bool
alia_element_detect_scroll(
    alia_ui_context* ctx, alia_element_id id, alia_vec2f* out_delta);

// Determine if the active output pass is asking for a cursor for `id`.
static inline bool
alia_element_is_cursor_target(alia_ui_context* ctx, alia_element_id id)
{
    alia_output_context const* output = alia_ctx_output(ctx);
    if (!output)
        return false;
    return alia_element_id_equal(output->cursor_target, id);
}

// Return the reason that the current cursor target was chosen. Return NONE
// when there is no target (including outside of drawing passes).
static inline alia_cursor_reason_t
alia_element_cursor_reason(alia_ui_context* ctx)
{
    alia_output_context const* output = alia_ctx_output(ctx);
    if (!output)
        return ALIA_CURSOR_REASON_NONE;
    return output->cursor_reason;
}

// Set the output pass's cursor when `id` is the cursor target. Later calls
// win, so wrappers can override after invoking a child.
static inline void
alia_element_set_cursor(
    alia_ui_context* ctx, alia_element_id id, alia_cursor_t cursor)
{
    alia_output_context* output = alia_ctx_output(ctx);
    if (!output)
        return;
    if (!alia_element_id_equal(output->cursor_target, id))
        return;
    output->cursor = cursor;
}

ALIA_EXTERN_C_END

#endif // ALIA_UI_INPUT_POINTER_H
