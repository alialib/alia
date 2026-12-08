#include <alia/shell/app.h>

#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/prelude.h>
#include <alia/host/host.h>
#include <alia/shell/fonts.h>
#include <alia/shell/shell.h>

#include <cstring>
#include <string>

#ifdef __EMSCRIPTEN__
#include <alia/platforms/dom/text_engine.h>
#endif

#if defined(ALIA_SHELL_BACKEND_D3D11)
#include <alia/platforms/win32/host.h>
#include <alia/renderers/d3d11/renderer.h>
#elif defined(ALIA_SHELL_BACKEND_GL)
#include <alia/renderers/gl/renderer.h>
#else
#error                                                                        \
    "alia_shell_app requires ALIA_SHELL_BACKEND_D3D11 or ALIA_SHELL_BACKEND_GL"
#endif

namespace {

// directory (relative to the page) that web fonts are loaded from - This is
// where `alia_configure_web_app` puts them.
char const* const k_web_font_prefix = "fonts/";

struct alia_app_state
{
    alia_shell* shell = nullptr;
    alia_ui_system* ui = nullptr;
    void* ui_storage = nullptr;
#if defined(ALIA_SHELL_BACKEND_D3D11)
    alia_d3d11_renderer* renderer = nullptr;
#elif defined(ALIA_SHELL_BACKEND_GL)
    alia_gl_renderer* renderer = nullptr;
#endif
    void* renderer_storage = nullptr;
    alia_host* host = nullptr;
};

static_assert(
    sizeof(alia_app_state) <= sizeof(alia_app),
    "alia_app storage too small for app state");
static_assert(
    alignof(alia_app_state) <= alignof(alia_app),
    "alia_app alignment too small for app state");

alia_app_state*
as_state(alia_app* app)
{
    ALIA_ASSERT(app);
    return reinterpret_cast<alia_app_state*>(app->bytes);
}

bool
bootstrap_host(alia_app_config const& config, alia_app_state* state)
{
    ALIA_ASSERT(state);
    ALIA_ASSERT(state->ui);

    state->host = alia_host_create();
    if (!state->host)
        return false;

    alia_host_open_config const open_config = {
        .ui = state->ui,
        .title = config.title,
        .window_state = config.window_state,
        .window_options = config.window_options,
        .root_selector = config.root_selector,
    };
    if (!alia_host_open(state->host, &open_config))
    {
        alia_host_destroy(state->host);
        state->host = nullptr;
        return false;
    }

    alia_host_sync_surface(state->host, state->ui);
    return true;
}

bool
attach_renderer(alia_app_state* state)
{
    ALIA_ASSERT(state);
    ALIA_ASSERT(state->ui);
    ALIA_ASSERT(state->host);

#if defined(ALIA_SHELL_BACKEND_D3D11)
    alia_win32_host* win32 = alia_host_as_win32(state->host);
    if (!win32)
        return false;

    alia_struct_spec const renderer_spec = alia_d3d11_renderer_object_spec();
    state->renderer_storage = alia_object_alloc(renderer_spec);
    if (!state->renderer_storage)
        return false;

    state->renderer = alia_d3d11_renderer_init(state->renderer_storage);
    alia_d3d11_renderer_attach(
        state->renderer,
        state->ui,
        alia_win32_host_device(win32),
        alia_win32_host_context(win32));
#else
    // Without a GPU (i.e., on the web without WebGL 2), there's no renderer,
    // and GPU surfaces are left blank.
    if (!alia_host_has_gpu(state->host))
        return true;

    alia_struct_spec const renderer_spec = alia_gl_renderer_object_spec();
    state->renderer_storage = alia_object_alloc(renderer_spec);
    if (!state->renderer_storage)
        return false;

    state->renderer = alia_gl_renderer_init(state->renderer_storage);
    alia_gl_renderer_attach(state->renderer, state->ui);
#endif
    return true;
}

// Set up the shell's stock fonts for every kind of surface that the app can
// show.
bool
setup_stock_text(alia_app_state* state)
{
    bool ok = true;
    if (state->renderer)
        ok = alia_shell_setup_stock_gpu_text(state->shell, state->ui);
#ifdef __EMSCRIPTEN__
    alia_shell_setup_stock_dom_text(
        state->shell,
        state->ui,
        alia_host_dom_text_engine(state->host),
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

// Run one frame of the app that `user_data` points to. This is the frame
// handler for apps that don't supply their own.
void
default_frame(void* user_data)
{
    alia_app_shell_frame(static_cast<alia_app*>(user_data));
}

} // namespace

extern "C" {

int
alia_app_init(alia_app_config const* config, alia_app* app)
{
    ALIA_ASSERT(config);
    ALIA_ASSERT(app);
    ALIA_ASSERT(config->inner.fn);

    std::memset(app, 0, sizeof(*app));
    alia_app_state* state = as_state(app);

    state->shell = alia_shell_create();
    if (!state->shell)
        return 1;

    alia_shell_set_controller(
        state->shell, config->inner, resolve_shell_config(config->shell));

    alia_struct_spec const ui_spec = alia_ui_system_object_spec();
    state->ui_storage = alia_object_alloc(ui_spec);
    if (!state->ui_storage)
    {
        alia_app_destroy(app);
        return 1;
    }

    state->ui = alia_ui_system_init(
        state->ui_storage,
        alia_shell_ui_controller(state->shell),
        {0, 0},
        alia_memory_ops_system());
    if (!state->ui)
    {
        alia_app_destroy(app);
        return 1;
    }

    if (config->record_passes)
        alia_shell_record_passes(state->shell, state->ui);

    if (!bootstrap_host(*config, state))
    {
        alia_app_destroy(app);
        return 1;
    }

    if (!attach_renderer(state))
    {
        alia_app_destroy(app);
        return 1;
    }

    if (config->stock_text != ALIA_SHELL_OFF && !setup_stock_text(state))
    {
        alia_app_destroy(app);
        return 1;
    }

    return 0;
}

void
alia_app_run_loop(alia_app_config const* config, alia_app* app)
{
    ALIA_ASSERT(config);
    ALIA_ASSERT(app);

    alia_app_state* state = as_state(app);
    ALIA_ASSERT(state->ui);
    ALIA_ASSERT(state->host);

    // Perform the initial layout refresh now (rather than at init time) so
    // that any setup done by the caller between `alia_app_init` and here
    // (e.g., registering the app's own fonts) is in place before the
    // controller first runs.
    alia_shell_initial_refresh(state->ui);

    alia_host_frame_handler const frame
        = config->frame.fn ? config->frame
                           : alia_host_frame_handler{default_frame, app};

    alia_host_run_config const run_config = {
        .ui = state->ui,
        .frame = frame,
        .continuous = config->continuous,
        .on_window_state_changed = config->on_window_state_changed,
    };
    alia_host_run(state->host, &run_config);
}

void
alia_app_destroy(alia_app* app)
{
    if (!app)
        return;

    alia_app_state* state = as_state(app);

    if (state->renderer)
    {
#if defined(ALIA_SHELL_BACKEND_D3D11)
        alia_d3d11_renderer_destroy(state->renderer);
#else
        alia_gl_renderer_destroy(state->renderer);
#endif
        state->renderer = nullptr;
    }

    if (state->renderer_storage)
    {
        alia_object_free(state->renderer_storage);
        state->renderer_storage = nullptr;
    }

    if (state->shell && state->ui)
        alia_shell_teardown_text(state->shell, state->ui);

    if (state->shell)
    {
        alia_shell_destroy(state->shell);
        state->shell = nullptr;
    }

    if (state->ui)
        alia_ui_system_destroy(state->ui);

    if (state->ui_storage)
    {
        alia_object_free(state->ui_storage);
        state->ui_storage = nullptr;
    }
    state->ui = nullptr;

    if (state->host)
    {
        alia_host_destroy(state->host);
        state->host = nullptr;
    }
}

int
alia_app_run(alia_app_config const* config, alia_app* app)
{
    if (alia_app_init(config, app) != 0)
        return 1;
    alia_app_run_loop(config, app);
#ifndef __EMSCRIPTEN__
    alia_app_destroy(app);
#endif
    return 0;
}

alia_ui_system*
alia_app_ui(alia_app* app)
{
    return as_state(app)->ui;
}

alia_shell*
alia_app_shell(alia_app* app)
{
    return as_state(app)->shell;
}

alia_typeface_id
alia_app_add_web_font(
    alia_app* app, char const* family, char const* font_id, int weight)
{
#ifdef __EMSCRIPTEN__
    alia_app_state* state = as_state(app);
    std::string const src = std::string(k_web_font_prefix) + font_id + ".ttf";
    // The DOM text engine takes the family in CSS syntax, where some names
    // (e.g., ones with words that start with digits) must be quoted.
    std::string const css_family = std::string("\"") + family + "\"";
    return alia_dom_text_engine_add_typeface(
        alia_host_dom_text_engine(state->host),
        state->ui,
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
    return alia_shell_msdf_typeface(as_state(app)->shell, index);
}

void
alia_app_shell_frame(alia_app* app)
{
    alia_app_state* state = as_state(app);
    alia_shell_frame(state->shell, state->ui);
}

void
alia_app_shell_draw(alia_app* app)
{
    alia_shell_draw(as_state(app)->ui);
}

#if defined(ALIA_SHELL_BACKEND_D3D11)
alia_d3d11_renderer*
alia_app_d3d11_renderer(alia_app* app)
{
    return as_state(app)->renderer;
}
#elif defined(ALIA_SHELL_BACKEND_GL)
alia_gl_renderer*
alia_app_gl_renderer(alia_app* app)
{
    return as_state(app)->renderer;
}
#endif

} // extern "C"
