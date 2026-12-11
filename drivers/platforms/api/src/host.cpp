#include <alia/host/host.h>

#include <alia/abi/prelude.h>

#ifndef __EMSCRIPTEN__
#if defined(_WIN32)
#include <alia/platforms/win32/host.h>
#endif
#else
#include <alia/abi/base/object.h>
#include <alia/platforms/dom/driver.h>
#include <alia/platforms/dom/text_engine.h>
#include <alia/platforms/web/dom_host.h>
#endif

#include <new>

struct alia_host
{
#ifndef __EMSCRIPTEN__
#if defined(_WIN32)
    alia_win32_host* win32 = nullptr;
#endif
#else
    alia_web_dom_host* dom = nullptr;
    void* driver_storage = nullptr;
    alia_dom_driver* driver = nullptr;
    // text engine for DOM surfaces
    alia_dom_text_engine* text_engine = nullptr;
    // CSS selector for the mount element (or null for the default)
    char const* root_selector = nullptr;
    // whether the shared WebGL 2 context for GPU surfaces exists
    bool gpu = false;
#endif
};

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
namespace {

bool
host_open_win32(alia_host* host, alia_host_open_config const* config)
{
    host->win32 = alia_win32_host_create();
    if (!host->win32)
        return false;

    alia_win32_host_open_config open{};
    open.title = config->title ? config->title : "Alia";
    open.window_state = config->window_state;
    open.resizable = true;
    open.vsync = true;
    if (config->window_options)
    {
        open.resizable = config->window_options->resizable;
        open.vsync = config->window_options->vsync;
    }

    if (!alia_win32_host_open(host->win32, &open))
    {
        alia_win32_host_destroy(host->win32);
        host->win32 = nullptr;
        return false;
    }
    return true;
}

} // namespace
#endif

extern "C" {

alia_host*
alia_host_create(void)
{
    return new (std::nothrow) alia_host{};
}

void
alia_host_destroy(alia_host* host)
{
    if (!host)
        return;

#ifndef __EMSCRIPTEN__
#if defined(_WIN32)
    if (host->win32)
    {
        alia_win32_host_destroy(host->win32);
        host->win32 = nullptr;
    }
#endif
#else
    if (host->dom)
    {
        alia_web_dom_host_destroy(host->dom);
        host->dom = nullptr;
    }
    if (host->driver)
    {
        alia_dom_driver_destroy(host->driver);
        host->driver = nullptr;
    }
    if (host->driver_storage)
    {
        alia_object_free(host->driver_storage);
        host->driver_storage = nullptr;
    }
    if (host->text_engine)
    {
        alia_dom_text_engine_destroy(host->text_engine);
        host->text_engine = nullptr;
    }
#endif

    delete host;
}

bool
alia_host_open(alia_host* host, alia_host_open_config const* config)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(config);

#ifndef __EMSCRIPTEN__
#if defined(_WIN32)
    return host_open_win32(host, config);
#else
    (void) host;
    (void) config;
    return false;
#endif
#else
    ALIA_ASSERT(config->ui);
    host->root_selector = config->root_selector;

    host->dom = alia_web_dom_host_create();
    if (!host->dom)
        return false;

    // Without a title, the page keeps its own.
    if (config->title)
        alia_web_dom_host_set_title(host->dom, config->title);

    // The window state is ignored here. The embedder (if there is one) owns
    // the app's frame, and the app reports its content's height as it goes
    // (see `alia_host_report_content_height`).

    // The driver is attached right away (rather than when the host runs) so
    // that the UI knows that its root surface is native before its first
    // refresh.
    host->driver_storage = alia_object_alloc(alia_dom_driver_object_spec());
    if (!host->driver_storage)
        return false;
    host->driver = alia_dom_driver_init(host->driver_storage);
    alia_dom_driver_attach(host->driver, config->ui);

    host->text_engine = alia_dom_text_engine_create(alia_web_text_measurer());

    // Without WebGL 2, GPU surfaces are simply left blank.
    host->gpu = alia_web_dom_host_init_gpu(host->dom);
    return true;
#endif
}

bool
alia_host_has_gpu(alia_host* host)
{
    ALIA_ASSERT(host);
#ifdef __EMSCRIPTEN__
    return host->gpu;
#else
    return true;
#endif
}

alia_host_colors
alia_host_color_preference(alia_host* host)
{
    ALIA_ASSERT(host);
#ifdef __EMSCRIPTEN__
    ALIA_ASSERT(host->dom);
    return alia_web_dom_host_colors(host->dom);
#else
    return alia_host_colors{};
#endif
}

float
alia_host_text_size_preference(alia_host* host)
{
    ALIA_ASSERT(host);
#ifdef __EMSCRIPTEN__
    ALIA_ASSERT(host->dom);
    return alia_web_dom_host_text_size(host->dom);
#else
    return 0;
#endif
}

void
alia_host_set_ui_scale(alia_host* host, float scale)
{
    ALIA_ASSERT(host);
#ifndef __EMSCRIPTEN__
#if defined(_WIN32)
    ALIA_ASSERT(host->win32);
    alia_win32_host_set_ui_scale(host->win32, scale);
#else
    (void) scale;
#endif
#else
    ALIA_ASSERT(host->dom);
    alia_web_dom_host_set_ui_scale(host->dom, scale);
#endif
}

void
alia_host_sync_surface(alia_host* host, alia_ui_system* ui)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(ui);

#ifndef __EMSCRIPTEN__
#if defined(_WIN32)
    ALIA_ASSERT(host->win32);
    alia_win32_host_sync_surface(host->win32, ui);
#endif
#else
    ALIA_ASSERT(host->dom);
    alia_web_dom_host_sync_surface(host->dom, ui, host->root_selector);
#endif
}

void
alia_host_report_content_height(alia_host* host, float height)
{
    ALIA_ASSERT(host);
#ifdef __EMSCRIPTEN__
    ALIA_ASSERT(host->dom);
    alia_web_dom_host_report_content_height(host->dom, height);
#else
    (void) height;
#endif
}

void
alia_host_run(alia_host* host, alia_host_run_config const* config)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(config);
    ALIA_ASSERT(config->ui);
    ALIA_ASSERT(config->frame.fn);

#ifndef __EMSCRIPTEN__
#if defined(_WIN32)
    ALIA_ASSERT(host->win32);
    alia_win32_host_run_config const win32_config = {
        .ui = config->ui,
        .frame = config->frame,
        .continuous = config->continuous,
        .on_window_state_changed = config->on_window_state_changed,
    };
    alia_win32_host_run(host->win32, &win32_config);
#endif
#else
    ALIA_ASSERT(host->dom);
    alia_web_dom_host_config const web_config = {
        .ui = config->ui,
        .driver = host->driver,
        .text_engine = host->text_engine,
        .root_selector = host->root_selector,
        .frame = config->frame,
        .continuous = config->continuous,
        .on_colors_changed = config->on_colors_changed,
        .on_text_size_changed = config->on_text_size_changed,
    };
    // This schedules an animation frame and returns. The app must not be torn
    // down afterward, since the Emscripten runtime stays alive for async
    // callbacks (EXIT_RUNTIME=0). (Note that
    // `emscripten_exit_with_live_runtime` can't be used here, since it throws
    // an unwind that fights -fwasm-exceptions.)
    alia_web_dom_host_run(host->dom, &web_config);
#endif
}

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
alia_win32_host*
alia_host_as_win32(alia_host* host)
{
    ALIA_ASSERT(host);
    return host->win32;
}
#endif

#if defined(__EMSCRIPTEN__)
alia_dom_text_engine*
alia_host_dom_text_engine(alia_host* host)
{
    ALIA_ASSERT(host);
    return host->text_engine;
}
#endif

} // extern "C"
