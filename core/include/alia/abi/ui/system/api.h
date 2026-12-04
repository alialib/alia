#ifndef ALIA_ABI_UI_SYSTEM_API_H
#define ALIA_ABI_UI_SYSTEM_API_H

#include <alia/abi/base/geometry.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/styling/environment.h>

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
// bytes aligned to `alia_ui_system_object_spec().align`.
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

// Record that `ui`'s metrics inputs have changed.
// The next pass will see a new paint ID.
void
alia_ui_metrics_changed(alia_ui_system* ui);

// Record that `ui`'s paint inputs have changed.
// The next pass will see a new paint ID.
void
alia_ui_paint_changed(alia_ui_system* ui);

// Get the style environment of `ui` (its palette, style variables and seeds).
// TODO: Not this!
// It can be modified directly, but after changing it, call
// `alia_ui_paint_changed` so that the next pass sees the change. Note that the
// environment is owned by `ui` and lives as long as it does.
alia_style_environment*
alia_ui_style_environment(alia_ui_system* ui);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_SYSTEM_API_H */
