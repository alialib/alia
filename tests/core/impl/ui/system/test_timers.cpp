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
    alia::test::ui_system_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_timer_state* timer = alia_timer_use(alia_ctx_kernel(ctx));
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
        if (alia_timer_handle_event(alia_ctx_kernel(ctx), timer))
            ++fired;
        if (alia_element_detect_mouse_press(ctx, id, ALIA_BUTTON_LEFT))
            alia_timer_start(alia_ctx_kernel(ctx), timer, 0);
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
