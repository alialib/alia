#pragma once

#include <alia/abi/kernel/animation.h>
#include <alia/impl/base/bit_packing.hpp>

namespace alia { namespace impl {

struct flare_bitfield : bitfield<1>
{
};

// two bits of persistent state for `alia_transition_*` (off / on / in-flight)
struct transition_bitfield : bitfield<2>
{
};

// Start a transition toward `current_state` and return whether it's in flight.
// A transition without a duration finishes right away (leaving the steady
// state for `current_state` in `bits`), so this returns false for it.
bool
start_transition(
    alia_kernel_context* ctx,
    alia_bitref bits,
    bool current_state,
    alia_animated_transition const& transition);

float
update_transition(
    alia_kernel_context* ctx,
    alia_bitref bits,
    bool current_state,
    alia_animated_transition const& transition);

template<class Value, class Lerp>
Value
transition_between(
    alia_kernel_context* ctx,
    alia_animated_transition const& transition,
    Lerp&& lerp,
    alia_bitref bits,
    bool current_state,
    Value true_value,
    Value false_value)
{
    switch (alia_bitref_read_pair(bits))
    {
        default:
        case 0b00:
            alia_bitref_write_pair(bits, current_state ? 0b11 : 0b10);
            return current_state ? true_value : false_value;
        case 0b01: {
            float fraction
                = update_transition(ctx, bits, current_state, transition);
            return std::forward<Lerp>(lerp)(false_value, true_value, fraction);
        }
        // steady state OFF
        case 0b10:
            if (!current_state
                || start_transition(ctx, bits, true, transition))
            {
                return false_value;
            }
            return true_value;
        case 0b11:
            if (current_state
                || start_transition(ctx, bits, false, transition))
            {
                return true_value;
            }
            return false_value;
    }
}

}} // namespace alia::impl
