#include <alia/abi/ui/library.h>

#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/input/keyboard.h>
#include <alia/abi/ui/input/pointer.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/environment.h>

#include <alia/impl/events.hpp>
#include <alia/impl/kernel/animation.hpp>
#include <alia/impl/ui/styling/color_program.hpp>
#include <alia/ui/animation.h>

using namespace alia::operators;

namespace alia {

struct node_expander_bit_layout
{
    click_flare_bit_layout click_flare;
    impl::transition_bitfield state_smoothing;
};

struct node_expander_data
{
    bitpack<node_expander_bit_layout> bits;
    alia_keyboard_click_state keyboard_click_state_;
};

static inline alia_vec2f
node_expander_center(alia_box placement)
{
    return placement.min + placement.size * 0.5f;
}

static inline alia_box
node_expander_triangle_box(
    alia_ui_context* ctx,
    alia_box placement,
    alia_node_expander_resolved_style const* style)
{
    float const side = alia_px(ctx, style->triangle_side);
    alia_vec2f const center = node_expander_center(placement);
    return alia_box{
        alia_vec2f{center.x - side * 0.5f, center.y - side * 0.5f},
        alia_vec2f{side, side}};
}

static void
render_node_expander(
    alia_ui_context* ctx,
    alia_box placement,
    node_expander_data& data,
    bool expanded,
    alia_interaction_status_t interaction_status,
    alia_node_expander_resolved_style const* style,
    alia_instance_id base_id)
{

    bool const is_disabled
        = (interaction_status & ALIA_INTERACTION_STATUS_DISABLED) != 0;

    static alia_animated_transition const transition
        = {alia_default_curve, milliseconds(200)};
    float const rotation_degrees = alia_transition_float(
        alia_ctx_kernel(ctx),
        &transition,
        ALIA_BITREF(data.bits, state_smoothing),
        expanded,
        style->expanded_rotation_degrees,
        style->collapsed_rotation_degrees);

    alia_box const triangle_box
        = node_expander_triangle_box(ctx, placement, style);
    alia_vec2f const center = node_expander_center(placement);

    alia_srgba8 const triangle_rgba = alia_resolved_responsive_color_pick(
        &style->triangle, interaction_status);

    alia_draw_equilateral_triangle(
        ctx,
        {base_id, 0},
        alia_z(ctx, ALIA_Z_PLANE_CONTENT),
        triangle_box,
        triangle_rgba,
        rotation_degrees,
        alia_shape_style_solid());

    if (is_disabled)
        return;

    // highlight circle for hover/active states
    if ((interaction_status
         & (ALIA_INTERACTION_STATUS_ACTIVE | ALIA_INTERACTION_STATUS_HOVERED))
        != 0)
    {
        alia_draw_circle(
            ctx,
            {base_id, 1},
            alia_z(ctx, ALIA_Z_PLANE_ACCENT),
            center,
            alia_px(ctx, style->highlight_radius),
            style->highlight,
            0.f);
    }

    alia_srgba8 flare_rgba = style->highlight;
    flare_rgba.a = 255;
    alia_srgb8 const flare_srgb
        = alia_srgb8_make(flare_rgba.r, flare_rgba.g, flare_rgba.b);
    // The flares use the parts after the node expander's own (0 and 1).
    render_click_flares(
        ctx,
        ALIA_NESTED_BITPACK(data.bits, click_flare),
        interaction_status,
        center,
        flare_srgb,
        alia_draw_id_make(base_id, 2),
        alia_px(ctx, style->flare_radius));
}

} // namespace alia

using namespace alia;
using namespace alia::color;

ALIA_EXTERN_C_BEGIN

void
alia_node_expander_style_generate(
    alia_node_expander_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    ALIA_ASSERT(out);
    ALIA_ASSERT(emitter);
    alia_style_seeds const s = seeds ? *seeds : alia_style_seeds_default();
    *out = alia_node_expander_style{};

    out->triangle = emit_responsive(
        emitter,
        {.rest = sample(neutral),
         .disabled = color_program_expr{}
                   | fade_var(surface, ALIA_STYLE_VAR_DISABLED_FADE, 1.f)});
    out->highlight
        = emit(emitter, highlight_var(primary, ALIA_STYLE_VAR_HIGHLIGHT_L));

    // Leaf is the triangle, with a little room around it.
    out->layout_width = 24.f * s.scale;
    out->layout_height = 24.f * s.scale;
    out->triangle_side = 16.f * s.scale;
    // triangle "right" -> "down" rotation
    out->collapsed_rotation_degrees = 90.f;
    out->expanded_rotation_degrees = 180.f;
    out->highlight_radius = 16.f * s.scale;
    out->flare_radius = 16.f * s.scale;

    out->steps = alia_color_program_emitter_steps(emitter);
}

void
alia_node_expander_style_resolve(
    alia_node_expander_resolved_style* out,
    alia_node_expander_style const* style,
    alia_palette const* palette,
    float const* vars)
{
    ALIA_ASSERT(out && style);
    out->triangle = alia_responsive_color_program_resolve_states(
        palette, vars, style->steps, &style->triangle);
    out->highlight = alia_color_program_resolve(
        palette, vars, style->steps, style->highlight);
    out->layout_width = style->layout_width;
    out->layout_height = style->layout_height;
    out->triangle_side = style->triangle_side;
    out->collapsed_rotation_degrees = style->collapsed_rotation_degrees;
    out->expanded_rotation_degrees = style->expanded_rotation_degrees;
    out->highlight_radius = style->highlight_radius;
    out->flare_radius = style->flare_radius;
}

alia_element_id
alia_node_expander(
    alia_ui_context* ctx,
    alia_bool_signal* expanded,
    alia_layout_flags_t layout_flags,
    alia_node_expander_resolved_style const* style)
{
    static constexpr alia_substrate_field_type node_expander_data_field
        = ALIA_FIELD_TYPE(
            node_expander_data,
            &alia_core_module,
            "node_expander_data",
            ALIA_SUBSTRATE_LIFETIME_ACTIVATION
                | ALIA_SUBSTRATE_ROLE_PRESENTATION | ALIA_SUBSTRATE_USES_ID);
    alia_substrate_field_use result = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &node_expander_data_field, ALIA_SITE(nullptr));
    node_expander_data* data = (node_expander_data*) result.ptr;
    if (alia_substrate_field_is_new(result))
    {
        new (data) node_expander_data{
            .bits = {0},
            .keyboard_click_state_ = {0},
        };
    }

    alia_element_id const id
        = alia_element_id_here(alia_ctx_kernel(ctx), result.id);

    bool const is_disabled = (expanded == nullptr)
                          || ((expanded->flags & ALIA_SIGNAL_WRITABLE) == 0);

    if (!style)
        style = alia_node_expander_style_resolved_active(ctx);

    alia_event_category const category = get_event_category(*ctx);
    if (category == ALIA_CATEGORY_REFRESH)
    {
        alia_layout_leaf_emit(
            ctx,
            alia_layout_content_metrics_make(
                alia_vec2f{style->layout_width, style->layout_height}),
            layout_flags);
        return id;
    }

    alia_box const box = alia_layout_consume_box(ctx);

    // TODO: Consider supporting an indeterminate state.
    bool const expanded_state
        = (expanded != nullptr
           && (expanded->flags & ALIA_SIGNAL_READABLE) != 0)
            ? expanded->value
            : false;

    switch (category)
    {
        case ALIA_CATEGORY_INPUT: {
            if (is_disabled)
                break;

            alia_element_add_to_focus_order(ctx, id);

            // TODO: Handle keyboard input.
            if (alia_element_detect_click(ctx, id, ALIA_BUTTON_LEFT))
            {
                fire_click_flare(
                    ctx, ALIA_NESTED_BITPACK(data->bits, click_flare));
                expanded->value = !expanded->value;
                expanded->flags |= ALIA_SIGNAL_WRITTEN;
            }
            break;
        }

        case ALIA_CATEGORY_OUTPUT: {
            alia_element_box_region(
                ctx, id, &box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
            if (!alia_is_draw_pass(ctx))
                break;

            alia_interaction_status_t interaction_status
                = alia_element_get_interaction_status(
                    ctx,
                    id,
                    (is_disabled ? ALIA_INTERACTION_STATUS_DISABLED : 0)
                        | (data->keyboard_click_state_.state
                               ? ALIA_INTERACTION_STATUS_ACTIVE
                               : 0));
            render_node_expander(
                ctx,
                box,
                *data,
                expanded_state,
                interaction_status,
                style,
                id.instance);
            break;
        }
    }

    return id;
}

ALIA_EXTERN_C_END
