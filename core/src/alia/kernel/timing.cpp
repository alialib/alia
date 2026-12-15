#include <alia/abi/kernel/timing.h>

#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/prelude.h>
#include <alia/impl/events.hpp>
#include <alia/kernel/flow/traversal.h>
#include <alia/kernel/object.h>
#include <alia/kernel/timing.h>

#include <cstring>

namespace {

uint64_t
get_current_timer_cycle(alia_kernel* kernel)
{
    // Component code uses this as a "do not dispatch in the same cycle"
    // token.
    return kernel ? kernel->timer_cycle : 0u;
}

void
enqueue_timer(
    alia_kernel* kernel,
    alia_element_id target,
    alia_nanosecond_count fire_time)
{
    ALIA_ASSERT(kernel);

    kernel->timer_requests.push(
        alia_kernel_timer_request{
            .target = target,
            .fire_time = fire_time,
            .queued_in_cycle = get_current_timer_cycle(kernel)});
}

} // namespace

namespace alia {

void
begin_timer_cycle(alia_kernel& kernel)
{
    ++kernel.timer_cycle;
}

bool
has_due_timers(alia_kernel const& kernel)
{
    if (kernel.timer_requests.empty())
        return false;
    // This is a wrap-safe version of `tick_count >= fire_time`.
    return static_cast<int64_t>(
               kernel.tick_count - kernel.timer_requests.top().fire_time)
        >= 0;
}

bool
next_timer_fire_time(alia_kernel const& kernel, alia_nanosecond_count* out)
{
    if (kernel.timer_requests.empty())
        return false;
    *out = kernel.timer_requests.top().fire_time;
    return true;
}

} // namespace alia

extern "C" {

void
alia_timing_request_animation_refresh(alia_kernel_context* ctx)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_ctx_object(ctx));

    alia_kernel_mark_dirty(alia_ctx_object(ctx));
    if (alia_ctx_events(ctx))
        alia::mark_animating_component(*ctx);
}

void
alia_timer_start(
    alia_kernel_context* ctx,
    alia_timer_state* state,
    alia_element_id id,
    alia_nanosecond_count duration)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(state);
    ALIA_ASSERT(alia_ctx_object(ctx));
    ALIA_ASSERT(alia_element_id_is_valid(id));

    // TODO: If duration wraps, we still want wrap-safe comparisons in the
    // system dispatcher.
    state->expected_fire_time = alia_timing_tick_count(ctx) + duration;
    // A fire time of 0 means that the timer isn't armed, so fire a nanosecond
    // later instead.
    if (state->expected_fire_time == 0)
        state->expected_fire_time = 1;

    enqueue_timer(alia_ctx_object(ctx), id, state->expected_fire_time);
}

void
alia_timer_stop(alia_kernel_context* ctx, alia_timer_state* state)
{
    (void) ctx;
    ALIA_ASSERT(state);

    state->expected_fire_time = 0;
}

bool
alia_timer_handle_event(
    alia_kernel_context* ctx, alia_timer_state* state, alia_element_id id)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(state);
    ALIA_ASSERT(alia_ctx_events(ctx));
    ALIA_ASSERT(alia_ctx_events(ctx)->event);

    auto* ev = alia_ctx_events(ctx)->event;
    if (ev->type != ALIA_EVENT_TIMER)
        return false;

    if (state->expected_fire_time == 0)
        return false;

    alia_timer payload;
    std::memcpy(&payload, ev->payload, sizeof(payload));

    if (!alia_element_id_equal(payload.target, id))
        return false;
    if (payload.fire_time != state->expected_fire_time)
        return false;

    // Timer fired; disarm it. Component code can re-arm from inside the
    // handler if desired.
    state->expected_fire_time = 0;
    return true;
}

} // extern "C"
