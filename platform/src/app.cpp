#include <alia/platform/app.h>

#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/old_styling/palette_generation.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/text.h>
#include <alia/host/host.h>
#include <alia/platform/fonts.h>
#include <alia/platform/shell.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#if defined(ALIA_HAS_STOCK_FONTS)
#include "alia_stock_fonts.h"
#endif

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
    // palette that the platform last gave the UI (see `apply_host_colors`) -
    // The platform only replaces the UI's palette while it's still this one,
    // so that a palette that the app sets is kept.
    alia_palette platform_palette{};
    // MSDF text engine for GPU surfaces (if the app has an atlas for it)
    alia_msdf_text_engine* msdf_engine = nullptr;
    // typefaces for the fonts in the app's font set on each kind of surface, in
    // the order of the set - This is empty for a kind that has no fonts.
    std::vector<alia_typeface_id> typefaces[ALIA_SURFACE_KIND_COUNT];
};

namespace {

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

// Set up the MSDF text engine with the atlas of `set`, and register its fonts
// as the app's typefaces for GPU surfaces.
bool
setup_msdf_fonts(alia_app* app, alia_font_set const& set)
{
    alia_renderer_ops const* gpu
        = alia_ui_system_get_renderer(app->ui, ALIA_SURFACE_KIND_GPU);
    if (!gpu->upload_msdf_atlas)
        return false;

    // The renderer copies the atlas, so it's only needed for the upload.
    std::vector<uint8_t> pixels(alia_font_atlas_image_size(set.atlas));
    std::vector<uint8_t> scratch(alia_font_atlas_decompress_scratch_size());
    alia_font_atlas_decompress(set.atlas, pixels.data(), scratch.data());
    alia_msdf_atlas_image const image = {
        .rgb = pixels.data(),
        .width = set.atlas->width,
        .height = set.atlas->height,
    };
    gpu->upload_msdf_atlas(gpu->user, &image);

    app->msdf_engine = alia_msdf_create_text_engine(
        alia_ui_memory(app->ui), set.atlas->fonts, set.font_count);
    if (!app->msdf_engine)
        return false;
    for (size_t i = 0; i != set.font_count; ++i)
    {
        app->typefaces[ALIA_SURFACE_KIND_GPU].push_back(
            alia_msdf_register_typeface(app->ui, app->msdf_engine, i));
    }
    return true;
}

#ifdef __EMSCRIPTEN__

// Register the font files of `set` with the host's DOM text engine, as the
// app's typefaces for native surfaces.
void
setup_dom_fonts(alia_app* app, alia_font_set const& set)
{
    for (size_t i = 0; i != set.font_count; ++i)
    {
        alia_font_info const& font = set.fonts[i];
        std::string const src
            = std::string(set.file_prefix) + font.id + ".ttf";
        // The DOM text engine takes the family in CSS syntax, where some names
        // (e.g., ones with words that start with digits) must be quoted.
        std::string const family = std::string("\"") + font.family + "\"";
        alia_dom_font_display const display = font.is_icon_font
                                                ? ALIA_DOM_FONT_DISPLAY_BLOCK
                                                : ALIA_DOM_FONT_DISPLAY_AUTO;
        app->typefaces[ALIA_SURFACE_KIND_NATIVE].push_back(
            alia_dom_text_engine_add_typeface(
                alia_host_dom_text_engine(app->host),
                app->ui,
                alia_dom_font{
                    .family = family.c_str(),
                    .src = src.c_str(),
                    .weight = font.weight,
                    .italic = false,
                    .display = display}));
    }
}

#endif

// Set up the fonts in `set` for every kind of surface that the app can show.
bool
setup_fonts(alia_app* app, alia_font_set const& set)
{
    if (app->renderer && set.atlas && !setup_msdf_fonts(app, set))
        return false;
#ifdef __EMSCRIPTEN__
    if (set.file_prefix)
        setup_dom_fonts(app, set);
#endif

    for (alia_surface_kind kind = 0; kind != ALIA_SURFACE_KIND_COUNT; ++kind)
    {
        if (app->typefaces[kind].empty())
            continue;

        alia_typeface_id roles[ALIA_SHELL_TYPEFACE_ROLE_COUNT];
        for (size_t role = 0; role != ALIA_SHELL_TYPEFACE_ROLE_COUNT; ++role)
            roles[role] = alia_app_typeface(app, kind, set.roles[role]);
        alia_shell_set_typefaces(app->shell, app->ui, kind, roles);

        alia_typeface_id const icons = roles[ALIA_SHELL_TYPEFACE_ICONS];
        if (icons == ALIA_TYPEFACE_ID_INVALID)
            continue;
        for (alia_standard_icon which = 0; which != ALIA_STANDARD_ICON_COUNT;
             ++which)
        {
            if (set.standard_icons[which] != 0)
            {
                alia_standard_icon_set(
                    app->ui,
                    kind,
                    which,
                    alia_icon{
                        .typeface = icons,
                        .codepoint = set.standard_icons[which]});
            }
        }
    }
    return true;
}

// Release the app's fonts, along with everything that uses them.
void
teardown_fonts(alia_app* app)
{
    alia_typeface_id no_typefaces[ALIA_SHELL_TYPEFACE_ROLE_COUNT];
    std::fill(
        std::begin(no_typefaces),
        std::end(no_typefaces),
        ALIA_TYPEFACE_ID_INVALID);

    for (alia_surface_kind kind = 0; kind != ALIA_SURFACE_KIND_COUNT; ++kind)
    {
        std::vector<alia_typeface_id>& typefaces = app->typefaces[kind];
        for (alia_standard_icon which = 0; which != ALIA_STANDARD_ICON_COUNT;
             ++which)
        {
            alia_icon icon;
            if (alia_standard_icon_get(app->ui, kind, which, &icon)
                && std::find(
                       typefaces.begin(), typefaces.end(), icon.typeface)
                       != typefaces.end())
            {
                alia_standard_icon_clear(app->ui, kind, which);
            }
        }
        typefaces.clear();
        alia_shell_set_typefaces(app->shell, app->ui, kind, no_typefaces);
    }

    // Text block caches in the substrate hold blocks from the MSDF engine, so
    // they have to release them before it goes away.
    alia_ui_clear_caches(app->ui);

    if (app->msdf_engine)
    {
        alia_msdf_destroy_text_engine(app->msdf_engine);
        app->msdf_engine = nullptr;
    }
}

// Get the font set that `config` asks for, or null if it's none.
alia_font_set const*
resolve_font_set(alia_app_config const& config)
{
    if (config.fonts)
        return config.fonts;
#if defined(ALIA_HAS_STOCK_FONTS)
    if (config.stock_text != ALIA_SHELL_OFF)
        return &alia_stock_fonts;
#endif
    return nullptr;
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

// Apply the colors that the host prefers to the palette of `app`. This
// completes a palette spec that gives the host's colors (background as
// SURFACE, text as TEXT, accent as PRIMARY, secondary as SECONDARY and
// tertiary as TERTIARY) and asks for its scheme. If the app has set its own
// palette, this leaves it alone. Note that this is all or nothing: an app that
// sets its own palette, even to add one role, stops following the host's
// colors and scheme. This must be called between passes.
void
apply_host_colors(alia_app* app, alia_host_colors const& colors)
{
    alia_style_environment const* env = alia_ui_style_environment(app->ui);
    if (std::memcmp(
            &env->palette, &app->platform_palette, sizeof(alia_palette))
        != 0)
    {
        return;
    }

    alia_palette_spec spec;
    alia_palette_spec_init(&spec);
    switch (colors.scheme)
    {
        case ALIA_HOST_COLOR_SCHEME_LIGHT:
            spec.lightness = ALIA_LIGHTNESS_HINT_LIGHT;
            break;
        case ALIA_HOST_COLOR_SCHEME_DARK:
            spec.lightness = ALIA_LIGHTNESS_HINT_DARK;
            break;
        default:
            break;
    }
    if (colors.given & ALIA_HOST_COLOR_BACKGROUND)
    {
        alia_palette_spec_give_srgb(
            &spec, ALIA_STYLE_COLOR_SURFACE, colors.background);
    }
    if (colors.given & ALIA_HOST_COLOR_TEXT)
        alia_palette_spec_give_srgb(&spec, ALIA_STYLE_COLOR_TEXT, colors.text);
    if (colors.given & ALIA_HOST_COLOR_ACCENT)
    {
        alia_palette_spec_give_srgb(
            &spec, ALIA_STYLE_COLOR_PRIMARY, colors.accent);
    }
    if (colors.given & ALIA_HOST_COLOR_SECONDARY)
    {
        alia_palette_spec_give_srgb(
            &spec, ALIA_STYLE_COLOR_SECONDARY, colors.secondary);
    }
    if (colors.given & ALIA_HOST_COLOR_TERTIARY)
    {
        alia_palette_spec_give_srgb(
            &spec, ALIA_STYLE_COLOR_TERTIARY, colors.tertiary);
    }

    // The palette starts as a copy of the current one, which is the one that
    // the platform last set (since this returned above otherwise).
    alia_palette palette = env->palette;
    // The problems that completion reports are dropped. The palette is usable
    // regardless, and the only things in the spec that can cause problems are
    // the host's own colors.
    alia_palette_complete(&palette, &spec);
    alia_ui_set_palette(app->ui, &palette);
    app->platform_palette = palette;
}

// Handle a change in the colors that the host prefers. `user_data` points to
// the app.
void
host_colors_changed(void* user_data, alia_host_colors const* colors)
{
    apply_host_colors(static_cast<alia_app*>(user_data), *colors);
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
    app->platform_palette = alia_ui_style_environment(app->ui)->palette;

    if (config.record_passes)
        alia_shell_record_passes(app->shell, app->ui);

    if (!bootstrap_host(config, app))
        return false;

    // This happens now (rather than when the loop starts) so that any setup
    // that the app does before running sees the look that it will start
    // with.
    apply_host_colors(app, alia_host_color_preference(app->host));
    apply_text_size(app, alia_host_text_size_preference(app->host));

    if (!attach_renderer(app))
        return false;

    if (alia_font_set const* fonts = resolve_font_set(config))
    {
        if (!setup_fonts(app, *fonts))
            return false;
    }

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

    // The host's preferences may have changed since the app was created, and
    // the host only reports changes once it's running.
    apply_host_colors(app, alia_host_color_preference(app->host));
    apply_text_size(app, alia_host_text_size_preference(app->host));

    // Perform the initial layout refresh now (rather than when the app is
    // created) so that any setup done by the caller between
    // `alia_app_create` and here (e.g., setting the app's own palette) is
    // in place before the controller first runs.
    alia_shell_initial_refresh(app->ui);

    alia_host_run_config const run_config = {
        .ui = app->ui,
        .frame = {host_frame, app},
        .continuous = app->continuous,
        .on_window_state_changed = app->on_window_state_changed,
        .on_colors_changed = {host_colors_changed, app},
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
        teardown_fonts(app);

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
alia_app_typeface(alia_app* app, alia_surface_kind kind, uint32_t font)
{
    ALIA_ASSERT(app);
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT);
    std::vector<alia_typeface_id> const& typefaces = app->typefaces[kind];
    return font < typefaces.size() ? typefaces[font]
                                   : ALIA_TYPEFACE_ID_INVALID;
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
