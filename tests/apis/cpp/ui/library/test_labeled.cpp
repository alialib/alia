#include <alia/kernel/signals/state.hpp>
#include <alia/test/ui/ui_system_rig.hpp>
#include <alia/test/ui/word_text_engine.hpp>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library/checkbox.hpp>
#include <alia/ui/library/labeled.hpp>

#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>

#include <doctest/doctest.h>

#include <vector>

using namespace alia;

namespace {

float const font_size = 20.f;

// what a labeled control looked like when it was drawn
struct drawn_control
{
    // vertical middle of the control
    float middle = 0.f;
    // baseline of each line of the label
    std::vector<float> baselines;
    // width of the region that responds to the pointer
    float row_width = 0.f;
};

// Emit a control directly in the column that `draw_labeled_control` provides.
struct in_column
{
    template<class Control>
    void
    operator()(ui_context, Control&& control) const
    {
        control();
    }
};

// Draw a 30x30 control that's labeled "one two three four" (180 pixels wide on
// a single line) in a column that's `width` pixels wide. `wrap` emits whatever
// goes between the column and the control.
template<class Layout, class Wrap = in_column>
drawn_control
draw_labeled_control(float width, Layout layout, Wrap wrap = {})
{
    alia::test::word_text_engine engine;
    drawn_control result;
    alia_typeface_id typeface = ALIA_TYPEFACE_ID_INVALID;
    alia::test::ui_system_rig rig(
        {int(width), 600}, [&](alia_ui_context* raw) {
            ui_context ctx(raw);
            alia_font_push(
                raw, alia_resolve_font(raw, alia_font{typeface, font_size}));
            column(ctx, [&]() {
                wrap(ctx, [&]() {
                    detail::labeled_bool_control(
                        ctx, "one two three four", layout, [&] {
                            alia_element_id const id
                                = alia_element_use_id(alia_ctx_kernel(ctx));
                            alia_vec2f const size = {30.f, 30.f};
                            if (is_refresh_event(ctx))
                            {
                                alia_layout_control_leaf_emit(raw, size, 0);
                            }
                            else
                            {
                                alia_box const box
                                    = alia_layout_consume_box(raw);
                                result.middle = box.min.y + box.size.y * 0.5f;
                            }
                            return id;
                        });
                });
            });
            alia_font_pop(raw);
        });
    typeface = alia_register_typeface(rig.ui, &engine.base, nullptr);
    alia_ui_mark_dirty(rig.ui);
    alia_ui_system_update(rig.ui);
    engine.drawn_words.clear();
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_DRAW);
    for (auto const& word : engine.drawn_words)
    {
        float const y = word.baseline_origin.y;
        if (result.baselines.empty() || result.baselines.back() != y)
            result.baselines.push_back(y);
    }
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    alia_mouse_hit_test_result hit = {};
    alia_ui_mouse_hit_test(rig.ui, width * 0.5f, result.middle, &hit);
    result.row_width = hit.region.size.x;
    return result;
}

void
check_lines_up_with_first_line(drawn_control const& drawn)
{
    float const cap_height
        = alia::test::word_text_engine::metrics_for(font_size).cap_height;
    REQUIRE(!drawn.baselines.empty());
    CHECK(
        drawn.middle
        == doctest::Approx(drawn.baselines[0] - cap_height * 0.5f));
}

} // namespace

TEST_CASE("labeled controls: the label wraps only when it has to")
{
    SUBCASE("with room for the label")
    {
        drawn_control const drawn
            = draw_labeled_control(400.f, default_layout);
        CHECK(drawn.baselines.size() == 1);
        check_lines_up_with_first_line(drawn);
    }
    SUBCASE("by default")
    {
        drawn_control const drawn
            = draw_labeled_control(170.f, default_layout);
        REQUIRE(drawn.baselines.size() == 2);
        CHECK(drawn.baselines[1] - drawn.baselines[0] == font_size);
        check_lines_up_with_first_line(drawn);
    }
    SUBCASE("with a typed pack")
    {
        drawn_control const drawn
            = draw_labeled_control(190.f, margin(10.f) | FILL_X);
        CHECK(drawn.baselines.size() == 2);
        check_lines_up_with_first_line(drawn);
    }
    SUBCASE("with erased options")
    {
        drawn_control const drawn
            = draw_labeled_control(170.f, layout_options(ALIGN_RIGHT));
        CHECK(drawn.baselines.size() == 2);
        check_lines_up_with_first_line(drawn);
    }
}

TEST_CASE("labeled controls: they only take the width that they need")
{
    // The control is as wide as it is on one line if there's room. That's the
    // width of its 30x30 control and 180 pixels of text, plus the spacing.
    float const wide = draw_labeled_control(400.f, default_layout).row_width;
    CHECK(wide > 210.f);
    CHECK(wide < 260.f);
    // With less room than that, it takes what there is.
    CHECK(draw_labeled_control(170.f, default_layout).row_width == 170.f);
    // It can still be told to fill its width.
    CHECK(draw_labeled_control(400.f, FILL_X).row_width == 400.f);
}

TEST_CASE("labeled controls: they keep to one line in a row and in a flow")
{
    // In a row that has room, or a flow that's wide enough, neither a growing
    // neighbor nor the flow makes the label wrap.
    auto const in_row = [](ui_context ctx, auto&& control) {
        row(ctx, [&]() {
            control();
            column(ctx, GROW, [&]() {});
        });
    };
    auto const in_flow = [](ui_context ctx, auto&& control) {
        flow(ctx, [&]() { control(); });
    };
    CHECK(
        draw_labeled_control(400.f, default_layout, in_row).baselines.size()
        == 1);
    CHECK(
        draw_labeled_control(400.f, default_layout, in_flow).baselines.size()
        == 1);
    CHECK(
        draw_labeled_control(170.f, default_layout, in_row).baselines.size()
        == 2);
    CHECK(
        draw_labeled_control(170.f, default_layout, in_flow).baselines.size()
        == 2);
}
