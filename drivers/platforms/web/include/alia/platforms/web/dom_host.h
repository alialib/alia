#ifndef ALIA_PLATFORMS_WEB_DOM_HOST_H
#define ALIA_PLATFORMS_WEB_DOM_HOST_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/text.h>
#include <alia/host/colors.h>
#include <alia/host/frame.h>
#include <alia/host/text_size.h>
#include <alia/platforms/dom/driver.h>
#include <alia/platforms/dom/text_engine.h>

#include <stdbool.h>

ALIA_EXTERN_C_BEGIN

// The web DOM host mounts a UI into a DOM element. The root surface is native:
// the DOM driver's nodes are applied to the real DOM, the browser hit-tests
// them, and scroll containers scroll natively. GPU surfaces embedded in the
// UI become `<canvas>` elements, which are drawn by the GPU renderer through
// a single shared WebGL context (see `alia_web_dom_host_init_gpu`).

typedef struct alia_web_dom_host alia_web_dom_host;

typedef struct alia_web_dom_host_config
{
    alia_ui_system* ui;
    alia_dom_driver* driver;
    // text engine that serves text on the DOM surface (optional) - Text
    // nodes are rendered in the fonts that the engine measures their text
    // with (see `alia_dom_text_engine_typeface_font`). Text in typefaces that
    // the engine doesn't serve is rendered in the browser's default
    // sans-serif font. Fonts that come from files (see `alia_dom_font`) are
    // registered with the browser when they're first measured.
    //
    // If a font isn't loaded yet when text in it first appears, the host asks
    // the browser to load it, and when it's ready, the host reports the
    // change through `alia_typeface_changed` (so that text in the typeface is
    // measured again). In the meantime, text in the typeface is displayed
    // according to the font's display policy (see `alia_dom_font_display`).
    // Hidden text still has its space reserved.
    alia_dom_text_engine* text_engine;
    // CSS selector for the mount container (defaults to "#app")
    char const* root_selector;
    // optional frame callback - When `frame.fn` is NULL, the host runs a
    // standard `alia_ui_system_update` + `alia_ui_render` frame.
    alia_host_frame_handler frame;
    bool continuous;
    // optional handler for changes in the preferred colors (see
    // `alia_web_dom_host_colors`)
    alia_host_colors_handler on_colors_changed;
    // optional handler for changes in the preferred text size (see
    // `alia_web_dom_host_text_size`)
    alia_host_text_size_handler on_text_size_changed;
} alia_web_dom_host_config;

alia_web_dom_host*
alia_web_dom_host_create(void);

void
alia_web_dom_host_destroy(alia_web_dom_host* host);

// Create the shared WebGL 2 context that GPU surfaces are drawn with, and
// make it current. Call this before attaching a GPU renderer (e.g., the GL
// renderer) to the UI system, and before `alia_web_dom_host_run`. Return
// false if WebGL 2 isn't available.
bool
alia_web_dom_host_init_gpu(alia_web_dom_host* host);

// Measure `root_selector` and update the surface size and DPI of `ui`. The UI
// is laid out and rendered in device pixels (with `dpi = 96 *
// devicePixelRatio`, times the UI scale), so that GPU surfaces are drawn at
// the display's full resolution. The host converts to and from CSS pixels at
// the DOM boundary.
void
alia_web_dom_host_sync_surface(
    alia_web_dom_host* host, alia_ui_system* ui, char const* root_selector);

// Get a text measurer for the DOM text engine that measures with the
// browser's canvas text API (and thus with the same fonts that text nodes are
// rendered with).
alia_dom_text_measurer
alia_web_text_measurer(void);

// Get the colors that the page prefers. If the page is embedded (e.g., in an
// iframe) and the embedding page has said which scheme to use, that takes
// precedence. Otherwise, the scheme is the browser's `prefers-color-scheme`.
// Only an embedding page gives colors.
//
// The embedding page gives these through the embedding protocol (see
// "Embedding on the web" in docs/design/platform.md). When the host is
// created, it sends the protocol's handshake to the embedding page, and it
// takes the scheme and colors from the environment snapshots that the page
// sends back. Messages from anything other than the embedding page are
// ignored.
alia_host_colors
alia_web_dom_host_colors(alia_web_dom_host* host);

// Get the size of body text that the page prefers, in CSS pixels, or 0 if
// there's no preference. Only an embedding page gives one (as `font_size` in
// its environment snapshots), so a page that isn't embedded has no
// preference.
float
alia_web_dom_host_text_size(alia_web_dom_host* host);

// Set the factor by which the UI is scaled beyond the page's DPI (see
// `alia_host_set_ui_scale`). The default is 1.
void
alia_web_dom_host_set_ui_scale(alia_web_dom_host* host, float scale);

// Set the title of the page (`document.title`) to `title`. Note that this is
// the title of the whole page, so it shows in the browser's tab when the app
// has the page to itself. When the app is embedded in an iframe, the host also
// sends the title to the embedding page (as the embedding protocol's `title`
// message), which may show it with the app's frame.
void
alia_web_dom_host_set_title(alia_web_dom_host* host, char const* title);

// Ask the embedding page (if there is one) for a frame `height` CSS pixels
// tall, through the embedding protocol's `preferred_height` message. The page
// may ignore it (e.g., if the embedder gives the frame a fixed height).
// Repeating the last height sends nothing.
void
alia_web_dom_host_request_height(alia_web_dom_host* host, float height);

// Ask the embedding page for a frame that fits the UI's content, which needs
// `height` surface pixels at the surface's current width (see
// `alia_ui_content_height`). This converts the height to CSS pixels and
// requests it (see `alia_web_dom_host_request_height`).
void
alia_web_dom_host_report_content_height(alia_web_dom_host* host, float height);

// Apply any pending `alia_dom_op` records from the driver to the live DOM.
void
alia_web_dom_host_flush_ops(alia_web_dom_host* host);

// Request an animation frame if none is currently scheduled.
void
alia_web_dom_host_request_frame(alia_web_dom_host* host);

// Mount on `config->root_selector`, install the native ops and the DOM
// input/scroll/resize listeners, perform an initial sync, and schedule the
// first frame. If a GPU renderer is attached to the UI system at this point,
// the host takes care of drawing GPU surfaces into their canvases.
void
alia_web_dom_host_run(
    alia_web_dom_host* host, alia_web_dom_host_config const* config);

ALIA_EXTERN_C_END

#endif /* ALIA_PLATFORMS_WEB_DOM_HOST_H */
