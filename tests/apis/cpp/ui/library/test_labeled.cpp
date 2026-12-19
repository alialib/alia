#include <alia/kernel/signals/state.hpp>
#include <alia/test/ui/ui_system_rig.hpp>
#include <alia/test/ui/word_text_engine.hpp>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library/checkbox.hpp>
#include <alia/ui/library/labeled.hpp>

#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/styling/context_api.h>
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
};

// Draw a 30x30 control that's labeled "one two three four" (180 pixels wide on
// a single line) in a column that's `width` pixels wide.
template<class Layout>
drawn_control
draw_labeled_control(float width, Layout layout)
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
                            alia_box const box = alia_layout_consume_box(raw);
                            result.middle = box.min.y + box.size.y * 0.5f;
                        }
                        return id;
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

TEST_CASE("labeled controls: the control lines up with its label")
{
    for (float width : {400.f, 120.f})
    {
        CAPTURE(width);
        drawn_control const drawn
            = draw_labeled_control(width, default_layout);
        CHECK(drawn.baselines.size() == 1);
        check_lines_up_with_first_line(drawn);
    }
}
