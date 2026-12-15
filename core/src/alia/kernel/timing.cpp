#include <alia/abi/kernel/timing.h>

#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/substrate.h>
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

alia_timer_state*
alia_timer_use(alia_kernel_context* ctx)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_ctx_substrate(ctx));

    static constexpr alia_substrate_field_type alia_timer_state_field
        = ALIA_FIELD_TYPE(
            alia_timer_state,
            &alia_core_module,
            "timer_state",
            ALIA_SUBSTRATE_LIFETIME_ACTIVATION | ALIA_SUBSTRATE_ROLE_STATE);
    alia_substrate_field_use result = alia_substrate_use_inline(
        ctx, &alia_timer_state_field, ALIA_SITE(nullptr));
    ALIA_ASSERT(result.ptr);

    auto* state = static_cast<alia_timer_state*>(result.ptr);

    // Initialize on first use.
    if (alia_substrate_field_is_new(result))
    {
        state->active = false;
        state->expected_fire_time = 0;
    }

    // Reserve a target element ID for matching the timer event.
    state->target = alia_element_use_id(ctx);

    return state;
}

void
alia_timer_start(
    alia_kernel_context* ctx,
    alia_timer_state* state,
    alia_nanosecond_count duration)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(state);
    ALIA_ASSERT(alia_ctx_object(ctx));

    // TODO: If duration wraps, we still want wrap-safe comparisons in the
    // system dispatcher.
    state->expected_fire_time = alia_timing_tick_count(ctx) + duration;
    state->active = true;
    ALIA_ASSERT(alia_element_id_is_valid(state->target));

    enqueue_timer(
        alia_ctx_object(ctx), state->target, state->expected_fire_time);
}

void
alia_timer_stop(alia_kernel_context* ctx, alia_timer_state* state)
{
    (void) ctx;
    ALIA_ASSERT(state);

    state->active = false;
}

bool
alia_timer_handle_event(alia_kernel_context* ctx, alia_timer_state* state)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(state);
    ALIA_ASSERT(alia_ctx_events(ctx));
    ALIA_ASSERT(alia_ctx_events(ctx)->event);

    auto* ev = alia_ctx_events(ctx)->event;
    if (ev->type != ALIA_EVENT_TIMER)
        return false;

    if (!state->active)
        return false;

    alia_timer payload;
    std::memcpy(&payload, ev->payload, sizeof(payload));

    if (!alia_element_id_equal(payload.target, state->target))
        return false;
    if (payload.fire_time != state->expected_fire_time)
        return false;

    // Timer fired; disarm it. Component code can re-arm from inside the
    // handler if desired.
    state->active = false;
    return true;
}

} // extern "C"
