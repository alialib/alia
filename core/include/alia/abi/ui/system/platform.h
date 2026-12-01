#ifndef ALIA_ABI_UI_SYSTEM_PLATFORM_H
#define ALIA_ABI_UI_SYSTEM_PLATFORM_H

#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/input/constants.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_ui_system alia_ui_system;

// kind of a platform hit test result (ALIA_PLATFORM_HIT_*)
typedef uint8_t alia_platform_hit_kind;

enum
{
    // The point isn't over anything interactive.
    ALIA_PLATFORM_HIT_NONE = 0,
    // The point is over an element on a surface that the platform hit-tests.
    ALIA_PLATFORM_HIT_ELEMENT = 1,
    // The point is over a surface that the core hit-tests (e.g., a GPU
    // surface embedded in a native one). The core resolves the element.
    ALIA_PLATFORM_HIT_SURFACE = 2,
};

// result of a platform hit test
typedef struct alia_platform_hit
{
    alia_platform_hit_kind kind;
    // element under the point (for ALIA_PLATFORM_HIT_ELEMENT)
    alia_element_id element;
    // identity of the surface under the point (for ALIA_PLATFORM_HIT_SURFACE)
    alia_instance_id surface;
    // the point in the coordinates of `surface` (for
    // ALIA_PLATFORM_HIT_SURFACE)
    alia_vec2f surface_point;
} alia_platform_hit;

// `alia_platform_ops` is the interface between the UI system and the host
// platform. It describes the surfaces that the platform provides, and it lets
// the platform take over interaction and native widgets on those surfaces.
// Null callbacks are treated as no-ops (or as "not provided").
typedef struct alia_platform_ops
{
    // kind of the root surface
    alia_surface_kind root_surface_kind;

    // capabilities of the platform's native surfaces
    alia_surface_caps_t native_surface_caps;

    // contents that a display list must include for the platform to sync
    // with it - The core only calls `sync` with display lists
    // that include all of these. Zero means that the platform can sync with
    // any display list (including one with only elements).
    alia_output_flags_t sync_flags;

    // Synchronize the platform with `list`, which was just built. Platforms
    // that hit-test natively use this to bring their interactive elements up
    // to date. After this returns, `hit_test` must reflect `list`.
    void (*sync)(void* user, alia_display_list const* list);

    // Hit-test `point` (in root surface coordinates). When this is NULL, the
    // core hit-tests the display list itself.
    void (*hit_test)(void* user, alia_vec2f point, alia_platform_hit* out);

    // Query the reserved scrollbar thickness along `axis` (0 = horizontal
    // scrollbar height, 1 = vertical scrollbar width) for native scroll
    // containers. When this is NULL, 0 is used (overlay scrollbars).
    float (*get_scrollbar_gutter)(void* user, unsigned axis);

    // Query the current scroll offset of the native scroll container `id`.
    alia_vec2f (*get_scroll_offset)(void* user, alia_element_id id);

    // Request that the native scroll container `id` scroll to `offset` (e.g.,
    // in response to `alia_ui_scroll_into_view`).
    void (*set_scroll_offset)(
        void* user, alia_element_id id, alia_vec2f offset);

    // Set the mouse cursor.
    void (*set_cursor)(void* user, alia_cursor_t cursor);

    // Toggle fullscreen mode for the window that hosts the UI.
    void (*toggle_fullscreen)(void* user);

    void* user;
} alia_platform_ops;

// Get the default platform ops: a GPU root surface and no native services.
alia_platform_ops
alia_platform_ops_default(void);

// Install `ops` on `ui`. Passing NULL restores the defaults.
void
alia_ui_system_set_platform_ops(
    alia_ui_system* ui, alia_platform_ops const* ops);

// Get the platform ops that are installed on `ui`.
alia_platform_ops const*
alia_ui_system_get_platform_ops(alia_ui_system const* ui);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_SYSTEM_PLATFORM_H */
