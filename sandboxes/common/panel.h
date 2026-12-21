#pragma once

#include <alia/abi/kernel/routing.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/input/elements.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/abi/ui/old_styling/environment.h>

template<class Content>
void
concrete_panel(
    ui_context ctx,
    alia_z_index z_index,
    alia_srgb8 color,
    layout_flag_set flags,
    Content&& content)
{
    alia_box panel_box;
    alia_instance_id const id
        = alia_element_use_id(alia_ctx_kernel(ctx)).instance;
    column(ctx, report_box(panel_box), flags, [&]() {
        if (alia_is_draw_pass(ctx))
        {
            alia_draw_rounded_box(
                ctx,
                {id, 0},
                z_index,
                panel_box,
                alia_srgba8_from_srgb8(color),
                0.0f);
        }

        std::forward<Content>(content)();
    });
}

template<class Content, class LayoutMods>
void
panel(
    ui_context ctx,
    alia_z_index z_index,
    alia_srgb8 color,
    LayoutMods mods,
    Content&& content)
{
    apply_mods(ctx, mods, [&] {
        concrete_panel(
            ctx, z_index, color, FILL, std::forward<Content>(content));
    });
}

// Make an elevated version of the active palette active for `content`.
// (This is a sandbox stand-in for the C++ form of scoped palettes, which
// hasn't been designed yet.)
template<class Content>
void
with_elevated_palette(ui_context ctx, float delta_l, Content&& content)
{
    alia_palette_push_elevated(ctx, delta_l);
    struct pop_on_exit
    {
        ui_context ctx;
        ~pop_on_exit()
        {
            alia_palette_pop(ctx);
        }
    } const pop{ctx};
    std::forward<Content>(content)();
}

// Draw a panel that's raised one step above the active surface, with its
// contents colored by the elevated palette.
template<class Content>
void
raised_panel(ui_context ctx, layout_flag_set flags, Content&& content)
{
    with_elevated_palette(ctx, 0.075f, [&] {
        concrete_panel(
            ctx,
            0,
            alia_palette_color_srgb(
                alia_palette_active(ctx), ALIA_STYLE_COLOR_SURFACE),
            flags,
            std::forward<Content>(content));
    });
}
