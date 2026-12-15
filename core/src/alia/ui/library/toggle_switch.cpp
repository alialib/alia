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
#include <alia/ui/system/object.h>

using namespace alia::operators;

namespace alia {

struct toggle_switch_bit_layout
{
    click_flare_bit_layout click_flare;
    impl::transition_bitfield state_smoothing;
};

struct toggle_switch_data
{
    bitpack<toggle_switch_bit_layout> bits;
    alia_keyboard_click_state keyboard_click_state_;
};

static inline alia_vec2f
toggle_switch_content_origin(
    alia_ui_context* ctx,
    alia_box placement,
    alia_toggle_switch_resolved_style const* s)
{
    alia_vec2f const center = placement.min + placement.size * 0.5f;
    return center
         - alia_vec2f{
             alia_px(ctx, s->layout_width) * 0.5f,
             alia_px(ctx, s->layout_height) * 0.5f};
}

void
render_toggle_switch(
    alia_ui_context* ctx,
    alia_box placement,
    toggle_switch_data& data,
    bool state,
    alia_interaction_status_t interaction_status,
    alia_toggle_switch_resolved_style const* style,
    alia_instance_id base_id)
{
    alia_vec2f const toggle_switch_min
        = toggle_switch_content_origin(ctx, placement, style);
    float const layout_w = alia_px(ctx, style->layout_width);
    float const layout_h = alia_px(ctx, style->layout_height);
    float const track_w = alia_px(ctx, style->track_width);
    float const track_h = alia_px(ctx, style->track_height);
    float const track_corner = alia_px(
        ctx, style->track_corner_radius_fraction * style->track_height);
    float const dot_y = toggle_switch_min.y + layout_h * 0.5f;

    static alia_animated_transition const transition
        = {alia_default_curve, milliseconds(200)};
    float toggle_position = alia_transition_float(
        alia_ctx_kernel(ctx),
        &transition,
        ALIA_BITREF(data.bits, state_smoothing),
        state,
        1.f,
        0.f);

    float const dot_radius_logical = alia_lerp(
        style->dot_radius_off, style->dot_radius_on, toggle_position);
    float dot_radius = alia_px(ctx, dot_radius_logical);
    float const dot_x_logical = alia_lerp(
        style->dot_center_x_off, style->dot_center_x_on, toggle_position);

    alia_srgba8 const off_dot_rgba = alia_resolved_responsive_color_pick(
        &style->off_dot, interaction_status);
    alia_srgba8 const on_dot_rgba = alia_resolved_responsive_color_pick(
        &style->on_dot, interaction_status);
    alia_srgb8 const dot_color = alia_lerp_srgb8_via_oklch(
        alia_srgb8_make(off_dot_rgba.r, off_dot_rgba.g, off_dot_rgba.b),
        alia_srgb8_make(on_dot_rgba.r, on_dot_rgba.g, on_dot_rgba.b),
        toggle_position);

    alia_srgba8 const off_track_rgba = alia_resolved_responsive_color_pick(
        &style->off_track, interaction_status);
    alia_srgba8 const on_track_rgba = alia_resolved_responsive_color_pick(
        &style->on_track, interaction_status);
    alia_srgb8 const track_color = alia_lerp_srgb8_via_oklch(
        alia_srgb8_make(off_track_rgba.r, off_track_rgba.g, off_track_rgba.b),
        alia_srgb8_make(on_track_rgba.r, on_track_rgba.g, on_track_rgba.b),
        toggle_position);

    alia_vec2f const track_min{
        toggle_switch_min.x + (layout_w - track_w) * 0.5f,
        toggle_switch_min.y + (layout_h - track_h) * 0.5f};
    alia_draw_rounded_box(
        ctx,
        {base_id, 0},
        alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
        alia_box{track_min, alia_vec2f{track_w, track_h}},
        alia_srgba8_from_srgb8(track_color),
        track_corner);

    float const dot_center_x
        = toggle_switch_min.x + alia_px(ctx, dot_x_logical);
    alia_vec2f const dot_center{dot_center_x, dot_y};

    float const drop = alia_px(ctx, 1.f);
    alia_srgba8 const shadow
        = alia_srgba8_from_srgb8_alpha(dot_color, style->shadow_alpha);
    alia_draw_circle(
        ctx,
        {base_id, 1},
        alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
        alia_vec2f{dot_center.x + drop, dot_center.y + drop},
        dot_radius,
        shadow,
        alia_px(ctx, 2.f));

    alia_draw_circle(
        ctx,
        {base_id, 2},
        alia_z(ctx, ALIA_Z_PLANE_CONTENT),
        dot_center,
        dot_radius,
        alia_srgba8_from_srgb8(dot_color),
        0.f);

    if ((interaction_status
         & (ALIA_INTERACTION_STATUS_ACTIVE | ALIA_INTERACTION_STATUS_HOVERED))
        != 0)
    {
        alia_draw_circle(
            ctx,
            {base_id, 3},
            alia_z(ctx, ALIA_Z_PLANE_ACCENT),
            dot_center,
            alia_px(ctx, style->highlight_radius),
            style->highlight,
            0.f);
    }

    // The flares use the parts after the toggle switch's own (0 to 3).
    render_click_flares(
        ctx,
        ALIA_NESTED_BITPACK(data.bits, click_flare),
        interaction_status,
        dot_center,
        dot_color,
        alia_draw_id_make(base_id, 4),
        alia_px(ctx, style->flare_radius));
}

} // namespace alia

using namespace alia;
using namespace alia::color;

ALIA_EXTERN_C_BEGIN

void
alia_toggle_switch_style_generate(
    alia_toggle_switch_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    ALIA_ASSERT(out);
    ALIA_ASSERT(emitter);
    alia_style_seeds const s = seeds ? *seeds : alia_style_seeds_default();
    *out = alia_toggle_switch_style{};

    auto const disabled_fade
        = color_program_expr{}
        | fade_var(surface, ALIA_STYLE_VAR_DISABLED_FADE, 1.f);

    out->off_track = emit_responsive(
        emitter,
        {.rest = sample(neutral) | weaken(0.15f), .disabled = disabled_fade});
    out->on_track = emit_responsive(
        emitter,
        {.rest = sample(neutral) | weaken(0.1f), .disabled = disabled_fade});
    out->off_dot = emit_responsive(
        emitter,
        {.rest = sample(neutral) | strengthen(0.1f),
         .disabled = disabled_fade});
    out->on_dot = emit_responsive(
        emitter, {.rest = sample(primary), .disabled = disabled_fade});
    out->highlight
        = emit(emitter, highlight_var(primary, ALIA_STYLE_VAR_HIGHLIGHT_L));

    // The knob is larger than the track and hangs past its ends.
    out->layout_width = 52.f * s.scale;
    out->layout_height = 30.f * s.scale;
    out->track_width = 26.f * s.scale;
    out->track_height = 12.f * s.scale;
    // The track is always pill-shaped, whatever the roundness. A square track
    // with a round knob hanging past its ends looks wrong.
    out->track_corner_radius_fraction = 0.5f;
    out->dot_center_x_off = 16.f * s.scale;
    out->dot_center_x_on = 39.f * s.scale;
    out->dot_radius_off = 10.f * s.scale;
    out->dot_radius_on = 11.f * s.scale;
    out->highlight_radius = 17.f * s.scale;
    out->flare_radius = 17.f * s.scale;

    out->steps = alia_color_program_emitter_steps(emitter);
}

void
alia_toggle_switch_style_resolve(
    alia_toggle_switch_resolved_style* out,
    alia_toggle_switch_style const* style,
    alia_palette const* palette,
    float const* vars)
{
    ALIA_ASSERT(out && style);
    auto resolve = [&](alia_responsive_color_program const& color) {
        return alia_responsive_color_program_resolve_states(
            palette, vars, style->steps, &color);
    };
    out->off_track = resolve(style->off_track);
    out->on_track = resolve(style->on_track);
    out->off_dot = resolve(style->off_dot);
    out->on_dot = resolve(style->on_dot);
    out->highlight = alia_color_program_resolve(
        palette, vars, style->steps, style->highlight);
    out->shadow_alpha
        = (uint8_t) (alia_palette_overlay_alpha(
                         palette,
                         ALIA_STYLE_COLOR_TEXT,
                         vars[ALIA_STYLE_VAR_GLOW_L])
                         * 255.f
                     + 0.5f);
    out->layout_width = style->layout_width;
    out->layout_height = style->layout_height;
    out->track_width = style->track_width;
    out->track_height = style->track_height;
    out->track_corner_radius_fraction = style->track_corner_radius_fraction;
    out->dot_center_x_off = style->dot_center_x_off;
    out->dot_center_x_on = style->dot_center_x_on;
    out->dot_radius_off = style->dot_radius_off;
    out->dot_radius_on = style->dot_radius_on;
    out->highlight_radius = style->highlight_radius;
    out->flare_radius = style->flare_radius;
}

alia_element_id
alia_toggle_switch(
    alia_ui_context* ctx,
    alia_bool_signal* value,
    alia_layout_flags_t layout_flags,
    alia_toggle_switch_resolved_style const* style)
{
    // TODO: Use C++ API for this.
    static constexpr alia_substrate_field_type toggle_switch_data_field
        = ALIA_FIELD_TYPE(
            toggle_switch_data,
            &alia_core_module,
            "toggle_switch_data",
            ALIA_SUBSTRATE_LIFETIME_ACTIVATION
                | ALIA_SUBSTRATE_ROLE_PRESENTATION | ALIA_SUBSTRATE_USES_ID);
    alia_substrate_field_use result = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &toggle_switch_data_field, ALIA_SITE(nullptr));
    toggle_switch_data* data = (toggle_switch_data*) result.ptr;
    if (alia_substrate_field_is_new(result))
    {
        new (data) toggle_switch_data{
            .bits = {0},
            .keyboard_click_state_ = {0},
        };
    }
    alia_element_id const id
        = alia_element_id_here(alia_ctx_kernel(ctx), result.id);

    if (!style)
        style = alia_toggle_switch_style_resolved_active(ctx);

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

    bool const is_disabled = ((value->flags & ALIA_SIGNAL_WRITABLE) == 0);

    // TODO: Consider supporting tristate switches.
    bool const selected
        = ((value->flags & ALIA_SIGNAL_READABLE) != 0) ? value->value : false;

    alia_box const box = alia_layout_consume_box(ctx);

    switch (category)
    {
        case ALIA_CATEGORY_INPUT: {
            if (is_disabled)
                break;

            // TODO: Implement focus order.
            // alia_element_add_to_focus_order(ctx, id);

            if (alia_element_detect_click(ctx, id, ALIA_BUTTON_LEFT)
                // TODO: Implement space bar click.
                /*|| alia_element_detect_space_bar_click(
                    ctx, &data->keyboard_click_state_, id)*/)
            {
                // TODO: Fix mouse_button::LEFT
                fire_click_flare(
                    ctx, ALIA_NESTED_BITPACK(data->bits, click_flare));
                // TODO: Use signal utilities here.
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
                        // TODO: Expose click state properly.
                        | (data->keyboard_click_state_.state
                               ? ALIA_INTERACTION_STATUS_ACTIVE
                               : 0));
            render_toggle_switch(
                ctx,
                box,
                *data,
                selected,
                interaction_status,
                style,
                id.instance);
            break;
        }
    }
    return id;
}

ALIA_EXTERN_C_END
