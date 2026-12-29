#include <alia/abi/kernel/signals.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/layout/utilities/emission.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/events.hpp>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

namespace {

// metrics of the stand-in for text
float const line_height = 20.f;
float const line_ascent = 15.f;
float const cap_height = 11.f;

// Emit a leaf that stands in for a line of text, and store where the middle of
// its capital letters is.
void
text_like_leaf(alia_ui_context* ctx, float* middle)
{
    alia_box box;
    if (alia_layout_leaf(
            ctx,
            alia_layout_content_metrics{
                .size = {40.f, line_height},
                .ascent = line_ascent,
                .descent = line_height - line_ascent},
            ALIA_BASELINE_Y,
            &box))
    {
        *middle = box.min.y + line_ascent - cap_height * 0.5f;
    }
}

// Store where the middle of the next component's box is, without consuming the
// box.
void
peek_at_middle(alia_ui_context* ctx, float* middle)
{
    if (alia::is_refresh_event(*ctx))
        return;
    alia_arena_allocator* arena = alia_layout_placement_arena(ctx);
    alia_arena_marker const marker = alia_arena_mark(arena);
    alia_box const box = alia_layout_consume_box(ctx);
    alia_arena_jump(arena, marker);
    *middle = box.min.y + box.size.y * 0.5f;
}

struct placed_middles
{
    float control = -1.f;
    float first_line = -2.f;
    float last_line = -3.f;
};

// Lay out a control beside a label with `line_count` lines. `emit` emits the
// control.
template<class Emit>
placed_middles
place_beside_label(int line_count, Emit emit)
{
    alia_resolved_font font{};
    font.metrics.cap_height = cap_height;
    placed_middles middles;
    alia::test::ui_system_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_font_push(ctx, &font);
        alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        alia_layout_row_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        peek_at_middle(ctx, &middles.control);
        emit(ctx);
        alia_layout_column_begin(ctx, ALIA_BASELINE_Y, 0.f);
        text_like_leaf(ctx, &middles.first_line);
        for (int i = 1; i < line_count; ++i)
            text_like_leaf(ctx, &middles.last_line);
        alia_layout_column_end(ctx);
        alia_layout_row_end(ctx);
        alia_layout_column_end(ctx);
        alia_font_pop(ctx);
    });
    alia_ui_system_update(rig.ui);
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    return middles;
}

template<class Emit>
void
check_lines_up_with_first_line(Emit emit)
{
    for (int line_count : {1, 3})
    {
        CAPTURE(line_count);
        placed_middles const middles = place_beside_label(line_count, emit);
        CHECK(middles.first_line > 0.f);
        CHECK(middles.control == doctest::Approx(middles.first_line));
    }
}

alia_bool_signal
make_bool_signal()
{
    alia_bool_signal signal{};
    signal.flags = ALIA_SIGNAL_READABLE | ALIA_SIGNAL_WRITABLE;
    return signal;
}

} // namespace

TEST_CASE("controls: middle lines up with the first line of a label")
{
    SUBCASE("checkbox")
    {
        check_lines_up_with_first_line([](alia_ui_context* ctx) {
            alia_bool_signal value = make_bool_signal();
            alia_checkbox(ctx, &value, 0, nullptr);
        });
    }
    SUBCASE("radio button")
    {
        check_lines_up_with_first_line([](alia_ui_context* ctx) {
            alia_bool_signal value = make_bool_signal();
            alia_radio_button(ctx, &value, 0, nullptr);
        });
    }
    SUBCASE("toggle switch")
    {
        check_lines_up_with_first_line([](alia_ui_context* ctx) {
            alia_bool_signal value = make_bool_signal();
            alia_toggle_switch(ctx, &value, 0, nullptr);
        });
    }
    SUBCASE("node expander")
    {
        check_lines_up_with_first_line([](alia_ui_context* ctx) {
            alia_bool_signal value = make_bool_signal();
            alia_node_expander(ctx, &value, 0, nullptr);
        });
    }
    SUBCASE("horizontal slider")
    {
        check_lines_up_with_first_line([](alia_ui_context* ctx) {
            alia_double_signal value{};
            value.flags = ALIA_SIGNAL_READABLE | ALIA_SIGNAL_WRITABLE;
            alia_slider(ctx, &value, 0., 1., 0., 0, false, nullptr);
        });
    }
}

TEST_CASE("controls: an explicit alignment replaces the baseline")
{
    placed_middles const middles
        = place_beside_label(3, [](alia_ui_context* ctx) {
              alia_bool_signal value = make_bool_signal();
              alia_checkbox(ctx, &value, ALIA_CENTER_Y, nullptr);
          });
    // The checkbox is beside the middle of the label, which is the middle of
    // its second line.
    float const second_line = (middles.first_line + middles.last_line) * 0.5f;
    float const line_middle
        = second_line - line_ascent + (cap_height + line_height) * 0.5f;
    CHECK(middles.control == doctest::Approx(line_middle));
    CHECK(middles.control > middles.first_line + line_height);
}

TEST_CASE("controls: baseline is in the middle without an active font")
{
    alia_box neighbor{};
    float control_middle = -1.f;
    alia::test::ui_system_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        REQUIRE(alia_ctx_style(ctx)->text.font == nullptr);
        alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        alia_layout_row_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        peek_at_middle(ctx, &control_middle);
        alia_bool_signal value = make_bool_signal();
        alia_toggle_switch(ctx, &value, 0, nullptr);
        alia_layout_leaf(
            ctx,
            alia_layout_content_metrics{
                .size = {40.f, line_height},
                .ascent = line_ascent,
                .descent = line_height - line_ascent},
            ALIA_BASELINE_Y,
            &neighbor);
        alia_layout_row_end(ctx);
        alia_layout_column_end(ctx);
    });
    alia_ui_system_update(rig.ui);
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    CHECK(neighbor.min.y + line_ascent == doctest::Approx(control_middle));
}
