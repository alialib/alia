#pragma once

#include <alia/abi/kernel/routing.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/input/elements.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/ui/layout/api.hpp>

#include <algorithm>

template<class Content>
void
do_flow_panel(
    ui_context ctx,
    alia_z_index z_index,
    alia_edge_offsets offsets,
    alia_srgb8 color,
    Content&& content)
{
    alia_layout_edge_offsets_begin(ctx, offsets, ALIA_PROVIDE_BOX);

    alia_instance_id const base_id
        = alia_element_use_id(alia_ctx_kernel(ctx)).instance;

    if (!is_refresh_event(ctx))
    {
        alia_layout_box_array box_array = alia_layout_consume_box_array(ctx);
        if (alia_is_draw_pass(ctx))
        {
            for (int i = 0; i < box_array.count; ++i)
            {
                alia_draw_box(
                    ctx,
                    {base_id, (uint32_t) i},
                    z_index,
                    box_array.boxes[i],
                    {.fill_color = alia_srgba8_from_srgb8(color)});
            }
        }
    }

    std::forward<Content>(content)();

    alia_layout_edge_offsets_end(ctx);
}
