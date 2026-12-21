#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/system/api.h>
#include <alia/impl/events.hpp>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

namespace {

// thumb colors for each state, told apart by their red channel
alia_srgba8 const rest = {10, 0, 0, 255};
alia_srgba8 const hovered = {20, 0, 0, 255};
alia_srgba8 const active = {30, 0, 0, 255};
alia_srgba8 const disabled = {40, 0, 0, 255};

// A test rig with a slider (from 0 to 1) that spans the top of a 300x200
// surface.
struct slider_rig : alia::test::ui_system_rig
{
    double value = 0.5;
    bool is_disabled = false;

    slider_rig()
        : ui_system_rig({300, 200}, [this](alia_ui_context* ctx) {
              alia_slider_resolved_style style
                  = *alia_slider_style_resolved_active(ctx);
              style.thumb_color = {rest, hovered, active, disabled};
              alia_double_signal signal = {};
              signal.flags = ALIA_SIGNAL_READABLE
                           | (is_disabled ? 0 : ALIA_SIGNAL_WRITABLE);
              signal.value = value;
              alia_layout_column_begin(ctx, ALIA_FILL, 0);
              alia_slider(ctx, &signal, 0, 1, 0, ALIA_FILL_X, false, &style);
              alia_layout_column_end(ctx);
              if (signal.flags & ALIA_SIGNAL_WRITTEN)
                  value = signal.value;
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

    // Get the command that draws the thumb. It's the only one that uses the
    // opaque thumb color.
    alia_draw_primitive_command
    thumb() const
    {
        alia_display_list const* list
            = alia_ui_latest_display_list(ui, ALIA_OUTPUT_DRAW);
        REQUIRE(list != nullptr);
        for (alia_command_index i = 0; i != list->header_count; ++i)
        {
            alia_draw_command_header const& header = list->headers[i];
            if (header.material != ALIA_PRIMITIVE_MATERIAL_ID)
                continue;
            auto const& command
                = *reinterpret_cast<alia_draw_primitive_command const*>(
                    list->payloads + header.payload_offset);
            alia_srgba8 const c = command.color;
            if (c.a == 255 && c.g == 0 && c.b == 0 && c.r >= 10 && c.r <= 40)
                return command;
        }
        FAIL("the thumb wasn't drawn");
        return {};
    }

    // Get the color of the thumb, as its red channel.
    int
    thumb_color() const
    {
        return thumb().color.r;
    }

    alia_vec2f
    thumb_center() const
    {
        alia_box const b = thumb().box;
        return {b.min.x + b.size.x / 2, b.min.y + b.size.y / 2};
    }
};

} // namespace

TEST_CASE("slider: dragging the thumb")
{
    slider_rig rig;
    alia_vec2f const start = rig.thumb_center();
    CHECK(rig.thumb_color() == rest.r);

    rig.pointer_move(start.x, start.y);
    rig.frame();
    CHECK(rig.thumb_color() == hovered.r);

    rig.pointer_down(start.x, start.y);
    rig.frame();
    CHECK(rig.thumb_color() == active.r);

    // The thumb stays active when the pointer strays off of the slider, and
    // it still follows it.
    rig.pointer_move(start.x + 50.f, 180.f);
    rig.frame();
    CHECK(rig.value > 0.6);
    CHECK(rig.thumb_color() == active.r);
    rig.pointer_move(start.x - 50.f, 180.f);
    rig.frame();
    CHECK(rig.value < 0.4);
    CHECK(rig.thumb_color() == active.r);

    rig.pointer_up(start.x - 50.f, 180.f);
    rig.frame();
    CHECK(rig.thumb_color() == rest.r);
}

TEST_CASE("slider: dragging from the track")
{
    slider_rig rig;
    alia_vec2f const start = rig.thumb_center();

    // Pressing the track brings the thumb there, and it's active as if the
    // thumb itself had been pressed.
    rig.pointer_down(start.x + 80.f, start.y);
    rig.frame();
    CHECK(rig.value > 0.7);
    CHECK(rig.thumb_color() == active.r);

    rig.pointer_move(start.x - 80.f, start.y);
    rig.frame();
    CHECK(rig.value < 0.3);
    CHECK(rig.thumb_color() == active.r);
    rig.pointer_move(start.x - 80.f, 180.f);
    rig.frame();
    CHECK(rig.thumb_color() == active.r);

    rig.pointer_up(start.x - 80.f, start.y);
    rig.frame();
    CHECK(rig.thumb_color() == hovered.r);
}

TEST_CASE("slider: a disabled slider ignores the mouse")
{
    slider_rig rig;
    rig.is_disabled = true;
    rig.frame();
    alia_vec2f const start = rig.thumb_center();
    rig.pointer_down(start.x, start.y);
    rig.pointer_move(start.x + 50.f, start.y);
    rig.frame();
    CHECK(rig.value == doctest::Approx(0.5));
    CHECK(rig.thumb_color() == disabled.r);
}
