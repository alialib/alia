#pragma once

bool
do_rect(
    ui_context ctx,
    alia_z_index z_index,
    alia_vec2f size,
    alia_srgb8 color,
    layout_flag_set flags)
{
    alia_element_id id = alia_element_use_id(alia_ctx_kernel(ctx));

    if (get_event_category(ctx) == ALIA_CATEGORY_REFRESH)
    {
        alia_layout_leaf_emit(
            ctx, alia_layout_content_metrics_make(size), raw_code(flags));
        return false;
    }

    alia_box box = alia_layout_consume_box(ctx);

    switch (get_event_category(ctx))
    {
        case ALIA_CATEGORY_INPUT: {
            if (alia_element_detect_click(ctx, id, ALIA_BUTTON_LEFT))
                return true;
            break;
        }

        case ALIA_CATEGORY_OUTPUT: {
            alia_element_box_region(
                ctx, id, &box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
            if (!alia_is_draw_pass(ctx))
                break;

            alia_interaction_status_t status
                = alia_element_get_interaction_status(ctx, id, 0);
            if (status & ALIA_INTERACTION_STATUS_HOVERED)
            {
                color = {0x00, 0x00, 0xff};
            }
            else if (status & ALIA_INTERACTION_STATUS_ACTIVE)
            {
                color = {0xff, 0x00, 0xff};
            }
            alia_draw_squircle(
                ctx,
                {id.instance, 0},
                z_index,
                box,
                box.size.x / 2,
                alia_srgba8_from_srgb8(color),
                alia_shape_style_solid());
            break;
        }
    }
    return false;
}

bool
do_rect_with_offset(
    ui_context ctx,
    alia_z_index z_index,
    alia_vec2f size,
    alia_srgb8 color,
    layout_flag_set flags,
    alia_vec2f offset)
{
    (void) offset;
    alia_element_id id = alia_element_use_id(alia_ctx_kernel(ctx));

    if (get_event_category(ctx) == ALIA_CATEGORY_REFRESH)
    {
        alia_layout_leaf_emit(
            ctx, alia_layout_content_metrics_make(size), raw_code(flags));
        return false;
    }

    alia_box box = alia_layout_consume_box(ctx);

    if (alia_is_draw_pass(ctx))
    {
        alia_draw_rounded_box(
            ctx,
            {id.instance, 0},
            z_index,
            box,
            alia_srgba8_from_srgb8(color),
            0.0f);
    }

    if (get_event_category(ctx) == ALIA_CATEGORY_INPUT)
    {
        (void) box;
    }
    return false;
}

template<class LayoutMods>
void
do_rect(
    ui_context ctx,
    alia_z_index z_index,
    alia_vec2f size,
    alia_rgba color,
    LayoutMods mods)
{
    apply_mods(ctx, mods, [&] { do_rect(ctx, z_index, size, color, FILL); });
}

#if 0

void
do_animated_rect(
    ui_context ctx,
    alia_z_index z_index,
    bool& initialized,
    alia_vec2f& offset,
    alia_vec2f size,
    alia_srgb8 color,
    layout_flag_set flags)
{
    placement_hook(ctx, FILL, [&](auto outer_placement) {
        inset(ctx, alia_edge_offsets{}, flags, [&]() {
            placement_hook(ctx, FILL, [&](auto inner_placement) {
                alia_vec2f inner_pos
                    = inner_placement.box.min - outer_placement.box.min;
                if (alia_is_draw_pass(ctx))
                {
                    if (!initialized)
                    {
                        offset = inner_pos;
                        initialized = true;
                    }
                    offset += (inner_pos - offset) * 0.1f;
                }
                do_rect_with_offset(
                    ctx, z_index, size, color, FILL, offset - inner_pos);
            });
        });
    });
}

#endif
