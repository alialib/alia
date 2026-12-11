#ifndef ALIA_ABI_UI_DISPLAY_ELEMENTS_H
#define ALIA_ABI_UI_DISPLAY_ELEMENTS_H

#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/geometry/types.h>

ALIA_EXTERN_C_BEGIN

// This file defines how widgets emit elements (interaction regions) into the
// display list and how the UI system hit-tests them.

typedef struct alia_ui_system alia_ui_system;
typedef struct alia_ui_context alia_ui_context;

// element under a point together with its absolute Z
typedef struct alia_hit_target
{
    alia_element_id id;
    alia_z_index z;
} alia_hit_target;

typedef struct alia_mouse_hit_test_result
{
    alia_hit_target target;
    // element bounds in surface coordinates (for tooltips, overlays, etc.)
    alia_box region;
} alia_mouse_hit_test_result;

typedef struct alia_scroll_input_hit_test_result
{
    alia_hit_target target;
} alia_scroll_input_hit_test_result;

typedef struct alia_touch_gesture_hit_test_result
{
    // frontmost element under the point that accepts pointer interaction
    alia_hit_target pointer;
    // frontmost scroll-view (or similar) that can consume touch pan scrolling
    alia_hit_target scroll;
    // frontmost touch drag handle under the point (e.g. slider track,
    // scrollbar thumb) - When set, touch pan scrolling should not preempt
    // manipulation.
    alia_hit_target touch_drag;
} alia_touch_gesture_hit_test_result;

// Associate a hittable axis-aligned box with `id` in the current geometry
// nesting. `id` must be valid, and `box` is in the current local coordinates.
// This can be called during any pass. It only has an effect during output
// passes (which is when elements are added to the display list). On other
// passes, it's a noop, and inputs are allowed to be invalid.
void
alia_element_box_region(
    alia_ui_context* ctx,
    alia_element_id id,
    alia_box const* box,
    alia_z_index z_plane,
    alia_region_flags_t flags);

// The following functions hit-test a point against the latest display list.
// Points and boxes are in root surface coordinates. If the native layer
// provides its own hit testing, the native layer decides what's under the
// point, and the core only resolves points that land on surfaces it hit-tests
// itself.

bool
alia_ui_hit_test(
    alia_ui_system const* ui,
    float x,
    float y,
    alia_region_flags_t flags,
    alia_hit_target* out_target,
    alia_box* out_surface_box);

void
alia_ui_mouse_hit_test(
    alia_ui_system const* ui,
    float x,
    float y,
    alia_mouse_hit_test_result* out);

void
alia_ui_scroll_input_hit_test(
    alia_ui_system const* ui,
    float x,
    float y,
    alia_scroll_input_hit_test_result* out);

void
alia_ui_touch_gesture_hit_test(
    alia_ui_system const* ui,
    float x,
    float y,
    alia_touch_gesture_hit_test_result* out);

// Look up `id` in the latest display list and dispatch `SCROLL_INTO_VIEW` so
// that scroll containers can bring its region on-screen. Return false if `id`
// isn't in the display list.
bool
alia_ui_scroll_into_view(alia_ui_system* ui, alia_element_id id);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DISPLAY_ELEMENTS_H */
