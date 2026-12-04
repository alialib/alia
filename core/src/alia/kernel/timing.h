#pragma once

#include <alia/abi/prelude.h>
#include <alia/kernel/object.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

// The kernel decides when timers fire, but it can't deliver timer events
// itself, since it doesn't run passes. (That's up to the layer above, e.g.,
// the UI system.) So the layer above drives timers like this:
//
// - At the start of each update, it begins a new timer cycle.
//
// - While there's work to do, it takes the timers that are due and delivers
//   an event for each of them.
//
// A timer that's started during a cycle can't fire until the next one, even
// if it's already due. Otherwise, a component that restarts its timer with
// no delay whenever it fires would keep the update going forever.

namespace alia {

// Begin a new timer cycle for `kernel`.
void
begin_timer_cycle(alia_kernel& kernel);

// Determine if any of the timers of `kernel` are due as of its current time.
// Note that this includes timers that can't fire until the next cycle.
bool
has_due_timers(alia_kernel const& kernel);

// Get the fire time of the earliest pending timer of `kernel`. Return false
// if there aren't any.
bool
next_timer_fire_time(alia_kernel const& kernel, alia_nanosecond_count* out);

// Pass each request in `queue` that's due as of `now` and that wasn't queued
// in `cycle` to `deliver`, in order of fire time, and remove it from `queue`.
// Requests that were queued in `cycle` stay queued. Return the number of
// requests that were delivered. Note that this can be 0 even if requests are
// due.
//
// This is generic over the queue so that it can be tested on its own.
template<class TimerQueue, class Deliver>
size_t
take_due_timers(
    TimerQueue& queue,
    alia_nanosecond_count now,
    uint64_t cycle,
    Deliver&& deliver)
{
    using request_t
        = std::remove_cv_t<std::remove_reference_t<decltype(queue.top())>>;

    std::vector<request_t> deferred;
    size_t delivered = 0;

    while (!queue.empty())
    {
        auto const& top = queue.top();

        // This is a wrap-safe version of `now >= top.fire_time`.
        if (static_cast<int64_t>(now - top.fire_time) < 0)
            break;

        request_t request = top;
        queue.pop();

        if (request.queued_in_cycle == cycle)
        {
            deferred.push_back(request);
            continue;
        }

        deliver(request);
        ++delivered;
    }

    for (auto const& request : deferred)
        queue.push(request);
    return delivered;
}

// Pass each timer of `kernel` that can fire now to `deliver` (as above).
template<class Deliver>
size_t
take_due_timers(alia_kernel& kernel, Deliver&& deliver)
{
    return take_due_timers(
        kernel.timer_requests,
        kernel.tick_count,
        kernel.timer_cycle,
        std::forward<Deliver>(deliver));
}

} // namespace alia
