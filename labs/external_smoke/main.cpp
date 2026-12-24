// External-nest smoke: builds Alia via FetchContent (SOURCE_DIR) with
// ALIA_ENABLE_EXAMPLES=OFF, uses a font set of its own (Source Sans and the
// stock icons), and shows a checkbox (icon registry) plus labeled text.

#include <alia/platform/app.h>

#include <alia/abi/base/color.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/palette_generation.h>
#include <alia/abi/ui/old_styling/style_catalog.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/text.h>
#include <alia/base/color.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/signals/basic.hpp>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library.hpp>
#include <alia/ui/system/object.h>

#include "smoke_fonts.h"

using namespace alia;
using namespace alia::operators;

namespace {

alia_ui_system* the_system = nullptr;

alia_resolved_font body_font{};
alia_resolved_font heading_font{};

void
resolve_font(
    alia_ui_system* ui,
    alia_typeface_id typeface,
    float size,
    alia_resolved_font* out)
{
    alia_resolved_typeface const resolved
        = alia_typeface_resolve(ui, typeface);
    out->typeface = resolved;
    out->size = size;
    resolved.engine->vtable->get_font_metrics(
        resolved.engine, resolved.engine_handle, size, &out->metrics);
}

void
setup_demo_fonts(alia_app* app)
{
    alia_ui_system* ui = alia_app_ui(app);
    resolve_font(
        ui,
        alia_app_typeface(
            app, ALIA_SURFACE_KIND_GPU, smoke_fonts_source_sans_regular),
        16.f,
        &body_font);
    resolve_font(
        ui,
        alia_app_typeface(
            app, ALIA_SURFACE_KIND_GPU, smoke_fonts_source_sans_bold),
        20.f,
        &heading_font);
}

void
emit_text(
    ui_context ctx,
    char const* text,
    alia_resolved_font const* font,
    alia_srgba8 color)
{
    alia_text_style const style = {
        .font = font,
        .color = color,
    };
    alia_text(ctx, ALIA_DEFAULT_LAYOUT, alia_text_literal(text), &style);
}

void
the_ui(ui_context ctx)
{
    alia_srgba8 const ink = alia_palette_color_srgba(
        alia_palette_active(ctx), ALIA_STYLE_COLOR_TEXT);
    column(ctx, GROW | margin(24), [&] {
        emit_text(ctx, "External nest smoke", &heading_font, ink);

        emit_text(
            ctx,
            "Alia was pulled in with examples off. This app replaces the "
            "stock fonts with a font set that has Source Sans and the stock "
            "icons. The checkbox checkmark should still draw.",
            &body_font,
            ink);

        static bool checked = true;
        checkbox(ctx, ref(checked), "Stock check icon still works");
    });
}

void
the_controller(void* /*user_data*/, alia_ui_context* ctx)
{
    the_ui(ui_context{ctx});
}

} // namespace

int
main()
{
    alia_app_config const config = {
        .inner = {the_controller, nullptr},
        .shell =
            {
                // Its fonts come from the MSDF engine, so its content stays on a GPU
                // surface on the web.
                .gpu_content = true,
            },
        .continuous = false,
        .fonts = &smoke_fonts,
        .title = "Alia External Smoke",
        .window_state = alia_window_state_make(720, 480),
    };
    alia_app* const app = alia_app_create(&config);
    if (!app)
        return 1;

    the_system = alia_app_ui(app);

    setup_demo_fonts(app);

    alia_palette_spec spec;
    alia_palette_spec_init(&spec);
    alia_palette_spec_give(
        &spec,
        ALIA_STYLE_COLOR_PRIMARY,
        alia_oklch_from_srgb8(hex_color("94c1fd")),
        ALIA_PALETTE_GIVEN_H | ALIA_PALETTE_GIVEN_C);
    alia_palette palette = alia_ui_style_environment(the_system)->palette;
    alia_palette_complete(&palette, &spec);
    alia_ui_set_palette(the_system, &palette);
    alia_style_generate_defaults(the_system, nullptr);

    alia_app_run_loop(app);
#ifndef __EMSCRIPTEN__
    alia_app_destroy(app);
#endif
    return 0;
}
