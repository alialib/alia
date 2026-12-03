#include <alia/abi/base/color.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/styling/palette_generation.h>
#include <alia/abi/ui/styling/style_catalog.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/text.h>
#include <alia/base/color.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/actions/basic.hpp>
#include <alia/kernel/actions/operators.hpp>
#include <alia/kernel/macros.hpp>
#include <alia/kernel/signals/basic.hpp>
#include <alia/kernel/signals/state.hpp>
#include <alia/platforms/dom/driver.h>
#include <alia/platforms/dom/text_engine.h>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library.hpp>
#include <alia/ui/system/object.h>
#include <alia/ui/text.hpp>

#include <alia_fonts.h>

#ifdef __EMSCRIPTEN__
#include <alia/platforms/web/dom_host.h>
#include <alia/renderers/gl/renderer.h>
#endif

#include <cmath>
#include <cstdio>

using namespace alia;
using namespace alia::operators;

namespace {

struct dom_demo_app
{
    void* ui_storage = nullptr;
    alia_ui_system* ui = nullptr;
    void* driver_storage = nullptr;
    alia_dom_driver* driver = nullptr;
    // text engine for the DOM (native) surface, and its typefaces
    alia_dom_text_engine* text_engine = nullptr;
    alia_typeface_id heading_typeface = ALIA_TYPEFACE_ID_INVALID;
#ifdef __EMSCRIPTEN__
    alia_web_dom_host* host = nullptr;
    void* gl_storage = nullptr;
    alia_gl_renderer* gl = nullptr;
#endif
    bool dark_mode = true;
    float hue_deg = 215.f;
    bool palette_dirty = false;
};

static dom_demo_app g_app{};

void
regenerate_demo_palette(dom_demo_app& app)
{
    alia_palette_recipe recipe = alia_palette_recipe_default();
    alia_palette_recipe_seed_hue(&recipe, app.hue_deg);
    alia_palette_generate(
        &app.ui->styling.environment.palette, &recipe, app.dark_mode);
    // Note that style defaults must not be regenerated here. This runs inside
    // a UI pass, and generating defaults is only safe while the system is
    // idle. A palette change only requires a repaint.
    alia_ui_paint_changed(app.ui);
    alia_ui_mark_dirty(app.ui);
}

// Draw a rounded color card with a subtle border as a container backdrop.
template<class Content>
void
card_panel(
    ui_context ctx,
    alia_srgba8 fill,
    alia_srgba8 border,
    float radius,
    Content&& body)
{
    alia_instance_id const card_id
        = alia_substrate_use_id(alia_ctx_kernel(ctx));
    alia_edge_offsets const pad = alia_edge_offsets_make_uniform(16.f);
    alia_layout_edge_offsets_begin(ctx, pad, ALIA_PROVIDE_BOX | ALIA_FILL_X);
    alia_layout_column_begin(ctx, ALIA_FILL_X, 10.f);

    if (!is_refresh_event(*ctx))
    {
        alia_layout_box_array const boxes = alia_layout_consume_box_array(ctx);
        if (boxes.count > 0 && alia_is_draw_pass(ctx))
        {
            alia_draw_box(
                ctx,
                {card_id, 0},
                alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                boxes.boxes[0],
                {.fill_color = fill,
                 .corner_radius = radius,
                 .border_width = 1.f,
                 .border_color = border});
        }
    }

    body();

    alia_layout_column_end(ctx);
    alia_layout_edge_offsets_end(ctx);
}

// Emit a colored swatch pill leaf (useful without a text engine).
void
color_pill(ui_context ctx, alia_vec2f size, alia_srgba8 fill, float radius)
{
    alia_instance_id const id = alia_substrate_use_id(alia_ctx_kernel(ctx));
    if (is_refresh_event(*ctx))
    {
        alia_layout_leaf_emit(
            ctx, alia_layout_content_metrics{.size = size}, ALIA_CENTER_Y);
    }
    else
    {
        alia_box const b = alia_layout_consume_box(ctx);
        if (alia_is_draw_pass(ctx))
        {
            alia_draw_rounded_box(
                ctx,
                {id, 0},
                alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                b,
                fill,
                radius);
        }
    }
}

// Emit `content` on an embedded GPU surface that fills the width of its
// container. On the web, this becomes a `<canvas>` inside the DOM, and the
// content inside it is drawn and hit-tested by Alia itself.
template<class Content>
void
gpu_panel(
    ui_context ctx,
    alia_srgba8 fill,
    alia_srgba8 border,
    float radius,
    Content&& content)
{
    alia_instance_id const surface_id
        = alia_substrate_use_id(alia_ctx_kernel(ctx));
    alia_edge_offsets const pad = alia_edge_offsets_make_uniform(12.f);
    alia_layout_edge_offsets_begin(ctx, pad, ALIA_PROVIDE_BOX | ALIA_FILL_X);

    bool surface_open = false;
    if (!is_refresh_event(*ctx))
    {
        alia_layout_box_array const boxes = alia_layout_consume_box_array(ctx);
        if (boxes.count > 0)
        {
            alia_geometry_push_surface(
                ctx, surface_id, boxes.boxes[0], ALIA_SURFACE_KIND_GPU);
            surface_open = true;
            if (alia_is_draw_pass(ctx))
            {
                alia_draw_box(
                    ctx,
                    {surface_id, 0},
                    alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                    boxes.boxes[0],
                    {.fill_color = fill,
                     .corner_radius = radius,
                     .border_width = 1.f,
                     .border_color = border});
            }
        }
    }

    alia_layout_column_begin(ctx, ALIA_FILL_X, 10.f);
    content();
    alia_layout_column_end(ctx);

    if (surface_open)
        alia_geometry_pop_surface(ctx);
    alia_layout_edge_offsets_end(ctx);
}

// Emit `label` as a card heading (in the bold typeface).
void
heading(ui_context ctx, char const* label)
{
    alia_text_style const style = {
        .font = alia_resolve_font(
            ctx, alia_font{.typeface = g_app.heading_typeface, .size = 16.f}),
        .color = alia_text_color_active(ctx),
    };
    text(ctx, alia_text_literal(label), &style);
}

void
demo_controller(void* user, alia_ui_context* raw_ctx)
{
    auto& app = *static_cast<dom_demo_app*>(user);
    ui_context ctx{raw_ctx};

    if (app.palette_dirty && is_refresh_event(*raw_ctx))
    {
        app.palette_dirty = false;
        regenerate_demo_palette(app);
    }

    alia_palette const& pal = app.ui->styling.environment.palette;
    alia_srgba8 const bg_surface
        = alia_palette_color_srgba(&pal, ALIA_STYLE_COLOR_SURFACE);
    alia_srgba8 const card_surface
        = alia_palette_color_srgba(&pal, ALIA_STYLE_COLOR_WELL);
    alia_srgba8 const card_border
        = alia_palette_color_srgba(&pal, ALIA_STYLE_COLOR_NEUTRAL);
    alia_srgba8 const primary_col
        = alia_palette_color_srgba(&pal, ALIA_STYLE_COLOR_PRIMARY);
    alia_srgba8 const secondary_col
        = alia_palette_color_srgba(&pal, ALIA_STYLE_COLOR_SECONDARY);
    alia_srgba8 const tertiary_col
        = alia_palette_color_srgba(&pal, ALIA_STYLE_COLOR_TERTIARY);

    // Full-surface background box.
    alia_instance_id const root_bg_id
        = alia_substrate_use_id(alia_ctx_kernel(raw_ctx));
    if (alia_is_draw_pass(raw_ctx))
    {
        alia_box const surf = {
            {0.f, 0.f}, alia_vec2i_to_vec2f(alia_ui_surface_get_size(app.ui))};
        alia_draw_box(
            raw_ctx, {root_bg_id, 0}, 0, surf, {.fill_color = bg_surface});
    }

    auto expanded = use_state(ctx, true);
    auto toggle_a = use_state(ctx, true);
    auto toggle_b = use_state(ctx, false);
    auto check_a = use_state(ctx, true);
    auto check_b = use_state(ctx, false);
    auto radio_sel = use_state(ctx, 0);
    auto bar_level = use_state(ctx, 65.0);
    auto hue_sig = use_state(ctx, 215.0);

    column(ctx, GROW, [&] {
        alia_edge_offsets const outer_pad
            = alia_edge_offsets_make_uniform(20.f);
        alia_layout_edge_offsets_begin(raw_ctx, outer_pad, ALIA_GROW);

        scroll_view(ctx, SCROLL_VIEW_Y, GROW, [&] {
            column(ctx, gap(14.f), FILL_X, [&] {
                // Top toolbar card: theme toggle, preset hue buttons, OKLCH
                // hue slider.
                card_panel(ctx, card_surface, card_border, 12.f, [&] {
                    heading(ctx, "Theme and color");
                    row(ctx, gap(12.f), FILL_X, [&] {
                        auto dark_state = use_state(ctx, true);
                        toggle_switch(ctx, dark_state, CENTER_Y);
                        if (read_signal(dark_state) != app.dark_mode)
                        {
                            app.dark_mode = read_signal(dark_state);
                            app.palette_dirty = true;
                        }

                        button(
                            ctx,
                            (hue_sig <<= 215.0, callback([&] {
                                 app.hue_deg = 215.f;
                                 app.palette_dirty = true;
                             })),
                            CENTER_Y,
                            button_variant{.chrome = button_chrome::filled},
                            [&] {
                                color_pill(
                                    ctx, {28.f, 10.f}, primary_col, 5.f);
                            });

                        button(
                            ctx,
                            (hue_sig <<= 340.0, callback([&] {
                                 app.hue_deg = 340.f;
                                 app.palette_dirty = true;
                             })),
                            CENTER_Y,
                            button_variant{.chrome = button_chrome::outline},
                            [&] {
                                color_pill(
                                    ctx, {28.f, 10.f}, secondary_col, 5.f);
                            });

                        button(
                            ctx,
                            (hue_sig <<= 145.0, callback([&] {
                                 app.hue_deg = 145.f;
                                 app.palette_dirty = true;
                             })),
                            CENTER_Y,
                            button_variant{.chrome = button_chrome::gradient},
                            [&] {
                                color_pill(
                                    ctx, {28.f, 10.f}, tertiary_col, 5.f);
                            });
                    });

                    slider(ctx, hue_sig, 0.0, 360.0, 1.0, FILL_X);
                    if (std::fabs(
                            static_cast<float>(read_signal(hue_sig))
                            - app.hue_deg)
                        > 0.25f)
                    {
                        app.hue_deg = static_cast<float>(read_signal(hue_sig));
                        app.palette_dirty = true;
                    }
                });

                // Interactive controls + animated collapsible section.
                card_panel(ctx, card_surface, card_border, 12.f, [&] {
                    heading(ctx, "Controls");
                    row(ctx, gap(12.f), FILL_X, [&] {
                        node_expander(ctx, expanded, CENTER_Y);
                        toggle_switch(ctx, toggle_a, CENTER_Y);
                        toggle_switch(ctx, toggle_b, CENTER_Y);
                        radio_button(ctx, radio_sel, 0, CENTER_Y);
                        radio_button(ctx, radio_sel, 1, CENTER_Y);
                        radio_button(ctx, radio_sel, 2, CENTER_Y);
                        checkbox(ctx, check_a, CENTER_Y);
                        checkbox(ctx, check_b, CENTER_Y);
                    });

                    collapsible(ctx, expanded, FILL_X, [&] {
                        slider(ctx, bar_level, 0.0, 100.0, 0.5, FILL_X);
                        float const frac = static_cast<float>(
                            read_signal(bar_level) / 100.0);
                        color_pill(
                            ctx,
                            {40.f + frac * 320.f, 16.f},
                            primary_col,
                            8.f);
                    });
                });

                // An embedded GPU surface with its own (emulated) scroll view.
                // On the web, the outer scroll view is native, while this one
                // is drawn into a canvas and scrolled by Alia.
                gpu_panel(ctx, card_surface, card_border, 12.f, [&] {
                    row(ctx, gap(12.f), FILL_X, [&] {
                        toggle_switch(ctx, toggle_b, CENTER_Y);
                        slider(
                            ctx, bar_level, 0.0, 100.0, 0.5, GROW | CENTER_Y);
                    });
                    alia_layout_min_size_begin(raw_ctx, {0.f, 140.f});
                    scroll_view(ctx, SCROLL_VIEW_Y, FILL_X, [&] {
                        column(ctx, gap(8.f), FILL_X, [&] {
                            static alia_substrate_block_spec gpu_row_spec = {};
                            for (int i = 0; i < 8; ++i)
                            {
                                alia_substrate_anchor* row_anchor
                                    = alia_substrate_use_anchor(
                                        alia_ctx_kernel(raw_ctx));
                                alia_substrate_begin_block(
                                    alia_ctx_kernel(raw_ctx),
                                    row_anchor,
                                    &gpu_row_spec);
                                auto row_value
                                    = use_state(ctx, 10.0 + i * 10.0);
                                row(ctx, gap(10.f), FILL_X, [&] {
                                    color_pill(
                                        ctx,
                                        {14.f, 14.f},
                                        (i % 2 == 0) ? primary_col
                                                     : tertiary_col,
                                        7.f);
                                    slider(
                                        ctx,
                                        row_value,
                                        0.0,
                                        100.0,
                                        1.0,
                                        GROW | CENTER_Y);
                                });
                                gpu_row_spec = alia_substrate_end_block(
                                    alia_ctx_kernel(raw_ctx));
                            }
                        });
                    });
                    alia_layout_min_size_end(raw_ctx);
                });

                // Repeating cards inside the scroll view, so that native
                // browser scrolling and scrolled hit testing are testable.
                static alia_substrate_block_spec row_card_spec = {};
                for (int i = 0; i < 12; ++i)
                {
                    alia_substrate_anchor* row_anchor
                        = alia_substrate_use_anchor(alia_ctx_kernel(raw_ctx));
                    alia_substrate_begin_block(
                        alia_ctx_kernel(raw_ctx), row_anchor, &row_card_spec);
                    card_panel(ctx, card_surface, card_border, 12.f, [&] {
                        auto row_on = use_state(ctx, (i % 2) == 0);
                        auto row_val = use_state(ctx, 15.0 + i * 7.0);
                        row(ctx, gap(12.f), FILL_X, [&] {
                            char label[16];
                            int const label_length = std::snprintf(
                                label, sizeof(label), "Row %d", i + 1);
                            text(
                                ctx,
                                alia_text_input_signal_make(
                                    label,
                                    size_t(label_length),
                                    alia_id_view_make_u64(uint64_t(i))),
                                CENTER_Y);
                            toggle_switch(ctx, row_on, CENTER_Y);
                            slider(
                                ctx,
                                row_val,
                                0.0,
                                100.0,
                                1.0,
                                GROW | CENTER_Y);
                        });
                        ALIA_IF (read_signal(row_on))
                        {
                            float const w
                                = 30.f
                                + static_cast<float>(read_signal(row_val))
                                      * 2.5f;
                            color_pill(
                                ctx,
                                {w, 12.f},
                                (i % 3 == 0)   ? primary_col
                                : (i % 3 == 1) ? secondary_col
                                               : tertiary_col,
                                6.f);
                        }
                        ALIA_END
                    });
                    row_card_spec
                        = alia_substrate_end_block(alia_ctx_kernel(raw_ctx));
                }
            });
        });

        alia_layout_edge_offsets_end(raw_ctx);
    });
}

#ifndef __EMSCRIPTEN__
// Natively, there's no browser to measure text with, so text is measured as
// if every byte were half an em wide.
void
native_font_metrics(
    void*, alia_dom_font const*, float size, alia_font_metrics* out)
{
    *out = alia_font_metrics{
        .em_size = size,
        .line_height = size * 1.2f,
        .ascender = size * 0.95f,
        .descender = -size * 0.25f,
        .underline_y = -size * 0.08f,
        .underline_thickness = size / 16.f,
        .cap_height = size * 0.7f};
}

void
native_measure(
    void*,
    alia_dom_font const*,
    float size,
    char const*,
    uint32_t const* starts,
    uint32_t const* ends,
    size_t count,
    float* widths)
{
    for (size_t i = 0; i != count; ++i)
        widths[i] = float(ends[i] - starts[i]) * size * 0.5f;
}
#endif

// Create the text engine for the DOM surface (measuring with `measurer`),
// register the demo's typefaces, make the regular one the default font for
// DOM surfaces, and set up the checkmark icon.
void
set_up_text(dom_demo_app& app, alia_dom_text_measurer measurer)
{
    app.text_engine = alia_dom_text_engine_create(measurer);
    char const* const family
        = "system-ui, -apple-system, \"Segoe UI\", "
          "Roboto, sans-serif";
    alia_typeface_id const body = alia_dom_text_engine_add_typeface(
        app.text_engine,
        app.ui,
        alia_dom_font{.family = family, .weight = 400, .italic = false});
    app.heading_typeface = alia_dom_text_engine_add_typeface(
        app.text_engine,
        app.ui,
        alia_dom_font{.family = family, .weight = 600, .italic = false});
    alia_ui_set_default_font(
        app.ui, ALIA_SURFACE_KIND_NATIVE, alia_font{body, 14.f});

    // The icon font is served alongside the demo. It's the web font that's
    // generated along with the stock MSDF atlas, so its variable axes are
    // already pinned to the atlas's values (see `shell/assets/ui_icons.yaml`),
    // and the weight here just describes it. Its fallback glyphs would be
    // meaningless, so icons stay hidden until it loads.
    alia_typeface_id const icons = alia_dom_text_engine_add_typeface(
        app.text_engine,
        app.ui,
        alia_dom_font{
            .family = "Material Symbols Outlined",
            .src = "fonts/material_symbols_outlined.ttf",
            .weight = 700,
            .italic = false,
            .display = ALIA_DOM_FONT_DISPLAY_BLOCK});
    alia_standard_icon_set(
        app.ui,
        ALIA_SURFACE_KIND_NATIVE,
        ALIA_STANDARD_ICON_CHECK,
        alia_icon{
            .typeface = icons,
            .codepoint = alia_font_material_symbols_outlined_icon_check});
}

bool
init_demo_app(dom_demo_app& app, alia_vec2i initial_size)
{
    app.ui_storage = alia_object_alloc(alia_ui_system_object_spec());
    if (!app.ui_storage)
        return false;

    app.ui = alia_ui_system_init(
        app.ui_storage,
        alia_ui_controller{.fn = demo_controller, .user_data = &app},
        initial_size,
        alia_memory_ops_system());
    if (!app.ui)
        return false;
    alia_ui_surface_set_dpi(app.ui, 96.f);

    app.driver_storage = alia_object_alloc(alia_dom_driver_object_spec());
    if (!app.driver_storage)
        return false;
    app.driver = alia_dom_driver_init(app.driver_storage);
    alia_dom_driver_attach(app.driver, app.ui);

    regenerate_demo_palette(app);
    return true;
}

void
destroy_demo_app(dom_demo_app& app)
{
#ifdef __EMSCRIPTEN__
    if (app.gl)
    {
        alia_gl_renderer_destroy(app.gl);
        app.gl = nullptr;
    }
    if (app.gl_storage)
    {
        alia_object_free(app.gl_storage);
        app.gl_storage = nullptr;
    }
    if (app.host)
    {
        alia_web_dom_host_destroy(app.host);
        app.host = nullptr;
    }
#endif
    if (app.driver)
    {
        alia_dom_driver_destroy(app.driver);
        app.driver = nullptr;
    }
    if (app.driver_storage)
    {
        alia_object_free(app.driver_storage);
        app.driver_storage = nullptr;
    }
    if (app.ui)
    {
        alia_ui_system_destroy(app.ui);
        app.ui = nullptr;
    }
    if (app.ui_storage)
    {
        alia_object_free(app.ui_storage);
        app.ui_storage = nullptr;
    }
    // The engine has to outlive the UI, since the UI releases its blocks.
    if (app.text_engine)
    {
        alia_dom_text_engine_destroy(app.text_engine);
        app.text_engine = nullptr;
    }
}

} // namespace

int
main(void)
{
    if (!init_demo_app(g_app, {960, 720}))
        return 1;

#ifdef __EMSCRIPTEN__
    g_app.host = alia_web_dom_host_create();
    // GPU surfaces are drawn with the GL renderer through a shared WebGL
    // context. Without WebGL 2, they're simply left blank.
    if (alia_web_dom_host_init_gpu(g_app.host))
    {
        g_app.gl_storage = alia_object_alloc(alia_gl_renderer_object_spec());
        g_app.gl = alia_gl_renderer_init(g_app.gl_storage);
        alia_gl_renderer_attach(g_app.gl, g_app.ui);
    }
    set_up_text(g_app, alia_web_text_measurer());
    alia_web_dom_host_config const cfg = {
        .ui = g_app.ui,
        .driver = g_app.driver,
        .text_engine = g_app.text_engine,
        .root_selector = "#app",
        .frame = {.fn = nullptr, .user_data = nullptr},
        .continuous = false,
    };
    alia_web_dom_host_run(g_app.host, &cfg);
    return 0;
#else
    // Native smoke mode: run two frames and print emitted DOM op counts.
    set_up_text(
        g_app,
        {.user = nullptr,
         .font_metrics = native_font_metrics,
         .measure = native_measure});
    alia_ui_system_update(g_app.ui);
    alia_ui_render(g_app.ui);
    size_t ops1 = 0;
    (void) alia_dom_driver_ops(g_app.driver, &ops1);
    alia_dom_driver_clear_ops(g_app.driver);

    alia_ui_system_update(g_app.ui);
    alia_ui_render(g_app.ui);
    size_t ops2 = 0;
    (void) alia_dom_driver_ops(g_app.driver, &ops2);
    std::printf(
        "alia_dom_demo native smoke: frame1=%zu ops, frame2=%zu ops\n",
        ops1,
        ops2);
    destroy_demo_app(g_app);
    return ops1 > 0 && ops2 == 0 ? 0 : 1;
#endif
}
