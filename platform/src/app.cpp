#include <alia/platform/app.h>

#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/prelude.h>
#include <alia/host/host.h>
#include <alia/platform/fonts.h>
#include <alia/platform/shell.h>

#include <string>

#ifdef __EMSCRIPTEN__
#include <alia/platforms/dom/text_engine.h>
#endif

#if defined(ALIA_PLATFORM_BACKEND_D3D11)
#include <alia/platforms/win32/host.h>
#include <alia/renderers/d3d11/renderer.h>
#elif defined(ALIA_PLATFORM_BACKEND_GL)
#include <alia/renderers/gl/renderer.h>
#else
#error                                                                        \
    "alia_platform requires ALIA_PLATFORM_BACKEND_D3D11 or ALIA_PLATFORM_BACKEND_GL"
#endif

struct alia_app
{
    alia_shell* shell = nullptr;
    alia_ui_system* ui = nullptr;
    void* ui_storage = nullptr;
#if defined(ALIA_PLATFORM_BACKEND_D3D11)
    alia_d3d11_renderer* renderer = nullptr;
#elif defined(ALIA_PLATFORM_BACKEND_GL)
    alia_gl_renderer* renderer = nullptr;
#endif
    void* renderer_storage = nullptr;
    alia_host* host = nullptr;
    // the parts of the config that the loop needs
    alia_app_frame_handler frame{};
    bool continuous = false;
    alia_window_state_handler on_window_state_changed{};
    // copy of the config's root selector - The host keeps a pointer to it.
    std::string root_selector;
};

namespace {

// directory (relative to the page) that web fonts are loaded from - This is
// where `alia_configure_web_app` puts them.
char const* const k_web_font_prefix = "fonts/";

bool
bootstrap_host(alia_app_config const& config, alia_app* app)
{
    ALIA_ASSERT(app);
    ALIA_ASSERT(app->ui);

    app->host = alia_host_create();
    if (!app->host)
        return false;

    alia_host_open_config const open_config = {
        .ui = app->ui,
        .title = config.title,
        .window_state = config.window_state,
        .window_options = config.window_options,
        .root_selector
        = config.root_selector ? app->root_selector.c_str() : nullptr,
    };
    if (!alia_host_open(app->host, &open_config))
    {
        alia_host_destroy(app->host);
        app->host = nullptr;
        return false;
    }

    alia_host_sync_surface(app->host, app->ui);
    return true;
}

bool
attach_renderer(alia_app* app)
{
    ALIA_ASSERT(app);
    ALIA_ASSERT(app->ui);
    ALIA_ASSERT(app->host);

#if defined(ALIA_PLATFORM_BACKEND_D3D11)
    alia_win32_host* win32 = alia_host_as_win32(app->host);
    if (!win32)
        return false;

    alia_struct_spec const renderer_spec = alia_d3d11_renderer_object_spec();
    app->renderer_storage = alia_object_alloc(renderer_spec);
    if (!app->renderer_storage)
        return false;

    app->renderer = alia_d3d11_renderer_init(app->renderer_storage);
    alia_d3d11_renderer_attach(
        app->renderer,
        app->ui,
        alia_win32_host_device(win32),
        alia_win32_host_context(win32));
#else
    // Without a GPU (i.e., on the web without WebGL 2), there's no renderer,
    // and GPU surfaces are left blank.
    if (!alia_host_has_gpu(app->host))
        return true;

    alia_struct_spec const renderer_spec = alia_gl_renderer_object_spec();
    app->renderer_storage = alia_object_alloc(renderer_spec);
    if (!app->renderer_storage)
        return false;

    app->renderer = alia_gl_renderer_init(app->renderer_storage);
    alia_gl_renderer_attach(app->renderer, app->ui);
#endif
    return true;
}

// Set up the shell's stock fonts for every kind of surface that the app can
// show.
bool
setup_stock_text(alia_app* app)
{
    bool ok = true;
    if (app->renderer)
        ok = alia_shell_setup_stock_gpu_text(app->shell, app->ui);
#ifdef __EMSCRIPTEN__
    alia_shell_setup_stock_dom_text(
        app->shell,
        app->ui,
        alia_host_dom_text_engine(app->host),
        k_web_font_prefix);
#endif
    return ok;
}

// Resolve the settings in `config` whose defaults depend on the host.
alia_shell_config
resolve_shell_config(alia_shell_config config)
{
    // The shell handles zoom on every host for now. On the web, zoom should
    // eventually be left to the browser, but the DOM host currently consumes
    // the shortcuts, so the browser never sees them.
    if (config.zoom == ALIA_SHELL_ZOOM_DEFAULT)
        config.zoom = ALIA_SHELL_ZOOM_SMOOTH;
    return config;
}

// Scale the UI of `app` so that its stock text is the size of body text that
// the host prefers (`size`, in pixels at 96 DPI). With no preference (0), the
// UI isn't scaled. The UI scale is separate from the user's zoom, so the
// shell's zoom keys still work relative to it.
void
apply_text_size(alia_app* app, float size)
{
    float scale = 1;
    if (size > 0)
    {
        scale = size / alia_shell_stock_font_size();
        // Guard against nonsensical sizes from outside (e.g., from an
        // embedding page).
        if (scale < 0.25f)
            scale = 0.25f;
        else if (scale > 8.f)
            scale = 8.f;
    }
    alia_host_set_ui_scale(app->host, scale);
    alia_host_sync_surface(app->host, app->ui);
}

// Handle a change in the text size that the host prefers. `user_data` points
// to the app.
void
host_text_size_changed(void* user_data, float size)
{
    apply_text_size(static_cast<alia_app*>(user_data), size);
}

// Run one frame of the app that `user_data` points to. This is the frame
// handler that the app gives to its host.
void
host_frame(void* user_data)
{
    auto* app = static_cast<alia_app*>(user_data);
    if (app->frame.fn)
        app->frame.fn(app->frame.user_data, app);
    else
        alia_app_shell_frame(app);
    // The app always reports its content's height. It's up to the host (and,
    // on the web, the embedder) what to do with it.
    alia_host_report_content_height(
        app->host, alia_ui_content_height(app->ui));
}

// Do the work of `alia_app_create` on a newly allocated `app`. If this fails,
// `app` is left partially created (which `alia_app_destroy` can handle).
bool
init_app(alia_app_config const& config, alia_app* app)
{
    app->frame = config.frame;
    app->continuous = config.continuous;
    app->on_window_state_changed = config.on_window_state_changed;
    if (config.root_selector)
        app->root_selector = config.root_selector;

    app->shell = alia_shell_create();
    if (!app->shell)
        return false;

    alia_shell_set_controller(
        app->shell, config.inner, resolve_shell_config(config.shell));

    alia_struct_spec const ui_spec = alia_ui_system_object_spec();
    app->ui_storage = alia_object_alloc(ui_spec);
    if (!app->ui_storage)
        return false;

    app->ui = alia_ui_system_init(
        app->ui_storage,
        alia_shell_ui_controller(app->shell),
        {0, 0},
        alia_memory_ops_system());
    if (!app->ui)
        return false;

    if (config.record_passes)
        alia_shell_record_passes(app->shell, app->ui);

    if (!bootstrap_host(config, app))
        return false;

    apply_text_size(app, alia_host_text_size_preference(app->host));
    if (!attach_renderer(app))
        return false;

    if (config.stock_text != ALIA_SHELL_OFF && !setup_stock_text(app))
        return false;

    return true;
}

} // namespace

extern "C" {

int
alia_app_run(alia_app_config const* config)
{
    alia_app* app = alia_app_create(config);
    if (!app)
        return 1;
    alia_app_run_loop(app);
    // On the web, the loop is still running, so the app has to stay alive.
#ifndef __EMSCRIPTEN__
    alia_app_destroy(app);
#endif
    return 0;
}

alia_app*
alia_app_create(alia_app_config const* config)
{
    ALIA_ASSERT(config);
    ALIA_ASSERT(config->inner.fn);

    alia_app* app = new alia_app;
    if (!init_app(*config, app))
    {
        alia_app_destroy(app);
        return nullptr;
    }
    return app;
}

void
alia_app_run_loop(alia_app* app)
{
    ALIA_ASSERT(app);
    ALIA_ASSERT(app->ui);
    ALIA_ASSERT(app->host);

    apply_text_size(app, alia_host_text_size_preference(app->host));
    // Perform the initial layout refresh now (rather than when the app is
    // created) so that any setup done by the caller between
    // `alia_app_create` and here (e.g., registering the app's own fonts) is
    // in place before the controller first runs.
    alia_shell_initial_refresh(app->ui);

    alia_host_run_config const run_config = {
        .ui = app->ui,
        .frame = {host_frame, app},
        .continuous = app->continuous,
        .on_window_state_changed = app->on_window_state_changed,
        .on_text_size_changed = {host_text_size_changed, app},
    };
    alia_host_run(app->host, &run_config);
}

void
alia_app_destroy(alia_app* app)
{
    if (!app)
        return;

    if (app->renderer)
    {
#if defined(ALIA_PLATFORM_BACKEND_D3D11)
        alia_d3d11_renderer_destroy(app->renderer);
#else
        alia_gl_renderer_destroy(app->renderer);
#endif
        app->renderer = nullptr;
    }

    if (app->renderer_storage)
    {
        alia_object_free(app->renderer_storage);
        app->renderer_storage = nullptr;
    }

    if (app->shell && app->ui)
        alia_shell_teardown_text(app->shell, app->ui);

    if (app->shell)
    {
        alia_shell_destroy(app->shell);
        app->shell = nullptr;
    }

    if (app->ui)
        alia_ui_system_destroy(app->ui);

    if (app->ui_storage)
    {
        alia_object_free(app->ui_storage);
        app->ui_storage = nullptr;
    }
    app->ui = nullptr;

    if (app->host)
    {
        alia_host_destroy(app->host);
        app->host = nullptr;
    }

    delete app;
}

alia_ui_system*
alia_app_ui(alia_app* app)
{
    return app->ui;
}

alia_shell*
alia_app_shell(alia_app* app)
{
    return app->shell;
}

alia_typeface_id
alia_app_add_web_font(
    alia_app* app, char const* family, char const* font_id, int weight)
{
#ifdef __EMSCRIPTEN__
    std::string const src = std::string(k_web_font_prefix) + font_id + ".ttf";
    // The DOM text engine takes the family in CSS syntax, where some names
    // (e.g., ones with words that start with digits) must be quoted.
    std::string const css_family = std::string("\"") + family + "\"";
    return alia_dom_text_engine_add_typeface(
        alia_host_dom_text_engine(app->host),
        app->ui,
        alia_dom_font{
            .family = css_family.c_str(),
            .src = src.c_str(),
            .weight = weight,
            .italic = false,
            .display = ALIA_DOM_FONT_DISPLAY_AUTO});
#else
    (void) app;
    (void) family;
    (void) font_id;
    (void) weight;
    return ALIA_TYPEFACE_ID_INVALID;
#endif
}

alia_typeface_id
alia_app_msdf_typeface(alia_app* app, size_t index)
{
    return alia_shell_msdf_typeface(app->shell, index);
}

void
alia_app_shell_frame(alia_app* app)
{
    alia_shell_frame(app->shell, app->ui);
}

void
alia_app_shell_draw(alia_app* app)
{
    alia_shell_draw(app->ui);
}

#if defined(ALIA_PLATFORM_BACKEND_D3D11)
alia_d3d11_renderer*
alia_app_d3d11_renderer(alia_app* app)
{
    return app->renderer;
}
#elif defined(ALIA_PLATFORM_BACKEND_GL)
alia_gl_renderer*
alia_app_gl_renderer(alia_app* app)
{
    return app->renderer;
}
#endif

} // extern "C"
