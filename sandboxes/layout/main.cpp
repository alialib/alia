#include <cstdio>

#include <alia/platform/app.h>

#include <alia/abi/base/color.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/drawing/targets.h>
#include <alia/abi/ui/events.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/system.h>
#include <alia/abi/ui/layout/utilities.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/palette_generation.h>
#include <alia/abi/ui/old_styling/style_catalog.h>
#include <alia/abi/ui/system/api.h>
#include <alia/base/color.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>
#include <alia/kernel/signals/basic.hpp>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library.hpp>
#include <alia/ui/system/object.h>

using namespace alia;
using namespace alia::operators;

static alia_srgb8 const primary_colors[] = {
    hex_color("94c1fd"),
    hex_color("#6f42c1"),
    hex_color("#a52e45"),
};
static int primary_index = 0;

alia_ui_system* the_system;

static float demo_spacing = 6.f;
static float content_magnification = 1.f;

#include "common/allocation_probe.h"
#include "common/demo_text.hpp"
#include "common/panel.h"
#include "flow_panel.h"
#include "rect.h"

char const* lorem_ipsum
    = "Lorem ipsum dolor sit amet, consectetur adipiscing elit. Proin sed "
      "dictum massa. Maecenas et euismod lorem, ut dapibus eros. Nam maximus, "
      "purus vitae mollis ornare, tortor justo posuere neque, at lacinia ante "
      "metus eget diam.\n\nAenean sit amet posuere metus. In hac habitasse "
      "platea dictumst. Nam sed turpis ultricies tellus auctor egestas. Ut "
      "laoreet nisi nisi, id posuere tortor tincidunt a. Pellentesque "
      "placerat vulputate massa at semper. Fusce malesuada porttitor enim "
      "dignissim viverra. In aliquam, odio nec sagittis elementum, elit enim "
      "auctor turpis, sit amet volutpat enim massa ac orci. Maecenas iaculis, "
      "ex at pulvinar volutpat, ligula nulla pellentesque tellus, vel aliquam "
      "nunc dolor eu risus.";

template<class Content>
void
with_spacing(ui_context ctx, float spacing, Content&& content)
{
    alia_spacing_push(ctx, spacing);
    content();
    alia_spacing_pop(ctx);
}

void
do_heading(ui_context ctx, char const* text)
{
    demo_text(ctx, text, &demo_get_fonts(ctx).heading_18, DEMO_INK_STRONG);
}

void
do_subheading(ui_context ctx, char const* text)
{
    demo_text(ctx, text, &demo_get_fonts(ctx).heading_14, DEMO_INK_EMPHASIS);
}

void
do_draw_target_demo(ui_context ctx)
{
    do_subheading(ctx, "Draw Target");

    static alia_draw_target_id target = ALIA_DRAW_TARGET_PRIMARY;
    if (target == ALIA_DRAW_TARGET_PRIMARY && alia_ctx_system(ctx))
        target = alia_draw_target_create(alia_ctx_system(ctx));

    alia_instance_id const base_id
        = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));

    alia_vec2f const size{160.f, 96.f};
    if (get_event_category(ctx) == ALIA_CATEGORY_REFRESH)
    {
        alia_layout_leaf_emit(ctx, alia_layout_content_metrics_make(size), 0);
        return;
    }

    alia_box const box = alia_layout_consume_box(ctx);
    if (!alia_is_draw_pass(ctx))
        return;
    if (box.size.x < 1.f || box.size.y < 1.f)
        return;

    if (target == ALIA_DRAW_TARGET_PRIMARY)
    {
        alia_draw_rounded_box(
            ctx, {base_id, 0}, 0, box, alia_srgba8{220, 40, 40, 255}, 12.f);
        return;
    }

    alia_draw_target_begin(ctx, target, box.size);
    alia_draw_rounded_box(
        ctx,
        {base_id, 1},
        0,
        {{0.f, 0.f}, box.size},
        alia_srgba8{40, 40, 255, 255},
        12.f);
    alia_draw_rounded_box(
        ctx,
        {base_id, 2},
        1,
        {{20.f, 20.f}, {box.size.x - 40.f, box.size.y - 40.f}},
        alia_srgba8{255, 255, 255, 220},
        8.f);
    alia_draw_target_end(ctx);

    alia_draw_target(ctx, {base_id, 3}, 2, target, box, 0.85f);
}

void
do_controls(ui_context ctx)
{
    do_heading(ctx, "GEOMETRY");

    do_subheading(ctx, "Spacing");
    slider(ctx, ref(demo_spacing), 0.0, 24.0, 1.0);

    do_subheading(ctx, "Magnification");
    slider(ctx, ref(content_magnification), 0.25, 3.0, 0.001);
}

void
do_content(ui_context ctx, layout_options layout = {})
{
    column(ctx, layout, [&]() {
        do_heading(ctx, "GAPS");
        {
            static float x_gap = 5.f, y_gap = 5.f;
            slider(ctx, ref(x_gap), 0.0, 200.0, 0.1);
            slider(ctx, ref(y_gap), 0.0, 200.0, 0.1);
            column(ctx, alia::gap(y_gap), margin(8.f), [&]() {
                block_flow(ctx, alia::gap(x_gap), [&]() {
                    for (int i = 0; i < 60; ++i)
                    {
                        do_rect(
                            ctx,
                            0,
                            {72, 72},
                            alia_srgb8{
                                uint8_t(0xff * float(i) / 60.f),
                                uint8_t(0xff * 0.1f),
                                uint8_t(0xff * (1.0f - float(i) / 60.f))},
                            CENTER);
                    }
                });
                do_rect(
                    ctx,
                    0,
                    {72, 72},
                    alia_srgb8{uint8_t(0xff), uint8_t(0xff), uint8_t(0xff)},
                    CENTER);
                for (int i = 0; i < 1; ++i)
                {
                    row(ctx, alia::gap(x_gap), [&]() {
                        for (int j = 0; j < 10; ++j)
                        {
                            do_rect(
                                ctx,
                                0,
                                {72, 72},
                                alia_srgb8{
                                    uint8_t(0xff * float(i) / 10.f),
                                    uint8_t(0xff * 0.1f),
                                    uint8_t(0xff * (1.0f - float(i) / 10.f))},
                                CENTER);
                        }
                    });
                }
            });
        }
        do_heading(ctx, "");
        do_heading(ctx, "TEXT");
        flow(ctx, FILL, [&]() {
            demo_text(
                ctx, lorem_ipsum, &demo_get_fonts(ctx).body_14, DEMO_INK_BODY);
            demo_text(
                ctx,
                lorem_ipsum,
                &demo_get_fonts(ctx).heading_14,
                DEMO_INK_BODY);
            demo_text(
                ctx, lorem_ipsum, &demo_get_fonts(ctx).body_14, DEMO_INK_BODY);
        });
        do_heading(ctx, "FLOW PANEL");
        {
            static float gap = 5.f, line_gap = 5.f, minimum_line_height = 5.f;
            slider(ctx, ref(gap), 0.0, 200.0, 0.1);
            slider(ctx, ref(line_gap), 0.0, 200.0, 0.1);
            slider(ctx, ref(minimum_line_height), 0.0, 200.0, 0.1);
            // (Within the flow, MSVC takes `gap` for the layout option.)
            float const panel_gap = gap;
            flow(
                ctx,
                alia::gap(gap) | alia::line_gap(line_gap)
                    | alia::minimum_line_height(minimum_line_height),
                [&]() {
                    demo_text(
                        ctx,
                        lorem_ipsum,
                        &demo_get_fonts(ctx).body_14,
                        DEMO_INK_BODY);
                    demo_text(
                        ctx,
                        lorem_ipsum,
                        &demo_get_fonts(ctx).body_14,
                        DEMO_INK_BODY);
                    flow(
                        ctx,
                        alia::line_gap(40.f) | alia::minimum_line_height(40.f),
                        [&]() {
                            demo_text(
                                ctx,
                                "Nested flow (40px line gap and minimum line "
                                "height). "
                                "These lines should be more spaced than the "
                                "outer flow when the outer sliders are low.",
                                &demo_get_fonts(ctx).body_14,
                                DEMO_INK_MUTED);
                        });
                    do_flow_panel(
                        ctx,
                        0,
                        alia_edge_offsets_make_uniform(8.f),
                        panel_gap,
                        demo_accent_wash(ctx),
                        [&]() {
                            alia_srgba8 const on_wash
                                = demo_on_accent_wash(ctx);
                            demo_text(
                                ctx,
                                "Panel text A.",
                                &demo_get_fonts(ctx).body_14,
                                on_wash);
                            demo_text(
                                ctx,
                                "Panel text B (gap from outer flow slider).",
                                &demo_get_fonts(ctx).body_14,
                                on_wash);
                        });
                });
        }
    });
}

void
the_demo(ui_context ctx)
{
    with_spacing(ctx, 0, [&] {
        row(ctx, GROW, [&]() {
            raised_panel(ctx, FILL, [&]() {
                with_spacing(ctx, 6, [&] {
                    column(ctx, margin(40), [&]() { do_controls(ctx); });
                });
            });
            with_spacing(ctx, demo_spacing, [&] {
                concrete_panel(ctx, 0, demo_surface(ctx), GROW, [&]() {
                    column(ctx, GROW, [&]() {
                        scroll_view(ctx, GROW, [&]() {
                            alia_geometry_push_scale(
                                ctx, content_magnification);
                            do_content(ctx, margin(40));
                            alia_geometry_pop_scale(ctx);
                        });
                    });
                });
            });
        });
    });
}

static void
the_demo_controller(void* user_data, alia_ui_context* ctx)
{
    (void) user_data;
    the_demo(ui_context{ctx});
}

void
update(alia_app* app)
{
    AllocProbeResult result
        = probe_allocations([&]() { alia_app_shell_frame(app); });
    (void) result;
}

static void
app_frame(void* /*user_data*/, alia_app* app)
{
    update(app);
}

int
main()
{
    alia_app_config const config = {
        .inner = {the_demo_controller, nullptr},
        .shell = {
            // Its fonts come from the MSDF engine, so its content stays on a GPU
            // surface on the web.
            .gpu_content = true,
            .show_pass_overlay = true,
        },
        .frame = {app_frame, nullptr},
        .continuous = false,
        .record_passes = true,
        .title = "Alia Layout Sandbox",
        .window_state = alia_window_state_make(1200, 1200),
    };
    alia_app* const app = alia_app_create(&config);
    if (!app)
        return 1;

    static bool light_theme = false;
    the_system = alia_app_ui(app);

    demo_setup_fonts(app);

    static bool theme_initialized = false;
    if (!theme_initialized)
    {
        alia_palette_spec spec;
        alia_palette_spec_init(&spec);
        spec.lightness = light_theme ? ALIA_LIGHTNESS_HINT_LIGHT
                                     : ALIA_LIGHTNESS_HINT_DARK;
        alia_palette_spec_give(
            &spec,
            ALIA_STYLE_COLOR_PRIMARY,
            alia_oklch_from_srgb8(primary_colors[primary_index]),
            ALIA_PALETTE_GIVEN_H | ALIA_PALETTE_GIVEN_C);
        alia_palette palette = alia_ui_style_environment(the_system)->palette;
        alia_palette_complete(&palette, &spec);
        alia_ui_set_palette(the_system, &palette);
        alia_style_generate_defaults(the_system, nullptr);
        theme_initialized = true;
    }

    alia_app_run_loop(app);
#ifndef __EMSCRIPTEN__
    alia_app_destroy(app);
#endif
    return 0;
}
