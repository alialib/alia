#ifndef ALIA_ABI_UI_SYSTEM_API_H
#define ALIA_ABI_UI_SYSTEM_API_H

#include <alia/abi/base/geometry.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/old_styling/environment.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_ui_system alia_ui_system;

typedef void (*alia_ui_controller_fn)(void* user_data, alia_ui_context* ctx);

typedef struct alia_ui_controller
{
    alia_ui_controller_fn fn;
    void* user_data;
} alia_ui_controller;

// size and alignment for placement-new / malloc storage of `alia_ui_system`
alia_struct_spec
alia_ui_system_object_spec(void);

// `controller.fn` must be non-null. `controller.user_data` may be null.
// `object_storage` must point to at least `alia_ui_system_object_spec().size`
// bytes aligned to `alia_ui_system_object_spec().align`. The system starts
// with the default palette in dark mode (see `alia_palette_complete`).
alia_ui_system*
alia_ui_system_init(
    void* object_storage,
    alia_ui_controller controller,
    alia_vec2i surface_size,
    alia_memory_ops memory_ops);

// Release resources owned by `ui` and end its lifetime. The caller frees
// the storage. Destroy an attached renderer before this.
void
alia_ui_system_destroy(alia_ui_system* ui);

// Detects changes in UI contents, updates layout, and processes input routing.
void
alia_ui_system_update(alia_ui_system* ui);

void
alia_ui_surface_set_size(alia_ui_system* ui, alia_vec2i new_size);

alia_vec2i
alia_ui_surface_get_size(alia_ui_system* ui);

void
alia_ui_surface_set_dpi(alia_ui_system* ui, float dpi);

float
alia_ui_surface_get_dpi(alia_ui_system* ui);

// Get the natural height of the UI's content (in surface pixels) at the
// surface's current width, as of the last layout. This is what a host needs
// to fit its surface to the content. (Content that can shrink or scroll
// doesn't have to get all of it.)
float
alia_ui_content_height(alia_ui_system* ui);

// Set the (DPI-independent) UI magnification factor.
void
alia_ui_set_magnification(alia_ui_system* ui, float magnification);

// Return the UI magnification factor.
float
alia_ui_get_magnification(alia_ui_system* ui);

// Set the capacity (in entries) of the substrate deactivation log of `ui`. The
// display lists that `ui` builds report deactivated blocks from this log, so a
// larger capacity lets them report more deactivations between builds. A
// capacity of 0 disables the log. (See the deactivation log in
// `alia/abi/kernel/substrate.h`.)
void
alia_ui_set_deactivation_log_capacity(alia_ui_system* ui, uint32_t capacity);

// Clear the caches held in the substrate of `ui`, so that they release what
// they hold (e.g., text blocks that belong to a text engine). Component state
// is kept, and caches are rebuilt as the tree is traversed again. Call this
// (between passes) before destroying anything that substrate caches might
// refer to, such as a text engine, while `ui` is still alive.
void
alia_ui_clear_caches(alia_ui_system* ui);

// Get the kernel of `ui`, which owns its substrate and instance IDs. Note that
// the kernel is owned by `ui` and lives as long as it does.
alia_kernel*
alia_ui_kernel(alia_ui_system* ui);

// Get the style environment of `ui` (its palette, style variables and seeds).
// Change it through `alia_ui_set_palette` and `alia_ui_set_style_var`. Note
// that the environment is owned by `ui` and lives as long as it does.
alia_style_environment const*
alia_ui_style_environment(alia_ui_system const* ui);

// Set the root palette of `ui` to a copy of `palette`. If this changes it, the
// root palette gets a new serial number, the next pass sees a new paint ID,
// and `ui` is marked dirty (so that it's refreshed before the next input event
// or draw). This must not be called during a pass. (Changes from inside the UI
// belong in actions or other effects.)
void
alia_ui_set_palette(alia_ui_system* ui, alia_palette const* palette);

// Set style var `index` of `ui` to `value` in both lightness modes. If this
// changes it, the next pass sees a new paint ID, and `ui` is marked dirty.
// This must not be called during a pass.
void
alia_ui_set_style_var(alia_ui_system* ui, uint8_t index, float value);

// Set style var `index` of `ui` to `value` for palettes in the lightness mode
// `mode` only. Otherwise, this is the same as `alia_ui_set_style_var`.
void
alia_ui_set_style_var_for_mode(
    alia_ui_system* ui,
    alia_ui_lightness_mode mode,
    uint8_t index,
    float value);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_SYSTEM_API_H */
