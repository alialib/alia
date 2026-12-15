#include <doctest/doctest.h>

#include <alia/abi/kernel/timing.h>
#include <alia/abi/ui/events.h>
#include <alia/impl/events.hpp>
#include <alia/kernel/object.h>
#include <alia/kernel/timing.h>

#include <cstdint>
#include <vector>

using namespace alia;

namespace {

using timer_request = alia_kernel_timer_request;
using timer_pq = std::priority_queue<
    timer_request,
    std::vector<timer_request>,
    alia_kernel_timer_request_compare>;

alia_element_id
make_test_element_id(std::uintptr_t raw)
{
    return alia_element_id{
        .instance = alia_instance_id{.value = (uint64_t) raw}, .route = 0};
}

} // namespace

TEST_CASE("timer request queue emits in fire_time order")
{
    timer_pq pq;

    alia_element_id t1 = make_test_element_id(1u);
    alia_element_id t2 = make_test_element_id(2u);

    pq.push(
        timer_request{.target = t1, .fire_time = 10, .queued_in_cycle = 0});
    pq.push(timer_request{.target = t2, .fire_time = 5, .queued_in_cycle = 0});
    pq.push(
        timer_request{.target = t1, .fire_time = 20, .queued_in_cycle = 0});

    std::vector<alia_nanosecond_count> emitted;
    alia::take_due_timers(
        pq,
        /*now*/ 100,
        /*cycle*/ 1,
        [&](timer_request const& req) { emitted.push_back(req.fire_time); });

    REQUIRE(emitted.size() == 3);
    CHECK(emitted[0] == 5);
    CHECK(emitted[1] == 10);
    CHECK(emitted[2] == 20);
}

TEST_CASE("timer requests queued in current cycle are deferred")
{
    timer_pq pq;

    uint64_t cycle = 7;
    alia_element_id t1 = make_test_element_id(1u);
    alia_element_id t2 = make_test_element_id(2u);

    // Both are due (<= now), but only one is eligible for dispatch.
    pq.push(
        timer_request{.target = t1, .fire_time = 5, .queued_in_cycle = cycle});
    pq.push(
        timer_request{
            .target = t2, .fire_time = 7, .queued_in_cycle = cycle - 1});

    std::vector<alia_nanosecond_count> emitted;
    size_t dispatched = alia::take_due_timers(
        pq,
        /*now*/ 10,
        /*cycle*/ cycle,
        [&](timer_request const& req) { emitted.push_back(req.fire_time); });

    REQUIRE(emitted.size() == 1);
    CHECK(emitted[0] == 7);
    CHECK(dispatched == 1);

    // If only the deferred one is left, nothing is dispatched in this cycle,
    // even though it's due.
    dispatched = alia::take_due_timers(
        pq,
        /*now*/ 10,
        /*cycle*/ cycle,
        [&](timer_request const& req) { emitted.push_back(req.fire_time); });
    CHECK(dispatched == 0);
    CHECK(emitted.size() == 1);

    // On the next cycle, the deferred one should fire.
    emitted.clear();
    dispatched = alia::take_due_timers(
        pq,
        /*now*/ 10,
        /*cycle*/ cycle + 1,
        [&](timer_request const& req) { emitted.push_back(req.fire_time); });
    REQUIRE(emitted.size() == 1);
    CHECK(emitted[0] == 5);
    CHECK(dispatched == 1);
}

TEST_CASE("alia_timer_handle_event ignores stale fire_time / target")
{
    alia_timer_state state{.expected_fire_time = 100};
    alia_element_id const id = make_test_element_id(0x1234u);

    alia_event_traversal traversal{};
    alia_ui_context ctx{};
    ctx.kernel.events = &traversal;

    {
        alia_timer payload{.target = id, .fire_time = 99};
        alia_event event = alia_make_timer_event(payload);
        traversal.event = &event;

        CHECK(
            alia_timer_handle_event(alia_ctx_kernel(&ctx), &state, id)
            == false);
        CHECK(state.expected_fire_time == 100);
    }

    {
        alia_timer payload{
            .target = make_test_element_id(0xdeadbeefu), .fire_time = 100};
        alia_event event = alia_make_timer_event(payload);
        traversal.event = &event;

        CHECK(
            alia_timer_handle_event(alia_ctx_kernel(&ctx), &state, id)
            == false);
        CHECK(state.expected_fire_time == 100);
    }

    {
        // Another part of the same element is another target.
        alia_timer payload{
            .target = alia_element_id_with_part(id, 1), .fire_time = 100};
        alia_event event = alia_make_timer_event(payload);
        traversal.event = &event;

        CHECK(
            alia_timer_handle_event(alia_ctx_kernel(&ctx), &state, id)
            == false);
        CHECK(state.expected_fire_time == 100);
    }

    {
        alia_timer payload{.target = id, .fire_time = 100};
        alia_event event = alia_make_timer_event(payload);
        traversal.event = &event;

        CHECK(
            alia_timer_handle_event(alia_ctx_kernel(&ctx), &state, id)
            == true);
        CHECK(state.expected_fire_time == 0);
    }
}

TEST_CASE("a timer that would fire at time 0 is still armed")
{
    // A fire time of 0 means that a timer isn't armed, so this one fires a
    // nanosecond later.
    alia_kernel kernel{};
    alia_ui_context ctx{};
    ctx.kernel.object = &kernel;
    alia_element_id const id = make_test_element_id(1u);

    alia_timer_state state{};
    alia_timer_start(alia_ctx_kernel(&ctx), &state, id, 0);
    CHECK(state.expected_fire_time == 1);
    REQUIRE(kernel.timer_requests.size() == 1);
    CHECK(kernel.timer_requests.top().fire_time == 1);

    alia_timer_stop(alia_ctx_kernel(&ctx), &state);
    CHECK(state.expected_fire_time == 0);
}
