#ifndef ALIA_PLATFORM_SHELL_H
#define ALIA_PLATFORM_SHELL_H

#include <alia/abi/base/geometry/edge_offsets.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/surface.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/pass_log.h>
#include <alia/abi/ui/text.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_shell alia_shell;

// setting for something that the shell does by default - The default can
// depend on the host, so the zero value selects it.
typedef uint32_t alia_shell_setting;
enum
{
    ALIA_SHELL_DEFAULT = 0,
    ALIA_SHELL_ON,
    ALIA_SHELL_OFF
};

// handling of the UI magnification shortcuts (Ctrl+plus, Ctrl+minus and
// Ctrl+0)
typedef uint32_t alia_shell_zoom;
enum
{
    // the default for the host - This is currently `ALIA_SHELL_ZOOM_SMOOTH`
    // on every host.
    ALIA_SHELL_ZOOM_DEFAULT = 0,
    // no handling of the shortcuts
    ALIA_SHELL_ZOOM_OFF,
    // immediate changes in magnification
    ALIA_SHELL_ZOOM_INSTANT,
    // animated changes in magnification
    ALIA_SHELL_ZOOM_SMOOTH
};

// configuration of the shell - A zeroed config gives the shell's normal
// behavior. What the shell does by default is controlled by settings whose
// zero value selects the default, and the extras are flags that are off when
// they're zero.
typedef struct alia_shell_config
{
    // palette foundation underlay drawn before the app controller - It's
    // drawn by default.
    alia_shell_setting underlay;
    // insets around the application controller via layout edge offsets
    alia_edge_offsets surface_padding;
    // handling of the UI magnification shortcuts
    alia_shell_zoom zoom;
    // whether the shell wraps the app's content in a root column - It's on by
    // default. The column lets the content have several top-level nodes, each
    // with its natural height, so content that should fill the surface must
    // grow (`GROW`). When it's off, the content is laid out directly in the
    // root (inside any `surface_padding`), and the core only gives a single
    // root node the whole surface.
    alia_shell_setting root_column;
    // whether the app's content goes on a GPU surface that fills the root -
    // If the root surface is native (e.g., on the web DOM host), the shell
    // wraps the content in a GPU surface. Otherwise, the content is already
    // on a GPU surface, and this has no effect.
    bool gpu_content;
    // whether the pass log overlay is visible at the start - F8 toggles it.
    // It's only available while the shell is recording passes (see
    // `alia_shell_record_passes`).
    bool show_pass_overlay;
    // frame time budget, in microseconds - The pass log overlay marks frames
    // that take longer than this as failures. 0 selects the default, which is
    // one 60 Hz frame (16667 us).
    uint32_t frame_budget_us;
    // outlier ratio - The pass log overlay marks frames that take longer than
    // this multiple of the median frame time (over the last few seconds) as
    // outliers. 0 selects the default, which is 4.
    float outlier_ratio;
} alia_shell_config;

alia_shell*
alia_shell_create(void);

void
alia_shell_destroy(alia_shell* shell);

// Configure the inner controller and shell wrapper behavior. Any setting in
// `config` that's left at its default is resolved here, without regard to the
// host. (A caller that knows the host can resolve them first.) Note that by
// default, the shell wraps the content of `inner` in a column (see
// `root_column`), so content that should fill the surface must grow (`GROW`).
void
alia_shell_set_controller(
    alia_shell* shell, alia_ui_controller inner, alia_shell_config config);

// Pass to `alia_ui_system_init` as the controller.
alia_ui_controller
alia_shell_ui_controller(alia_shell* shell);

// PASS LOG
//
// The shell can record the passes that the UI system runs in a pass log of its
// own, which it shows in an overlay (see `show_pass_overlay` in
// `alia_shell_config`).

// Start recording the passes of `ui` in the shell's pass log, which takes its
// storage from the memory system of `ui`. This installs the log as the pass
// sink of `ui`. `ui` must outlive the shell.
void
alia_shell_record_passes(alia_shell* shell, alia_ui_system* ui);

// Get the shell's pass log, or NULL if the shell isn't recording passes.
alia_pass_log const*
alia_shell_pass_log(alia_shell const* shell);

// STOCK TYPEFACES
//
// The shell provides a stock typeface for each of a few roles. Since each kind
// of surface is generally served by a different text engine, it holds a
// separate set of typefaces for each kind of surface, and content should pick
// the typeface for the kind of surface that it's on (see
// `alia_shell_current_typeface`).
//
// Roles are named for what they're used for, rather than what the typefaces
// look like. A set of fonts doesn't have to fill all of them. A role that has
// no typeface of its own uses the one from another role instead (as described
// below).

// roles of the shell's stock typefaces
typedef uint32_t alia_shell_typeface_role;
enum
{
    // text in general - This is the default font.
    ALIA_SHELL_TYPEFACE_TEXT = 0,
    // text that stands out from the text around it (e.g., in bold) - This
    // falls back to TEXT.
    ALIA_SHELL_TYPEFACE_STRONG,
    // headings and titles - This falls back to STRONG.
    ALIA_SHELL_TYPEFACE_HEADING,
    // code and other text whose characters should line up - This falls back to
    // TEXT.
    ALIA_SHELL_TYPEFACE_MONO,
    // icons - There's no fallback for this, since text is meaningless in place
    // of icons.
    ALIA_SHELL_TYPEFACE_ICONS,
    ALIA_SHELL_TYPEFACE_ROLE_COUNT
};

// Get the size of the stock default font, in pixels at 96 DPI.
float
alia_shell_stock_font_size(void);

// Set the stock typefaces for surfaces of `kind`. `typefaces` has one entry
// per role (`ALIA_TYPEFACE_ID_INVALID` for a role that has no typeface of its
// own). This also makes the TEXT typeface (at the stock size) the default font
// for `kind`. The typefaces must be cleared (by setting them all to
// `ALIA_TYPEFACE_ID_INVALID`) before the engine that serves them goes away.
void
alia_shell_set_typefaces(
    alia_shell* shell,
    alia_ui_system* ui,
    alia_surface_kind kind,
    alia_typeface_id const* typefaces);

// Get the stock typeface for `role` on surfaces of `kind`. If the role doesn't
// have one of its own, this is its fallback. Return `ALIA_TYPEFACE_ID_INVALID`
// if there isn't one of those either.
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

// Update `ui` (which `shell` controls) and render it.
void
alia_shell_frame(alia_shell* shell, alia_ui_system* ui);

// Render the latest display list without updating the UI. (This is safe at any
// time, e.g., in response to an expose event.)
void
alia_shell_draw(alia_ui_system* ui);

// Layout refresh before entering the main loop.
void
alia_shell_initial_refresh(alia_ui_system* ui);

ALIA_EXTERN_C_END

#endif /* ALIA_PLATFORM_SHELL_H */
