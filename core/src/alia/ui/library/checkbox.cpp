#include <alia/abi/ui/library.h>

#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/input/keyboard.h>
#include <alia/abi/ui/input/pointer.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/styling/paint.h>
#include <alia/impl/events.hpp>
#include <alia/impl/kernel/animation.hpp>
#include <alia/impl/ui/styling/color_program.hpp>
#include <alia/ui/animation.h>
#include <alia/ui/system/object.h>

using namespace alia::operators;

namespace alia {

struct checkbox_bit_layout
{
    click_flare_bit_layout click_flare;
};

struct checkbox_data
{
    bitpack<checkbox_bit_layout> bits;
    alia_keyboard_click_state keyboard_click_state_;
};

static inline alia_vec2f
checkbox_center(alia_box placement)
{
    return placement.min + placement.size * 0.5f;
}

static inline alia_box
checkbox_box(
    alia_ui_context* ctx,
    alia_box placement,
    alia_checkbox_resolved_style const* style)
{
    alia_vec2f const center = checkbox_center(placement);
    float const side = alia_px(ctx, style->box_size);
    return alia_box{
        alia_vec2f{center.x - side * 0.5f, center.y - side * 0.5f},
        alia_vec2f{side, side}};
}

static void
render_checkbox(
    alia_ui_context* ctx,
    alia_box placement,
    checkbox_data& data,
    bool checked,
    alia_interaction_status_t interaction_status,
    alia_checkbox_resolved_style const* style,
    alia_instance_id base_id)
{
    alia_vec2f const center = checkbox_center(placement);
    alia_box const box = checkbox_box(ctx, placement, style);

    bool const disabled
        = (interaction_status & ALIA_INTERACTION_STATUS_DISABLED) != 0;
    alia_checkbox_resolved_state_style const* state_style
        = checked ? &style->checked : &style->unchecked;
    alia_srgba8 const outline = alia_resolved_responsive_color_pick(
        &state_style->outline, interaction_status);
    alia_srgba8 const fill = alia_resolved_responsive_color_pick(
        &state_style->fill, interaction_status);

    alia_draw_box(
        ctx,
        {base_id, 0},
        alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
        box,
        {.fill_color = fill,
         .corner_radius = alia_px(ctx, style->box_corner_radius),
         .border_width = alia_px(ctx, style->border_width),
         .border_color = outline});

    if (!disabled)
    {
        alia_srgba8 flare_rgba = style->highlight;
        flare_rgba.a = 255;
        alia_srgb8 const flare_srgb
            = alia_srgb8_make(flare_rgba.r, flare_rgba.g, flare_rgba.b);
        // The flares use the parts after the checkbox's own (0 to 2).
        render_click_flares(
            ctx,
            ALIA_NESTED_BITPACK(data.bits, click_flare),
            interaction_status,
            center,
            flare_srgb,
            alia_draw_id_make(base_id, 3),
            alia_px(ctx, style->flare_radius));
    }

    static alia_animated_transition const transition
        = {alia_default_curve, milliseconds(160)};
    float checkmark_opacity = checked ? 1.f : 0.f;

    if (checkmark_opacity > 0.f)
    {
        alia_srgba8 checkmark_color = alia_resolved_responsive_color_pick(
            &style->checkmark, interaction_status);
        checkmark_color.a
            = uint8_t(float(checkmark_color.a) * checkmark_opacity);
        float const side = alia_px(ctx, style->checkmark_size);
        alia_box const checkmark_box
            = {{center.x - side * 0.5f, center.y - side * 0.5f}, {side, side}};
        alia_draw_standard_icon(
            ctx,
            alia_draw_id_make(base_id, 1),
            alia_z(ctx, ALIA_Z_PLANE_CONTENT),
            ALIA_STANDARD_ICON_CHECK,
            checkmark_box,
            checkmark_color);
    }

    if ((interaction_status
         & (ALIA_INTERACTION_STATUS_ACTIVE | ALIA_INTERACTION_STATUS_HOVERED))
        != 0)
    {
        alia_draw_circle(
            ctx,
            {base_id, 2},
            alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
            center,
            alia_px(ctx, style->highlight_radius),
            style->highlight,
            0.f);
    }
}

} // namespace alia

using namespace alia;
using namespace alia::color;

ALIA_EXTERN_C_BEGIN

void
alia_checkbox_style_generate(
    alia_checkbox_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    ALIA_ASSERT(out);
    ALIA_ASSERT(emitter);
    alia_style_seeds const s = seeds ? *seeds : alia_style_seeds_default();
    *out = alia_checkbox_style{};

    out->unchecked.outline = emit_responsive(
        emitter,
        {.rest = sample(neutral),
         .disabled = color_program_expr{}
                   | fade_var(surface, ALIA_STYLE_VAR_DISABLED_FADE, 1.f)});
    out->unchecked.fill
        = emit_responsive(emitter, {.rest = sample(surface) | set_alpha(0.f)});

    out->checked.outline = emit_responsive(
        emitter,
        {.rest = sample(primary),
         .disabled = color_program_expr{}
                   | fade_var(surface, ALIA_STYLE_VAR_DISABLED_FADE, 1.f)});
    out->checked.fill = emit_responsive(
        emitter,
        {.rest = sample(primary),
         .disabled = color_program_expr{}
                   | fade_var(surface, ALIA_STYLE_VAR_DISABLED_FADE, 1.f)});

    out->checkmark = emit_responsive(
        emitter,
        {.rest = sample(surface),
         .disabled = color_program_expr{}
                   | fade_var(surface, ALIA_STYLE_VAR_DISABLED_FADE, 1.f)});

    out->highlight
        = emit(emitter, highlight_var(primary, ALIA_STYLE_VAR_HIGHLIGHT_L));

    // Leaf is the box, with a little room around it. The hover halo paints
    // outside this box.
    out->layout_width = 28.f * s.scale;
    out->layout_height = 28.f * s.scale;
    out->box_size = 20.f * s.scale;
    out->box_corner_radius = 4.f * s.scale * s.roundness;
    out->border_width = 2.f * s.scale;
    out->checkmark_size = 14.f * s.scale;
    out->highlight_radius = 21.f * s.scale;
    out->flare_radius = 21.f * s.scale;

    out->steps = alia_color_program_emitter_steps(emitter);
}

void
alia_checkbox_style_resolve(
    alia_checkbox_resolved_style* out,
    alia_checkbox_style const* style,
    alia_palette const* palette,
    float const* vars)
{
    ALIA_ASSERT(out && style);
    auto resolve = [&](alia_responsive_color_program const& color) {
        return alia_responsive_color_program_resolve_states(
            palette, vars, style->steps, &color);
    };
    out->unchecked.outline = resolve(style->unchecked.outline);
    out->unchecked.fill = resolve(style->unchecked.fill);
    out->checked.outline = resolve(style->checked.outline);
    out->checked.fill = resolve(style->checked.fill);
    out->checkmark = resolve(style->checkmark);
    out->highlight = alia_color_program_resolve(
        palette, vars, style->steps, style->highlight);
    out->layout_width = style->layout_width;
    out->layout_height = style->layout_height;
    out->box_size = style->box_size;
    out->box_corner_radius = style->box_corner_radius;
    out->border_width = style->border_width;
    out->checkmark_size = style->checkmark_size;
    out->highlight_radius = style->highlight_radius;
    out->flare_radius = style->flare_radius;
}

alia_element_id
alia_checkbox(
    alia_ui_context* ctx,
    alia_bool_signal* value,
    alia_layout_flags_t layout_flags,
    alia_checkbox_resolved_style const* style)
{
    static constexpr alia_substrate_field_type checkbox_data_field
        = ALIA_FIELD_TYPE(
            checkbox_data,
            &alia_core_module,
            "checkbox_data",
            ALIA_SUBSTRATE_LIFETIME_ACTIVATION
                | ALIA_SUBSTRATE_ROLE_PRESENTATION | ALIA_SUBSTRATE_USES_ID);
    alia_substrate_field_use result = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &checkbox_data_field, ALIA_SITE(nullptr));
    checkbox_data* data = (checkbox_data*) result.ptr;
    if (alia_substrate_field_is_new(result))
    {
        new (data) checkbox_data{
            .bits = {0},
            .keyboard_click_state_ = {0},
        };
    }
    alia_element_id const id
        = alia_element_id_here(alia_ctx_kernel(ctx), result.id);

    if (!style)
        style = alia_checkbox_style_resolved_active(ctx);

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

    alia_box box = alia_layout_consume_box(ctx);

    bool const is_disabled
        = (value == nullptr) || ((value->flags & ALIA_SIGNAL_WRITABLE) == 0);
    bool const checked
        = (value != nullptr && (value->flags & ALIA_SIGNAL_READABLE) != 0)
            ? value->value
            : false;

    switch (category)
    {
        case ALIA_CATEGORY_INPUT: {
            if (is_disabled)
                break;

            if (alia_element_detect_click(ctx, id, ALIA_BUTTON_LEFT))
            {
                fire_click_flare(
                    ctx, ALIA_NESTED_BITPACK(data->bits, click_flare));
                value->value = !value->value;
                value->flags |= ALIA_SIGNAL_WRITTEN;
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
            render_checkbox(
                ctx,
                box,
                *data,
                checked,
                interaction_status,
                style,
                id.instance);
            break;
        }
    }

    return id;
}

ALIA_EXTERN_C_END
