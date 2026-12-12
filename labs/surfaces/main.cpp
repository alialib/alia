// This example builds from a single source for the desktop and the web. On
// the desktop, it runs in a window whose root surface is a GPU surface. On the
// web, it runs on the DOM host, so most of it is made of DOM elements, while
// one card is an embedded GPU surface (a canvas). Its text and icons use the
// shell's stock fonts, which look the same on both kinds of surface.

#include <alia/abi/base/color.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/styling/palette_generation.h>
#include <alia/abi/ui/styling/style_catalog.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/base/color.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/actions/basic.hpp>
#include <alia/kernel/actions/operators.hpp>
#include <alia/kernel/macros.hpp>
#include <alia/kernel/signals/basic.hpp>
#include <alia/kernel/signals/lambdas.hpp>
#include <alia/kernel/signals/state.hpp>
#include <alia/platform/app.h>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library.hpp>
#include <alia/ui/text.hpp>

#include <cstdio>
#include <numbers>
#include <utility>

using namespace alia;
using namespace alia::operators;

namespace {

struct demo_app
{
    alia_app* app = nullptr;
    alia_ui_system* ui = nullptr;
    bool dark_mode = true;
    float hue_deg = 215.f;
};

static demo_app g_app{};

void
regenerate_demo_palette(demo_app& app)
{
    alia_palette_spec spec;
    alia_palette_spec_init(&spec);
    spec.lightness
        = app.dark_mode ? ALIA_LIGHTNESS_HINT_DARK : ALIA_LIGHTNESS_HINT_LIGHT;
    alia_oklch hue{};
    hue.h = app.hue_deg * std::numbers::pi_v<float> / 180.f;
    alia_palette_spec_give(
        &spec, ALIA_STYLE_COLOR_PRIMARY, hue, ALIA_PALETTE_GIVEN_H);
    alia_palette palette = alia_ui_style_environment(app.ui)->palette;
    alia_palette_complete(&palette, &spec);
    alia_ui_set_palette(app.ui, &palette);
}

// Set the seed hue of `app` and regenerate its palette. Like the palette
// setter, this runs between passes (from the controls' actions).
void
set_demo_hue(demo_app& app, float hue_deg)
{
    app.hue_deg = hue_deg;
    regenerate_demo_palette(app);
}

// Draw a rounded color card with a subtle border as a backdrop for `body`,
// which is laid out in a column inset by `padding`.
template<class Content>
void
padded_card(
    ui_context ctx,
    alia_srgba8 fill,
    alia_srgba8 border,
    float radius,
    float padding,
    Content&& body)
{
    alia_instance_id const card_id
        = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    alia_layout_box_reader_begin(ctx);
    if (!is_refresh_event(*ctx))
    {
        alia_box const box = alia_layout_consume_box(ctx);
        if (alia_is_draw_pass(ctx))
        {
            alia_draw_box(
                ctx,
                {card_id, 0},
                alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                box,
                {.fill_color = fill,
                 .corner_radius = radius,
                 .border_width = 1.f,
                 .border_color = border});
        }
    }
    alia_layout_inset_begin(
        ctx, alia_edge_offsets_make_uniform(padding), ALIA_FILL_X);
    alia_layout_column_begin(ctx, ALIA_FILL_X, 10.f);

    body();

    alia_layout_column_end(ctx);
    alia_layout_inset_end(ctx);
    alia_layout_box_reader_end(ctx);
}

// Draw a card as a container backdrop.
template<class Content>
void
card_panel(
    ui_context ctx,
    alia_srgba8 fill,
    alia_srgba8 border,
    float radius,
    Content&& body)
{
    padded_card(ctx, fill, border, radius, 16.f, std::forward<Content>(body));
}

// Emit a colored swatch pill leaf (useful without a text engine).
void
color_pill(ui_context ctx, alia_vec2f size, alia_srgba8 fill, float radius)
{
    alia_instance_id const id
        = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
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
    alia_nested_surface_begin(ctx, ALIA_SURFACE_KIND_GPU);
    padded_card(
        ctx, fill, border, radius, 12.f, std::forward<Content>(content));
    alia_nested_surface_end(ctx);
}

// Emit `label` as a card heading (in the shell's bold typeface for whichever
// kind of surface the heading is on).
void
heading(ui_context ctx, char const* label)
{
    alia_typeface_id const typeface = alia_shell_current_typeface(
        alia_app_shell(g_app.app), ctx, ALIA_SHELL_TYPEFACE_SANS_BOLD);
    alia_text_style const style = {
        .font = alia_resolve_font(
            ctx, alia_font{.typeface = typeface, .size = 16.f}),
        .color = alia_text_color_active(ctx),
    };
    text(ctx, alia_text_literal(label), &style);
}

void
demo_controller(void* user, alia_ui_context* raw_ctx)
{
    auto& app = *static_cast<demo_app*>(user);
    ui_context ctx{raw_ctx};

    alia_palette const& pal = alia_ui_style_environment(app.ui)->palette;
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

    auto expanded = use_state(ctx, true);
    auto toggle_a = use_state(ctx, true);
    auto toggle_b = use_state(ctx, false);
    auto check_a = use_state(ctx, true);
    auto check_b = use_state(ctx, false);
    auto radio_sel = use_state(ctx, 0);
    auto bar_level = use_state(ctx, 65.0);
    // The theme controls are bound to the app's theme, and their writes run
    // after the pass, so they can set the palette directly.
    demo_app* const a = &app;
    auto dark_mode = lambda_binding(
        [a] { return a->dark_mode; },
        [a](bool value) {
            a->dark_mode = value;
            regenerate_demo_palette(*a);
        });
    auto hue = lambda_binding(
        [a] { return double(a->hue_deg); },
        [a](double value) { set_demo_hue(*a, float(value)); });

    column(ctx, GROW, [&] {
        alia_edge_offsets const outer_pad
            = alia_edge_offsets_make_uniform(20.f);
        alia_layout_inset_begin(raw_ctx, outer_pad, ALIA_GROW);

        scroll_view(ctx, SCROLL_VIEW_Y, GROW, [&] {
            column(ctx, gap(14.f), FILL_X, [&] {
                // Top toolbar card: theme toggle, preset hue buttons, OKLCH
                // hue slider.
                card_panel(ctx, card_surface, card_border, 12.f, [&] {
                    heading(ctx, "Theme and color");
                    row(ctx, gap(12.f), FILL_X, [&] {
                        toggle_switch(ctx, dark_mode, CENTER_Y);

                        button(
                            ctx,
                            callback([a] { set_demo_hue(*a, 215.f); }),
                            CENTER_Y,
                            button_variant{.chrome = button_chrome::filled},
                            [&] {
                                color_pill(
                                    ctx, {28.f, 10.f}, primary_col, 5.f);
                            });

                        button(
                            ctx,
                            callback([a] { set_demo_hue(*a, 340.f); }),
                            CENTER_Y,
                            button_variant{.chrome = button_chrome::outline},
                            [&] {
                                color_pill(
                                    ctx, {28.f, 10.f}, secondary_col, 5.f);
                            });

                        button(
                            ctx,
                            callback([a] { set_demo_hue(*a, 145.f); }),
                            CENTER_Y,
                            button_variant{.chrome = button_chrome::gradient},
                            [&] {
                                color_pill(
                                    ctx, {28.f, 10.f}, tertiary_col, 5.f);
                            });
                    });

                    slider(ctx, hue, 0.0, 360.0, 1.0, FILL_X);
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
                    // On the web, this heading is drawn by the MSDF engine
                    // rather than the browser, but it's in the same font.
                    heading(ctx, "Embedded GPU surface");
                    row(ctx, gap(12.f), FILL_X, [&] {
                        toggle_switch(ctx, toggle_b, CENTER_Y);
                        slider(
                            ctx, bar_level, 0.0, 100.0, 0.5, GROW | CENTER_Y);
                    });
                    alia_layout_min_size_begin(raw_ctx, {0.f, 140.f});
                    scroll_view(ctx, SCROLL_VIEW_Y, FILL_X, [&] {
                        column(ctx, gap(8.f), FILL_X, [&] {
                            static alia_substrate_block_type_slot gpu_row_slot
                                = {};
                            for (int i = 0; i < 8; ++i)
                            {
                                alia_substrate_anchor* row_anchor
                                    = alia_substrate_use_anchor(
                                        alia_ctx_kernel(raw_ctx),
                                        ALIA_SITE(nullptr));
                                alia_substrate_begin_block(
                                    alia_ctx_kernel(raw_ctx),
                                    row_anchor,
                                    &gpu_row_slot,
                                    ALIA_SITE("GPU row"));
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
                                alia_substrate_end_block(
                                    alia_ctx_kernel(raw_ctx));
                            }
                        });
                    });
                    alia_layout_min_size_end(raw_ctx);
                });

                // Repeating cards inside the scroll view, so that native
                // browser scrolling and scrolled hit testing are testable.
                static alia_substrate_block_type_slot row_card_slot = {};
                for (int i = 0; i < 12; ++i)
                {
                    alia_substrate_anchor* row_anchor
                        = alia_substrate_use_anchor(
                            alia_ctx_kernel(raw_ctx), ALIA_SITE(nullptr));
                    alia_substrate_begin_block(
                        alia_ctx_kernel(raw_ctx),
                        row_anchor,
                        &row_card_slot,
                        ALIA_SITE("row card"));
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
                    alia_substrate_end_block(alia_ctx_kernel(raw_ctx));
                }
            });
        });

        alia_layout_inset_end(raw_ctx);
    });
}

} // namespace

int
main()
{
    alia_app_config const config = {
        .inner = {demo_controller, &g_app},
        .continuous = false,
        .title = "Alia Surfaces Demo",
        .window_state = alia_window_state_make(960, 720),
    };
    g_app.app = alia_app_create(&config);
    if (!g_app.app)
        return 1;
    g_app.ui = alia_app_ui(g_app.app);

    regenerate_demo_palette(g_app);

    alia_app_run_loop(g_app.app);
#ifndef __EMSCRIPTEN__
    alia_app_destroy(g_app.app);
#endif
    return 0;
}
