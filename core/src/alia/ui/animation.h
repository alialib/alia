#ifndef ALIA_UI_UTILITIES_CLICK_FLARES_HPP
#define ALIA_UI_UTILITIES_CLICK_FLARES_HPP

#include <alia/impl/base/prelude.hpp>

#include <alia/abi/ui/drawing/ids.h>
#include <alia/abi/ui/input/elements.h>
#include <alia/impl/kernel/animation.hpp>

namespace alia {

constexpr alia_nanosecond_count click_flare_duration = milliseconds(700);
constexpr alia_nanosecond_count click_accumulation_time = milliseconds(400);

struct click_flare_bit_layout
{
    impl::flare_bitfield click_flare;
    impl::flare_bitfield press_and_hold_flare;
};

void
fire_click_flare(
    alia_ui_context* ctx,
    bitpack_ref<click_flare_bit_layout> bits,
    alia_button_t button = ALIA_BUTTON_LEFT);

// number of draw parts that `render_click_flares` uses - This is the maximum
// number of click flares, plus the same number of press-and-hold flares, plus
// one for the active accumulation.
constexpr uint32_t click_flare_part_count = 17;

// Draw the click flares tracked by `bits`. The flares own the
// `click_flare_part_count` draw parts starting at `first_id`.
// The return value is the next available draw ID.
alia_draw_id
render_click_flares(
    alia_ui_context* ctx,
    bitpack_ref<click_flare_bit_layout> bits,
    alia_interaction_status_t state,
    alia_vec2f position,
    alia_srgb8 color,
    alia_draw_id first_id,
    float radius = 32);

} // namespace alia

#endif
