#pragma once

#include <alia/abi/kernel/routing.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/input/elements.h>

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
    column(ctx, provide_box(panel_box), flags, [&]() {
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
