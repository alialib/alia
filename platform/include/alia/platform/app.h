#ifndef ALIA_PLATFORM_APP_H
#define ALIA_PLATFORM_APP_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/api.h>
#include <alia/host/host.h>
#include <alia/host/window_state.h>
#include <alia/platform/shell.h>

#include <stdbool.h>
#include <stddef.h>

ALIA_EXTERN_C_BEGIN

// This is the platform's composition of an application: a host, a renderer,
// the shell and the UI system. Link `alia_platform` (CMake selects D3D11 or
// GL).
//
// On the desktop, the app runs in a window whose root surface is a GPU
// surface. On the web, it runs on the DOM host, so its root surface is native
// (the DOM), and GPU surfaces embedded in it are drawn with WebGL. Content
// that has to be on a GPU surface (e.g., because it draws with custom shaders)
// can go on a nested GPU surface (`alia_nested_surface_begin`). An app that
// wants all of its content on a GPU surface can set `shell.gpu_content` in its
// config.

// `alia_app` is an application: a host, a UI system, a renderer and the shell,
// wired together. The platform owns its storage (see `alia_app_create`).
typedef struct alia_app alia_app;

// function that runs one frame of `app`
typedef void (*alia_app_frame_fn)(void* user_data, alia_app* app);

// handler for the frames of an app
typedef struct alia_app_frame_handler
{
    alia_app_frame_fn fn;
    void* user_data;
} alia_app_frame_handler;

// configuration of an app - Only `inner` is required. A config that's zeroed
// otherwise gives a normal app (see `alia_shell_config` for the convention).
typedef struct alia_app_config
{
    // controller for the app's content - By default, the shell wraps the
    // content in a column (see `root_column` in `alia_shell_config`), so
    // content that should fill the surface must grow (`GROW`).
    alia_ui_controller inner;
    // config for the shell - The app resolves the defaults that depend on the
    // host.
    alia_shell_config shell;
    // handler that runs each frame of the app - If `fn` is null, each frame
    // is a call to `alia_app_shell_frame`. An app only needs its own handler
    // to do work around the frame or to replace it.
    alia_app_frame_handler frame;
    bool continuous;
    // whether the shell records the UI's passes (for the pass log overlay)
    bool record_passes;
    // the shell's stock fonts, for every kind of surface that the app can
    // show - They're set up by default. (On the web, the DOM fonts are loaded
    // from the "fonts/" directory next to the page.)
    alia_shell_setting stock_text;
    alia_window_state_handler on_window_state_changed;

    char const* title;
    // initial state of the desktop window - Without a size, the window gets
    // the host's default size. (Fitting a desktop window to its content isn't
    // implemented.) This is ignored on the web. An embedded web app doesn't
    // choose its size: the embedder owns the frame, gives it a width, and
    // decides whether to follow the content height that the app reports. A
    // standalone web page fills the viewport. (Every app reports its content
    // height to the host, and the web host passes it on to the embedder, if
    // there is one, when it changes.)
    alia_window_state window_state;
    alia_host_window_options const* window_options;
    // Web: CSS selector for the element that the UI is mounted in (or null for
    // "#app"). Ignored on desktop.
    char const* root_selector;
} alia_app_config;

// Create an app and run it until it's done. Return 0 on success, or 1 if the
// app couldn't be created. On the desktop, this blocks until the window
// closes and then destroys the app. On the web, the browser owns the loop, so
// this returns once the app is running, and the app lives as long as the
// page does.
//
// This is all that most apps need. An app that has its own setup to do
// between creating the app and running it uses the calls below instead.
int
alia_app_run(alia_app_config const* config);

// Create an app: the shell, the UI system, the platform host, the renderer
// and (unless it's turned off) the stock text. Return NULL on failure. The
// app copies what it needs from `config`, so `config` (and the strings that
// it points to) only has to be valid during this call. The app is owned by
// the caller, who destroys it with `alia_app_destroy`.
alia_app*
alia_app_create(alia_app_config const* config);

// Run the loop of `app`. On the desktop, this blocks until the window closes.
// On the web, the browser owns the loop, so this schedules the first frame
// and returns. `app` must then stay alive for the lifetime of the page, so
// don't destroy it.
void
alia_app_run_loop(alia_app* app);

// Destroy `app` and free its storage. `app` may be NULL.
void
alia_app_destroy(alia_app* app);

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

#if defined(ALIA_PLATFORM_BACKEND_D3D11)
struct alia_d3d11_renderer;
struct alia_d3d11_renderer*
alia_app_d3d11_renderer(alia_app* app);
#elif defined(ALIA_PLATFORM_BACKEND_GL)
struct alia_gl_renderer;
struct alia_gl_renderer*
alia_app_gl_renderer(alia_app* app);
#endif

ALIA_EXTERN_C_END

#endif /* ALIA_PLATFORM_APP_H */
