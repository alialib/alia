#ifndef ALIA_ABI_KERNEL_TIMING_H
#define ALIA_ABI_KERNEL_TIMING_H

#include <alia/abi/kernel/context.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

static inline alia_nanosecond_count
alia_timing_tick_count(alia_kernel_context* ctx)
{
    return ctx->tick_count;
}

// Request another UI frame for animation purposes.
void
alia_timing_request_animation_refresh(alia_kernel_context* ctx);

// TIMERS
//
// A timer is plain data that's part of its owner's data, and its events are
// addressed to one of its owner's element IDs. The owner passes the same ID
// when it starts the timer and when it handles the timer's events. Timers that
// can run at the same time should have different IDs (e.g., different parts of
// the same element), since an event can't tell apart two timers that share an
// ID and fire at the same time.
//
// A timer's event is only delivered once, so a timer whose owner is inactive
// when it fires would stay armed forever. Timers therefore belong in fields
// with the activation lifetime, which deactivation resets.

// the state of a timer - A timer that's zero isn't armed.
typedef struct alia_timer_state
{
    // time that the timer fires, or 0 if it isn't armed (i.e., it hasn't been
    // started, or it has fired or been stopped since) - A timer that would
    // fire at time 0 fires at time 1 instead.
    alia_nanosecond_count expected_fire_time;
} alia_timer_state;

// Arm a timer for `duration` after the current tick count. Its event is
// delivered to `id`. If the timer is already armed, this replaces the time
// (and the ID) that it was armed with.
void
alia_timer_start(
    alia_kernel_context* ctx,
    alia_timer_state* state,
    alia_element_id id,
    alia_nanosecond_count duration);

// Disarm a timer. (Its event may still be delivered later, but the timer
// ignores it.)
void
alia_timer_stop(alia_kernel_context* ctx, alia_timer_state* state);

// Handle the current event for a timer that was started with `id`. If it's the
// timer's event, disarm the timer and return true. (The caller can start it
// again right away.)
bool
alia_timer_handle_event(
    alia_kernel_context* ctx, alia_timer_state* state, alia_element_id id);

ALIA_EXTERN_C_END

#endif // ALIA_ABI_KERNEL_TIMING_H
