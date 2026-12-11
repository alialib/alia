#include <alia/ui/animation.h>

#include <alia/abi/kernel/animation.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/impl/events.hpp>
#include <alia/kernel/animation/unit_cubic_bezier.h>
#include <alia/ui/system/object.h>

#include <algorithm>

namespace alia {

void
fire_click_flare(
    alia_ui_context* ctx,
    bitpack_ref<click_flare_bit_layout> bits,
    alia_button_t button)
{
    if (alia_animation_tick_count(alia_ctx_kernel(ctx))
            - alia_input_click_start_time(ctx, button)
        < milliseconds(200))
    {
        alia_animation_fire_flare(
            alia_ctx_kernel(ctx),
            ALIA_BITREF(bits, click_flare),
            click_flare_duration);
    }
    else
    {
        alia_animation_fire_flare(
            alia_ctx_kernel(ctx),
            ALIA_BITREF(bits, press_and_hold_flare),
            (std::min) (click_accumulation_time,
                        alia_animation_tick_count(alia_ctx_kernel(ctx))
                            - alia_input_click_start_time(ctx, button))
                / 2);
    }
}

static uint8_t
flare_alpha(float intensity, float peak)
{
    float const a = intensity * peak;
    if (a <= 0.f)
        return 0;
    if (a >= 1.f)
        return 255;
    return (uint8_t) (a * 255.f + 0.5f);
}

alia_draw_id
render_click_flares(
    alia_ui_context* ctx,
    bitpack_ref<click_flare_bit_layout> bits,
    alia_interaction_status_t state,
    alia_vec2f position,
    alia_srgb8 color,
    alia_draw_id first_id,
    float radius)
{

    alia_style_environment const* const env = alia_ctx_style(ctx)->environment;
    // Peak flare coverage is the highlight overlay baseline times FLARE_PEAK.
    float const peak
        = alia_palette_overlay_alpha(
              alia_palette_active(ctx),
              ALIA_STYLE_COLOR_PRIMARY,
              alia_style_var(env, ALIA_STYLE_VAR_HIGHLIGHT_L))
        * alia_style_var(env, ALIA_STYLE_VAR_FLARE_PEAK);

    // Relative to `first_id`, click flares use parts [0, 8), press-and-hold
    // flares use [8, 16), and the active accumulation uses part 16. (See
    // `click_flare_part_count`.)
    // TODO: Don't hardcode the maximum number of flares.
    alia_nanosecond_count flare_ticks_left[8];
    {
        unsigned flare_count = alia_animation_process_flares(
            alia_ctx_kernel(ctx),
            ALIA_BITREF(bits, click_flare),
            flare_ticks_left);
        for (unsigned i = 0; i < flare_count; ++i)
        {
            alia_nanosecond_count ticks_left = flare_ticks_left[i];
            float intensity = float(eval_curve_at_x(
                alia_animation_curve{0.2, 0, 1, 1},
                float(ticks_left) / click_flare_duration,
                0.00001));
            float radius_scale_factor = float(eval_curve_at_x(
                alia_animation_curve{0, 0, 0.9, 1},
                1
                    - (std::max) (0.0f,
                                  (float(ticks_left - milliseconds(300))
                                   / float(
                                       click_flare_duration
                                       - milliseconds(300)))),
                0.00001));
            alia_draw_circle(
                ctx,
                {first_id.instance, first_id.part + i},
                alia_z(ctx, ALIA_Z_PLANE_EFFECT),
                position,
                radius * radius_scale_factor,
                alia_srgba8_from_srgb8_alpha(
                    color, flare_alpha(intensity, peak)),
                0.f);
        }
    }

    {
        alia_nanosecond_count flare_ticks_left[8];
        unsigned flare_count = alia_animation_process_flares(
            alia_ctx_kernel(ctx),
            ALIA_BITREF(bits, press_and_hold_flare),
            flare_ticks_left);
        for (unsigned i = 0; i < flare_count; ++i)
        {
            alia_nanosecond_count ticks_left = flare_ticks_left[i];
            float intensity = float(ticks_left) / float(milliseconds(200));
            alia_draw_circle(
                ctx,
                {first_id.instance, first_id.part + 8u + i},
                alia_z(ctx, ALIA_Z_PLANE_EFFECT),
                position,
                radius,
                alia_srgba8_from_srgb8_alpha(
                    color, flare_alpha(intensity, peak)),
                0.f);
        }
    }

    if (state & ALIA_INTERACTION_STATUS_ACTIVE)
    {
        alia_nanosecond_count const capped_duration
            = click_accumulation_time
            - alia_animation_ticks_left(
                  alia_ctx_kernel(ctx),
                  alia_input_click_start_time(ctx, ALIA_BUTTON_LEFT)
                      + click_accumulation_time);
        float scale_factor
            = float(capped_duration) / float(click_accumulation_time);
        scale_factor = eval_curve_at_x(
            alia_animation_curve{0.2, 0, 1, 1}, scale_factor, 0.00001);
        alia_draw_circle(
            ctx,
            {first_id.instance, first_id.part + 16u},
            alia_z(ctx, ALIA_Z_PLANE_EFFECT),
            position,
            scale_factor * radius,
            alia_srgba8_from_srgb8_alpha(
                color, flare_alpha(scale_factor, peak)),
            0.f);
    }

    return {first_id.instance, first_id.part + click_flare_part_count};
}

} // namespace alia
