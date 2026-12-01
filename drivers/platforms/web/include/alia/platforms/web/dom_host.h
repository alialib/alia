#ifndef ALIA_PLATFORMS_WEB_DOM_HOST_H
#define ALIA_PLATFORMS_WEB_DOM_HOST_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/api.h>
#include <alia/host/frame.h>
#include <alia/platforms/dom/driver.h>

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
    // CSS selector for the mount container (defaults to "#app")
    char const* root_selector;
    // optional frame callback - When `frame.fn` is NULL, the host runs a
    // standard `alia_ui_system_update` + `alia_ui_render` frame.
    alia_host_frame_handler frame;
    bool continuous;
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

// Measure `root_selector` in CSS pixels and update the surface size of `ui`
// (with `dpi = 96` so that Alia logical pixels map 1:1 to CSS pixels).
void
alia_web_dom_host_sync_surface(
    alia_web_dom_host* host, alia_ui_system* ui, char const* root_selector);

// Apply any pending `alia_dom_op` records from the driver to the live DOM.
void
alia_web_dom_host_flush_ops(alia_web_dom_host* host);

// Request an animation frame if none is currently scheduled.
void
alia_web_dom_host_request_frame(alia_web_dom_host* host);

// Mount on `config->root_selector`, install the platform ops and the DOM
// input/scroll/resize listeners, perform an initial sync, and schedule the
// first frame. If a GPU renderer is attached to the UI system at this point,
// the host takes care of drawing GPU surfaces into their canvases.
void
alia_web_dom_host_run(
    alia_web_dom_host* host, alia_web_dom_host_config const* config);

ALIA_EXTERN_C_END

#endif /* ALIA_PLATFORMS_WEB_DOM_HOST_H */
