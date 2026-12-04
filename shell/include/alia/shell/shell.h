#ifndef ALIA_SHELL_SHELL_H
#define ALIA_SHELL_SHELL_H

#include <alia/abi/base/geometry/edge_offsets.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/surface.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/text.h>

#include <stdbool.h>
#include <stddef.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_shell alia_shell;

typedef struct alia_shell_config
{
    // palette foundation underlay drawn before the app controller
    bool draw_foundation_underlay;
    // insets around the application controller via layout edge offsets
    alia_edge_offsets surface_padding;
    // Ctrl+/-/0 UI magnification shortcuts
    bool enable_keyboard_zoom;
    // smooth animation when magnification changes via keyboard zoom
    bool enable_smooth_zoom;
    // whether the app's content goes on a GPU surface that fills the root -
    // If the root surface is native (e.g., on the web DOM host), the shell
    // wraps the content in a GPU surface. Otherwise, the content is already
    // on a GPU surface, and this has no effect.
    bool gpu_content;
} alia_shell_config;

// Return a shell config with no underlay, no padding, zoom chrome on, and the
// content on the root surface.
static inline alia_shell_config
alia_shell_config_defaults(void)
{
    alia_shell_config config;
    config.draw_foundation_underlay = false;
    config.surface_padding = alia_edge_offsets_make_uniform(0.f);
    config.enable_keyboard_zoom = true;
    config.enable_smooth_zoom = true;
    config.gpu_content = false;
    return config;
}

alia_shell*
alia_shell_create(void);

void
alia_shell_destroy(alia_shell* shell);

// Configure the inner controller and shell wrapper behavior.
void
alia_shell_set_controller(
    alia_shell* shell, alia_ui_controller inner, alia_shell_config config);

// Pass to `alia_ui_system_init` as the controller.
alia_ui_controller
alia_shell_ui_controller(alia_shell* shell);

// STOCK TYPEFACES
//
// The shell provides a stock typeface for each of a few roles. Since each kind
// of surface is generally served by a different text engine, it holds a
// separate set of typefaces for each kind of surface, and content should pick
// the typeface for the kind of surface that it's on (see
// `alia_shell_current_typeface`).

// roles of the shell's stock typefaces
typedef uint32_t alia_shell_typeface_role;
enum
{
    ALIA_SHELL_TYPEFACE_SANS = 0,
    ALIA_SHELL_TYPEFACE_SANS_BOLD,
    ALIA_SHELL_TYPEFACE_MONO,
    ALIA_SHELL_TYPEFACE_ICONS,
    ALIA_SHELL_TYPEFACE_ROLE_COUNT
};

// Set the stock typefaces for surfaces of `kind`. `typefaces` has one entry
// per role (`ALIA_TYPEFACE_ID_INVALID` for a role that has no typeface). This
// also makes the sans typeface (at the stock size) the default font for
// `kind`.
void
alia_shell_set_typefaces(
    alia_shell* shell,
    alia_ui_system* ui,
    alia_surface_kind kind,
    alia_typeface_id const* typefaces);

// Get the stock typeface for `role` on surfaces of `kind`. Return
// `ALIA_TYPEFACE_ID_INVALID` if there isn't one.
alia_typeface_id
alia_shell_typeface(
    alia_shell const* shell,
    alia_surface_kind kind,
    alia_shell_typeface_role role);

// Get the stock typeface for `role` on the kind of surface that `ctx` is
// currently emitting content to.
alia_typeface_id
alia_shell_current_typeface(
    alia_shell const* shell,
    alia_ui_context* ctx,
    alia_shell_typeface_role role);

// MSDF TEXT
//
// On GPU surfaces, the shell serves text through an MSDF text engine.

// Decompress the atlas, upload it via the GPU renderer's `upload_msdf_atlas`,
// and create an MSDF text engine for `font_descriptions`, registering each of
// its fonts as a typeface (see `alia_shell_msdf_typeface`). This requires a
// GPU renderer to be installed on `ui`. Note that this doesn't assign any
// stock typefaces (see `alia_shell_set_typefaces`).
bool
alia_shell_setup_msdf_text(
    alia_shell* shell,
    alia_ui_system* ui,
    alia_msdf_atlas_rle const* atlas_rle,
    alia_msdf_font_description const* font_descriptions,
    size_t font_count);

// Get the MSDF text engine, if MSDF text has been set up.
alia_msdf_text_engine*
alia_shell_msdf_text_engine(alia_shell* shell);

// Get the number of typefaces registered for the MSDF engine's fonts.
size_t
alia_shell_msdf_typeface_count(alia_shell* shell);

// Get the typeface ID for the MSDF engine's font `index` (in the order of the
// font descriptions that were passed to `alia_shell_setup_msdf_text`).
alia_typeface_id
alia_shell_msdf_typeface(alia_shell* shell, size_t index);

// Release the shell's text resources for all kinds of surfaces. This clears
// the stock typefaces, the default fonts and any standard icons that use them,
// and destroys the MSDF engine.
void
alia_shell_teardown_text(alia_shell* shell, alia_ui_system* ui);

// Update the UI and render it.
void
alia_shell_frame(alia_ui_system* ui);

// Render the latest display list without updating the UI. (This is safe at any
// time, e.g., in response to an expose event.)
void
alia_shell_draw(alia_ui_system* ui);

// Layout refresh before entering the main loop.
void
alia_shell_initial_refresh(alia_ui_system* ui);

ALIA_EXTERN_C_END

#endif /* ALIA_SHELL_SHELL_H */
