#include <alia/abi/kernel/effects.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/kernel/timing.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/events.h>
#include <alia/abi/ui/input/elements.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/system/api.h>
#include <alia/impl/events.hpp>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

// These test how the UI system delivers timer events. (The kernel side of
// timers, including which timers fire when, is tested in
// `kernel/test_timer.cpp`.)

TEST_CASE("timers that are due immediately don't stall updates")
{
    // A timer that's started with no delay while an update is handling input
    // is already due, but it can't fire until the next update. This used to
    // make the update spin forever. (Auto-hiding scrollbars with an idle delay
    // of 0 can do this.)
    int fired = 0;
    alia_timer_state timer = {};
    alia::test::ui_system_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_element_id const id = alia_element_use_id(alia_ctx_kernel(ctx));
        if (alia::is_refresh_event(*ctx))
        {
            alia_layout_leaf_emit(
                ctx,
                alia_layout_content_metrics_make({100.f, 100.f}),
                ALIA_FILL);
            return;
        }
        alia_box const box = alia_layout_consume_box(ctx);
        if (alia_timer_handle_event(alia_ctx_kernel(ctx), &timer, id))
            ++fired;
        if (alia_element_detect_mouse_press(ctx, id, ALIA_BUTTON_LEFT))
            alia_timer_start(alia_ctx_kernel(ctx), &timer, id, 0);
        if (alia::get_event_category(*ctx) == ALIA_CATEGORY_OUTPUT)
        {
            alia_element_box_region(
                ctx, id, &box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
        }
    });
    alia_ui_system_update(rig.ui);
    rig.pointer_down(50.f, 50.f);
    rig.pointer_up(50.f, 50.f);
    alia_ui_system_update(rig.ui);
    CHECK(fired == 0);
    alia_ui_system_update(rig.ui);
    CHECK(fired == 1);
}

namespace {

// `structure_probe` runs content whose layout depends on `flag`. On passes
// other than refreshes, it counts the times that the content saw a different
// `flag` (or a different layout) than the last refresh did. (Such a pass
// would read placements that were meant for other content.)
struct structure_probe
{
    bool flag = false;
    bool refreshed_flag = false;
    int mismatches = 0;

    static float
    size_for(bool flag)
    {
        return flag ? 50.f : 100.f;
    }

    // Emit or consume the content. Return its box (on passes other than
    // refreshes).
    alia_box
    run(alia_ui_context* ctx)
    {
        if (alia::is_refresh_event(*ctx))
        {
            refreshed_flag = flag;
            float const size = size_for(flag);
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics_make({size, size}), 0);
            return {};
        }
        alia_box const box = alia_layout_consume_box(ctx);
        if (flag != refreshed_flag || box.size.x != size_for(flag))
            ++mismatches;
        return box;
    }

    // Toggle `flag` once the current pass is done.
    void
    post_toggle(alia_ui_context* ctx)
    {
        bool const toggled = !flag;
        alia_post_write(
            alia_ctx_kernel(ctx), &flag, &toggled, sizeof(toggled));
    }
};

} // namespace

TEST_CASE("timer events see what the last refresh emitted")
{
    // An input event that changes state can be followed by a due timer in
    // the same update. The timer's pass must see the state (and the layout)
    // that the last refresh did.
    structure_probe probe;
    int clicks = 0;
    int fired = 0;
    alia_timer_state timer = {};
    alia::test::ui_system_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_element_id const id = alia_element_use_id(alia_ctx_kernel(ctx));
        alia_box const box = probe.run(ctx);
        if (alia::is_refresh_event(*ctx))
            return;
        if (alia_timer_handle_event(alia_ctx_kernel(ctx), &timer, id))
            ++fired;
        if (alia_element_detect_click(ctx, id, ALIA_BUTTON_LEFT))
        {
            // The first click starts a timer, which fires in the next update.
            // The second one (in that update) toggles the flag.
            if (clicks++ == 0)
                alia_timer_start(alia_ctx_kernel(ctx), &timer, id, 0);
            else
                probe.post_toggle(ctx);
        }
        if (alia::get_event_category(*ctx) == ALIA_CATEGORY_OUTPUT)
        {
            alia_element_box_region(
                ctx, id, &box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
        }
    });
    alia_ui_system_update(rig.ui);
    rig.pointer_down(20.f, 20.f);
    rig.pointer_up(20.f, 20.f);
    alia_ui_system_update(rig.ui);
    rig.pointer_down(20.f, 20.f);
    rig.pointer_up(20.f, 20.f);
    alia_ui_system_update(rig.ui);
    CHECK(clicks == 2);
    CHECK(fired == 1);
    CHECK(probe.flag);
    CHECK(probe.mismatches == 0);
}

TEST_CASE("timer events see the layout of the refresh after the last timer")
{
    // When two timers are due in the same update and the first one changes
    // state, the second one's pass must see the layout of the refresh that
    // followed the first one.
    structure_probe probe;
    int fired = 0;
    alia_timer_state first = {};
    alia_timer_state second = {};
    alia::test::ui_system_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_element_id const id = alia_element_use_id(alia_ctx_kernel(ctx));
        // The timers fire at the same time, so they need IDs of their own.
        alia_element_id const first_id = alia_element_id_with_part(id, 1);
        alia_element_id const second_id = alia_element_id_with_part(id, 2);
        alia_box const box = probe.run(ctx);
        if (alia::is_refresh_event(*ctx))
            return;
        if (alia_timer_handle_event(alia_ctx_kernel(ctx), &first, first_id))
        {
            ++fired;
            probe.post_toggle(ctx);
        }
        if (alia_timer_handle_event(alia_ctx_kernel(ctx), &second, second_id))
            ++fired;
        if (alia_element_detect_click(ctx, id, ALIA_BUTTON_LEFT))
        {
            alia_timer_start(alia_ctx_kernel(ctx), &first, first_id, 0);
            alia_timer_start(alia_ctx_kernel(ctx), &second, second_id, 0);
        }
        if (alia::get_event_category(*ctx) == ALIA_CATEGORY_OUTPUT)
        {
            alia_element_box_region(
                ctx, id, &box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
        }
    });
    alia_ui_system_update(rig.ui);
    rig.pointer_down(20.f, 20.f);
    rig.pointer_up(20.f, 20.f);
    alia_ui_system_update(rig.ui);
    alia_ui_system_update(rig.ui);
    CHECK(fired == 2);
    CHECK(probe.flag);
    CHECK(probe.mismatches == 0);
}
