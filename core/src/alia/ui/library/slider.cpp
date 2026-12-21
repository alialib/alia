#include <alia/abi/ui/library.h>

#include <alia/abi/kernel/routing.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/input/keyboard.h>
#include <alia/abi/ui/input/pointer.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/old_styling/color_program.hpp>
#include <alia/ui/system/object.h>

#include <cmath>
#include <cstdint>

namespace alia {

static inline float
left_pad(alia_ui_context* ctx, alia_slider_resolved_style const* s)
{
    return alia_px(ctx, s->thumb_radius);
}

static inline float
right_pad(alia_ui_context* ctx, alia_slider_resolved_style const* s)
{
    return alia_px(ctx, s->thumb_radius);
}

static double
round_and_clamp(double x, double min_v, double max_v, double step)
{
    double clamped = x;
    if (clamped < min_v)
        clamped = min_v;
    else if (clamped > max_v)
        clamped = max_v;
    if (step != 0)
    {
        return std::floor((clamped - min_v) / step + 0.5) * step + min_v;
    }
    return clamped;
}

// Returns (max - min) / usable_track_length_in_pixels.
static double
get_values_per_pixel(
    alia_box const& box,
    unsigned axis,
    alia_ui_context* ctx,
    alia_slider_resolved_style const* s,
    double minimum,
    double maximum)
{
    float const usable = (axis ? box.size.y : box.size.x) - left_pad(ctx, s)
                       - right_pad(ctx, s) - 1.f;
    if (usable <= 0.f || maximum == minimum)
        return 0.;
    return (maximum - minimum) / double(usable);
}

static alia_vec2f
get_track_min(
    alia_box const& box,
    unsigned axis,
    alia_ui_context* ctx,
    alia_slider_resolved_style const* s)
{
    float const track_w
        = axis == 0 ? (box.size.x - left_pad(ctx, s) - right_pad(ctx, s))
                    : alia_px(ctx, s->track_thickness);
    float const track_h
        = axis == 1 ? (box.size.y - left_pad(ctx, s) - right_pad(ctx, s))
                    : alia_px(ctx, s->track_thickness);
    alia_vec2f min = box.min;
    if (axis == 0)
    {
        min.x += left_pad(ctx, s);
        min.y += (box.size.y - track_h) * 0.5f;
    }
    else
    {
        min.y += left_pad(ctx, s);
        min.x += (box.size.x - track_w) * 0.5f;
    }
    return min;
}

static alia_vec2f
get_track_size(
    alia_box const& box,
    unsigned axis,
    alia_ui_context* ctx,
    alia_slider_resolved_style const* s)
{
    float const len
        = axis == 0 ? (box.size.x - left_pad(ctx, s) - right_pad(ctx, s))
                    : (box.size.y - left_pad(ctx, s) - right_pad(ctx, s));
    float const thick = alia_px(ctx, s->track_thickness);
    if (axis == 0)
        return {len, thick};
    return {thick, len};
}

static alia_vec2f
get_thumb_center(
    alia_box const& box,
    unsigned axis,
    alia_ui_context* ctx,
    alia_slider_resolved_style const* s,
    double minimum,
    double maximum,
    double value)
{
    double const vpp
        = get_values_per_pixel(box, axis, ctx, s, minimum, maximum);
    float const pad = left_pad(ctx, s);
    alia_vec2f center;
    if (axis == 0)
    {
        center.y = box.min.y + box.size.y * 0.5f;
        center.x = vpp <= 0. ? box.min.x + pad
                             : static_cast<float>(
                                   box.min.x + pad + (value - minimum) / vpp);
    }
    else
    {
        center.x = box.min.x + box.size.x * 0.5f;
        center.y = vpp <= 0. ? box.min.y + pad
                             : static_cast<float>(
                                   box.min.y + pad + (value - minimum) / vpp);
    }
    return center;
}

static alia_box
get_thumb_region(
    alia_box const& box,
    unsigned axis,
    alia_ui_context* ctx,
    alia_slider_resolved_style const* s,
    double minimum,
    double maximum,
    double value)
{
    alia_vec2f const c
        = get_thumb_center(box, axis, ctx, s, minimum, maximum, value);
    float const r = alia_px(ctx, s->thumb_radius) * 1.25f;
    return {{c.x - r, c.y - r}, {2 * r, 2 * r}};
}

static void
render_slider(
    alia_ui_context* ctx,
    alia_box box,
    unsigned axis,
    alia_slider_resolved_style const* s,
    double minimum,
    double maximum,
    double value,
    alia_interaction_status_t thumb_status,
    alia_instance_id base_id)
{
    alia_vec2f const track_min = get_track_min(box, axis, ctx, s);
    alia_vec2f const track_size = get_track_size(box, axis, ctx, s);
    alia_box const track_box{track_min, track_size};

    float const track_radius = alia_px(ctx, s->track_thickness) * 0.5f;
    alia_srgba8 const track_rgba
        = alia_resolved_responsive_color_pick(&s->track_color, thumb_status);

    alia_draw_rounded_box(
        ctx,
        {base_id, 0},
        alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
        track_box,
        track_rgba,
        track_radius);

    alia_vec2f const thumb_center
        = get_thumb_center(box, axis, ctx, s, minimum, maximum, value);

    float const fill_len = axis == 0 ? (thumb_center.x - track_min.x)
                                     : (thumb_center.y - track_min.y);
    if (fill_len > 0.5f)
    {
        alia_box fill_box = track_box;
        if (axis == 0)
            fill_box.size.x = fill_len;
        else
            fill_box.size.y = fill_len;
        alia_draw_rounded_box(
            ctx,
            {base_id, 1},
            alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
            fill_box,
            alia_resolved_responsive_color_pick(&s->track_fill, thumb_status),
            track_radius);
    }
    alia_srgba8 const thumb_rgba
        = alia_resolved_responsive_color_pick(&s->thumb_color, thumb_status);

    float const thumb_r = alia_px(ctx, s->thumb_radius);
    float const drop = alia_px(ctx, 1.f);
    alia_srgba8 shadow = thumb_rgba;
    shadow.a = s->shadow_alpha;
    alia_draw_circle(
        ctx,
        {base_id, 2},
        alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
        alia_vec2f{thumb_center.x + drop, thumb_center.y + drop},
        thumb_r,
        shadow,
        alia_px(ctx, 4.f));

    alia_draw_circle(
        ctx,
        {base_id, 3},
        alia_z(ctx, ALIA_Z_PLANE_CONTENT),
        thumb_center,
        thumb_r,
        thumb_rgba,
        0.f);

    if ((thumb_status
         & (ALIA_INTERACTION_STATUS_ACTIVE | ALIA_INTERACTION_STATUS_HOVERED))
        != 0)
    {
        alia_draw_circle(
            ctx,
            {base_id, 4},
            alia_z(ctx, ALIA_Z_PLANE_ACCENT),
            thumb_center,
            alia_px(ctx, s->highlight_radius),
            s->highlight,
            0.f);
    }

    // TODO: Draw focus
    // if (thumb_state & WIDGET_FOCUSED)
    // {
    //     draw_focus_rect(
    //         ctx,
    //         data.focus_rendering,
    //         data.layout_node.assignment().region);
    // }
}

} // namespace alia

using namespace alia;
using namespace alia::color;

ALIA_EXTERN_C_BEGIN

void
alia_slider_style_generate(
    alia_slider_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    ALIA_ASSERT(out);
    ALIA_ASSERT(emitter);
    alia_style_seeds const s = seeds ? *seeds : alia_style_seeds_default();
    *out = alia_slider_style{};

    auto const disabled_fade
        = color_program_expr{}
        | fade_var(surface, ALIA_STYLE_VAR_DISABLED_FADE, 0.08f);

    out->track_color = emit_responsive(
        emitter,
        {.rest = sample(neutral) | weaken(0.1f), .disabled = disabled_fade});
    out->track_fill = emit_responsive(
        emitter, {.rest = sample(primary), .disabled = disabled_fade});
    out->thumb_color = emit_responsive(
        emitter, {.rest = sample(primary), .disabled = disabled_fade});
    out->highlight
        = emit(emitter, highlight_var(primary, ALIA_STYLE_VAR_HIGHLIGHT_L));

    out->layout_width = 96.f * s.scale;
    out->layout_height = 32.f * s.scale;
    out->track_thickness = 6.f * s.scale;
    out->thumb_radius = 10.f * s.scale;
    out->highlight_radius = 16.f * s.scale;

    out->steps = alia_color_program_emitter_steps(emitter);
}

void
alia_slider_style_resolve(
    alia_slider_resolved_style* out,
    alia_slider_style const* style,
    alia_palette const* palette,
    float const* vars)
{
    ALIA_ASSERT(out && style);
    auto resolve = [&](alia_responsive_color_program const& color) {
        return alia_responsive_color_program_resolve_states(
            palette, vars, style->steps, &color);
    };
    out->track_color = resolve(style->track_color);
    out->track_fill = resolve(style->track_fill);
    out->thumb_color = resolve(style->thumb_color);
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
    out->track_thickness = style->track_thickness;
    out->thumb_radius = style->thumb_radius;
    out->highlight_radius = style->highlight_radius;
}

alia_element_id
alia_slider(
    alia_ui_context* ctx,
    alia_double_signal* value,
    double minimum,
    double maximum,
    double step,
    alia_layout_flags_t layout_flags,
    bool vertical,
    alia_slider_resolved_style const* style)
{
    ALIA_ASSERT(value);

    // The track is the slider's main element, and the thumb is a separate part
    // of the same instance.
    alia_element_id const track_id = alia_element_use_id(alia_ctx_kernel(ctx));
    alia_element_id const thumb_id = alia_element_id_with_part(track_id, 1);
    alia_element_id const base_id = track_id;

    bool const is_disabled = ((value->flags & ALIA_SIGNAL_WRITABLE) == 0);
    double const current = ((value->flags & ALIA_SIGNAL_READABLE) != 0)
                             ? value->value
                             : minimum;

    if (!style)
        style = alia_slider_style_resolved_active(ctx);

    unsigned const axis = vertical ? 1u : 0u;

    alia_event_category const category = get_event_category(*ctx);
    if (category == ALIA_CATEGORY_REFRESH)
    {
        alia_vec2f const size = {style->layout_width, style->layout_height};
        if (vertical)
        {
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics_make(size), layout_flags);
        }
        else
        {
            alia_layout_control_leaf_emit(ctx, size, layout_flags);
        }
        return base_id;
    }

    alia_box const box = alia_layout_consume_box(ctx);

    if (category == ALIA_CATEGORY_INPUT && !is_disabled)
    {
        // TODO: Focus assignment is still stubbed, so key handling below
        // stays inert until `alia_element_focus_on_click` / set_focus
        // work.
        alia_element_add_to_focus_order(ctx, thumb_id);

        if (alia_element_detect_press_or_drag(ctx, track_id, ALIA_BUTTON_LEFT)
            || alia_element_detect_press_or_drag(
                ctx, thumb_id, ALIA_BUTTON_LEFT))
        {
            alia_vec2f const p = alia_input_pointer_position(ctx);
            double const p_axis
                = axis ? static_cast<double>(p.y) : static_cast<double>(p.x);
            double const min_axis = axis ? static_cast<double>(box.min.y)
                                         : static_cast<double>(box.min.x);
            double new_value
                = (p_axis - min_axis
                   - static_cast<double>(left_pad(ctx, style)))
                    * get_values_per_pixel(
                        box, axis, ctx, style, minimum, maximum)
                + minimum;
            value->value = round_and_clamp(new_value, minimum, maximum, step);
            value->flags |= ALIA_SIGNAL_WRITTEN;
            // TODO: Set focus on drag once set_focus is wired.
        }

        alia_key_info key{};
        if (alia_element_detect_key_press(ctx, thumb_id, &key)
            && key.mods == 0)
        {
            double const increment = (maximum - minimum) / 10.0;
            bool handled = false;
            if (axis == 0
                && alia_key_info_matches_hid_or_logical(
                    key, ALIA_HID_LEFT_ARROW, ALIA_KEY_LEFT_ARROW))
            {
                value->value = round_and_clamp(
                    current - increment, minimum, maximum, step);
                handled = true;
            }
            else if (
                axis == 0
                && alia_key_info_matches_hid_or_logical(
                    key, ALIA_HID_RIGHT_ARROW, ALIA_KEY_RIGHT_ARROW))
            {
                value->value = round_and_clamp(
                    current + increment, minimum, maximum, step);
                handled = true;
            }
            else if (
                axis == 1
                && alia_key_info_matches_hid_or_logical(
                    key, ALIA_HID_DOWN_ARROW, ALIA_KEY_DOWN_ARROW))
            {
                value->value = round_and_clamp(
                    current - increment, minimum, maximum, step);
                handled = true;
            }
            else if (
                axis == 1
                && alia_key_info_matches_hid_or_logical(
                    key, ALIA_HID_UP_ARROW, ALIA_KEY_UP_ARROW))
            {
                value->value = round_and_clamp(
                    current + increment, minimum, maximum, step);
                handled = true;
            }
            else if (
                alia_key_info_matches_hid_or_logical(
                    key, ALIA_HID_HOME, ALIA_KEY_HOME))
            {
                value->value = minimum;
                handled = true;
            }
            else if (
                alia_key_info_matches_hid_or_logical(
                    key, ALIA_HID_END, ALIA_KEY_END))
            {
                value->value = maximum;
                handled = true;
            }

            if (handled)
            {
                value->flags |= ALIA_SIGNAL_WRITTEN;
                alia_input_acknowledge_key_event(ctx);
            }
        }
    }

    if (category == ALIA_CATEGORY_OUTPUT)
    {
        alia_region_flags_t const interaction_flags
            = ALIA_REGION_MOUSE | ALIA_REGION_TOUCH_DRAG;
        alia_element_box_region(
            ctx, track_id, &box, ALIA_Z_PLANE_CONTENT, interaction_flags);
        alia_box const thumb_box = get_thumb_region(
            box, axis, ctx, style, minimum, maximum, current);
        alia_element_box_region(
            ctx,
            thumb_id,
            &thumb_box,
            ALIA_Z_PLANE_CONTENT,
            interaction_flags);

        if (alia_is_draw_pass(ctx))
        {
            // The thumb is active for as long as the slider has the mouse,
            // even if the pointer strays off of it. Pressing the track also
            // drags the thumb, but then it's the track that has the mouse.
            bool const is_dragging = alia_element_has_capture(ctx, track_id)
                                  || alia_element_has_capture(ctx, thumb_id);
            alia_interaction_status_t const thumb_status
                = alia_element_get_interaction_status(
                    ctx,
                    thumb_id,
                    (is_disabled ? ALIA_INTERACTION_STATUS_DISABLED : 0)
                        | (is_dragging ? ALIA_INTERACTION_STATUS_ACTIVE : 0));
            render_slider(
                ctx,
                box,
                axis,
                style,
                minimum,
                maximum,
                current,
                thumb_status,
                base_id.instance);
        }
    }

    return base_id;
}

ALIA_EXTERN_C_END
