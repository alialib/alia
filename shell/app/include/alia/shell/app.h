#ifndef ALIA_SHELL_APP_H
#define ALIA_SHELL_APP_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/api.h>
#include <alia/host/frame.h>
#include <alia/host/host.h>
#include <alia/host/window_state.h>
#include <alia/shell/shell.h>

#include <stdbool.h>
#include <stddef.h>

ALIA_EXTERN_C_BEGIN

// Product bootstrap: host + renderer + shell + UI.
// Link `alia_shell_app` (CMake selects D3D11 or GL).
//
// On the desktop, the app runs in a window whose root surface is a GPU
// surface. On the web, it runs on the DOM host, so its root surface is native
// (the DOM), and GPU surfaces embedded in it are drawn with WebGL. Content
// that has to be on a GPU surface (e.g., because it draws with custom shaders)
// can go on a nested GPU surface (`alia_nested_surface_begin`). An app that
// wants all of its content on a GPU surface can set `shell.gpu_content` in its
// config.

enum
{
    ALIA_APP_STORAGE_SIZE = 256
};

typedef struct alia_app
{
    alignas(16) unsigned char bytes[ALIA_APP_STORAGE_SIZE];
} alia_app;

// configuration of an app - Only `inner` is required. A config that's zeroed
// otherwise gives a normal app (see `alia_shell_config` for the convention).
typedef struct alia_app_config
{
    alia_ui_controller inner;
    // config for the shell - The app resolves the defaults that depend on the
    // host.
    alia_shell_config shell;
    // handler that the host calls to run one frame - If `fn` is null, the app
    // calls `alia_app_shell_frame` on itself. An app only needs its own
    // handler to do work around the frame or to replace it.
    alia_host_frame_handler frame;
    bool continuous;
    // whether the shell records the UI's passes (for the pass log overlay)
    bool record_passes;
    // the shell's stock fonts, for every kind of surface that the app can
    // show - They're set up by default. (On the web, the DOM fonts are loaded
    // from the "fonts/" directory next to the page.)
    alia_shell_setting stock_text;
    alia_window_state_handler on_window_state_changed;

    char const* title;
    alia_window_state window_state;
    alia_host_window_options const* window_options;
    // Web: CSS selector for the element that the UI is mounted in (or null for
    // "#app"). Ignored on desktop.
    char const* root_selector;
} alia_app_config;

// Bootstrap the shell, the UI system, the platform host, the renderer and
// (unless it's turned off) the stock text. Returns 0 on success.
int
alia_app_init(alia_app_config const* config, alia_app* app);

// Desktop: blocks until the window closes.
// Web: schedules requestAnimationFrame and returns; keep `app` alive for the
// page lifetime and do not call `alia_app_destroy` afterward.
void
alia_app_run_loop(alia_app_config const* config, alia_app* app);

void
alia_app_destroy(alia_app* app);

// Convenience: init + run_loop. Destroys only on desktop.
int
alia_app_run(alia_app_config const* config, alia_app* app);

alia_ui_system*
alia_app_ui(alia_app* app);

alia_shell*
alia_app_shell(alia_app* app);

// Get the typeface ID for the MSDF engine's font `index` (see
// `alia_shell_msdf_typeface`). This is only valid on GPU surfaces.
alia_typeface_id
alia_app_msdf_typeface(alia_app* app, size_t index);

// Register one of the app's web fonts as a typeface for native (DOM) surfaces
// and return its ID. `font_id` is the font's ID in the app's font manifest,
// and the file is loaded from the "fonts/" directory next to the page (where
// `alia_configure_web_app` puts the web fonts of the app's font assets).
// `family` is the font family name to register it under (as plain text, not
// CSS), and `weight` is the CSS weight of the file. On the desktop, where
// there are no native surfaces, this does nothing and returns
// `ALIA_TYPEFACE_ID_INVALID`.
alia_typeface_id
alia_app_add_web_font(
    alia_app* app, char const* family, char const* font_id, int weight);

// Update and draw/render one frame. This is what the app's frame handler does
// by default. (A custom frame handler should call it.)
void
alia_app_shell_frame(alia_app* app);

// Render the latest display list without updating the UI.
void
alia_app_shell_draw(alia_app* app);

#if defined(ALIA_SHELL_BACKEND_D3D11)
struct alia_d3d11_renderer;
struct alia_d3d11_renderer*
alia_app_d3d11_renderer(alia_app* app);
#elif defined(ALIA_SHELL_BACKEND_GL)
struct alia_gl_renderer;
struct alia_gl_renderer*
alia_app_gl_renderer(alia_app* app);
#endif

ALIA_EXTERN_C_END

#endif /* ALIA_SHELL_APP_H */
