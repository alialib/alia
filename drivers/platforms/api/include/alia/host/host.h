#ifndef ALIA_HOST_HOST_H
#define ALIA_HOST_HOST_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/api.h>
#include <alia/host/colors.h>
#include <alia/host/frame.h>
#include <alia/host/text_size.h>
#include <alia/host/window_state.h>

#include <stdbool.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_host alia_host;

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
typedef struct alia_win32_host alia_win32_host;
#endif
#if defined(__EMSCRIPTEN__)
typedef struct alia_dom_text_engine alia_dom_text_engine;
#endif

// Product hosts: Win32+DXGI on Windows, and the web DOM host on Emscripten.
// On the web, the root surface is native (the DOM), and GPU surfaces embedded
// in it are drawn through a shared WebGL 2 context.
// GLFW is not a product host. For embedding, see alia_glfw (input/surface glue)
// and the glfw_gl_embed lab (in the `alia-labs` repo).

typedef struct alia_host_window_options
{
    bool resizable;
    // When false, the continuous run loop paces frames to the monitor refresh
    // rate instead of using vsync.
    bool vsync;
} alia_host_window_options;

typedef struct alia_host_open_config
{
    // the UI that the host serves
    alia_ui_system* ui;
    // Desktop: window title. Web: page title (`document.title`), which only
    // shows when the app has the page to itself. On the web, a null title
    // leaves the page's own title alone.
    char const* title;
    // Desktop: initial/restored window state. Without a size, the window gets
    // the host's default size. (Fitting a desktop window to its content isn't
    // implemented.) Web: ignored. An embedded app doesn't choose its size: the
    // embedder owns the frame, gives it a width, and decides whether to
    // follow the content height that the app reports (see
    // `alia_host_report_content_height`). A standalone page fills the
    // viewport.
    alia_window_state window_state;
    // Desktop: optional window hints. Ignored on web.
    alia_host_window_options const* window_options;
    // Web: CSS selector for the element that the UI is mounted in (or null
    // for "#app"). Ignored on desktop.
    char const* root_selector;
} alia_host_open_config;

typedef struct alia_host_run_config
{
    alia_ui_system* ui;
    alia_host_frame_handler frame;
    // When false, the loop waits until input, a due timer, or dirty UI.
    // When true, polls every iteration (for continuous animation).
    bool continuous;
    // Desktop: window state persistence callback. Ignored on web.
    alia_window_state_handler on_window_state_changed;
    // optional handler for changes in the preferred colors (see
    // `alia_host_color_preference`)
    alia_host_colors_handler on_colors_changed;
    // optional handler for changes in the preferred text size (see
    // `alia_host_text_size_preference`)
    alia_host_text_size_handler on_text_size_changed;
} alia_host_run_config;

alia_host*
alia_host_create(void);

void
alia_host_destroy(alia_host* host);

// Open the platform surface. Returns false on failure.
bool
alia_host_open(alia_host* host, alia_host_open_config const* config);

// Determine whether the host can draw GPU surfaces. (On the web, this is false
// if WebGL 2 isn't available.)
bool
alia_host_has_gpu(alia_host* host);

// Get the colors that the host prefers. Web: the embedding page's colors and
// scheme if it has given them, and the browser's `prefers-color-scheme`
// otherwise (see `alia_web_dom_host_colors`). Desktop: no preference for now.
alia_host_colors
alia_host_color_preference(alia_host* host);

// Get the size of body text that the host prefers, in pixels at 96 DPI, or 0
// if it has no preference. Web: the embedding page's text size if it has given
// one (see `alia_web_dom_host_text_size`). Desktop: always 0 for now.
float
alia_host_text_size_preference(alia_host* host);

// Set the factor by which the UI is scaled beyond the surface's own DPI. The
// host multiplies it into the DPI that it gives the UI (e.g., a scale of 1.2
// on a 96-DPI display gives the UI a DPI of 115.2), so everything (text,
// spacing and widgets) scales together. It's separate from the UI's
// magnification, which belongs to the user's zoom. The default is 1. This
// takes effect at the next surface sync (see `alia_host_sync_surface`).
void
alia_host_set_ui_scale(alia_host* host, float scale);

// Update the UI surface size and DPI from the host surface.
void
alia_host_sync_surface(alia_host* host, alia_ui_system* ui);

// Tell the host how tall the UI's content is (in surface pixels) at the
// surface's current width (see `alia_ui_content_height`), so that it can fit
// the surface to the content. Web: The host passes the height on to the
// embedding page (if there is one), which may size the app's frame to it.
// Desktop: ignored for now.
void
alia_host_report_content_height(alia_host* host, float height);

// Install callbacks (if not already) and enter the host loop.
// Desktop: blocks until the window closes.
// Web: schedules requestAnimationFrame and returns immediately. Callers must
// keep UI/host storage alive (e.g. static or heap) and must not destroy it.
void
alia_host_run(alia_host* host, alia_host_run_config const* config);

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
alia_win32_host*
alia_host_as_win32(alia_host* host);
#endif

#if defined(__EMSCRIPTEN__)
// Get the text engine that serves the host's DOM (native) surfaces. It
// measures text with the browser, and the host owns it.
alia_dom_text_engine*
alia_host_dom_text_engine(alia_host* host);
#endif

ALIA_EXTERN_C_END

#endif /* ALIA_HOST_HOST_H */
