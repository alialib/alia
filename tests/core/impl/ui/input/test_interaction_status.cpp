#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/input/elements.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/system/api.h>
#include <alia/impl/events.hpp>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

namespace {

// A test rig with two clickable elements, which are 100x100 and side by side,
// starting from the corner.
struct two_element_rig : alia::test::ui_system_rig
{
    // the status of each one, as of the last time that they were drawn
    alia_interaction_status_t status[2] = {0, 0};
    // how many times each one has been clicked (with either button)
    int clicks[2] = {0, 0};

    two_element_rig()
        : ui_system_rig({200, 100}, [this](alia_ui_context* ctx) {
              alia_layout_row_begin(ctx, ALIA_ALIGN_LEFT | ALIA_ALIGN_TOP, 0);
              for (int i = 0; i != 2; ++i)
                  element(ctx, i);
              alia_layout_row_end(ctx);
          })
    {
        frame();
    }

    void
    frame()
    {
        alia_ui_system_update(ui);
        alia_ui_build_display_list(ui, ALIA_OUTPUT_DRAW);
    }

 private:
    void
    element(alia_ui_context* ctx, int i)
    {
        alia_element_id const id = alia_element_use_id(alia_ctx_kernel(ctx));
        if (alia::is_refresh_event(*ctx))
        {
            alia_layout_leaf_emit(
                ctx,
                alia_layout_content_metrics_make({100.f, 100.f}),
                ALIA_FLUSH);
            return;
        }
        alia_box const box = alia_layout_consume_box(ctx);
        if (alia_element_detect_click(ctx, id, ALIA_BUTTON_LEFT))
            ++clicks[i];
        if (alia_element_detect_click(ctx, id, ALIA_BUTTON_RIGHT))
            ++clicks[i];
        if (alia::get_event_category(*ctx) == ALIA_CATEGORY_OUTPUT)
        {
            alia_element_box_region(
                ctx, id, &box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
            status[i] = alia_element_get_interaction_status(ctx, id, 0);
        }
    }
};

} // namespace

TEST_CASE("interaction status: the element under the pointer is hovered")
{
    two_element_rig rig;
    rig.pointer_move(50.f, 50.f);
    rig.frame();
    CHECK(rig.status[0] == ALIA_INTERACTION_STATUS_HOVERED);
    CHECK(rig.status[1] == 0);

    rig.pointer_move(150.f, 50.f);
    rig.frame();
    CHECK(rig.status[0] == 0);
    CHECK(rig.status[1] == ALIA_INTERACTION_STATUS_HOVERED);
}

TEST_CASE("interaction status: nothing else is hovered during a press")
{
    two_element_rig rig;
    rig.pointer_down(50.f, 50.f);
    rig.frame();
    CHECK(rig.status[0] == ALIA_INTERACTION_STATUS_ACTIVE);
    CHECK(rig.status[1] == 0);

    // The first element has the mouse, so moving over the second one doesn't
    // affect it.
    rig.pointer_move(150.f, 50.f);
    rig.frame();
    CHECK(rig.status[0] == 0);
    CHECK(rig.status[1] == 0);

    // Coming back makes the first one active again.
    rig.pointer_move(50.f, 50.f);
    rig.frame();
    CHECK(rig.status[0] == ALIA_INTERACTION_STATUS_ACTIVE);

    // Once the button is released, whatever is under the pointer is hovered.
    rig.pointer_up(150.f, 50.f);
    rig.frame();
    CHECK(rig.status[0] == 0);
    CHECK(rig.status[1] == ALIA_INTERACTION_STATUS_HOVERED);
    CHECK(rig.clicks[0] == 0);
    CHECK(rig.clicks[1] == 0);
}

TEST_CASE("interaction status: a second press doesn't take the mouse")
{
    two_element_rig rig;
    rig.pointer_down(50.f, 50.f);
    rig.frame();

    // Pressing another button over the second element doesn't make it active
    // or take the mouse away from the first one.
    rig.pointer_down(150.f, 50.f, ALIA_BUTTON_RIGHT);
    rig.frame();
    CHECK(rig.status[1] == 0);
    rig.pointer_up(150.f, 50.f, ALIA_BUTTON_RIGHT);
    rig.frame();
    CHECK(rig.clicks[1] == 0);

    // So releasing the first button over the first element still clicks it.
    rig.pointer_up(50.f, 50.f);
    rig.frame();
    CHECK(rig.clicks[0] == 1);
}
