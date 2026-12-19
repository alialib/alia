#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/system/api.h>
#include <alia/impl/events.hpp>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

namespace {

// Emit a leaf that stands in for a line of text, and record where its baseline
// is placed.
void
text_like_leaf(
    alia_ui_context* ctx,
    float* baseline,
    alia_layout_flags_t flags = ALIA_BASELINE_Y)
{
    float const ascent = 12.f;
    if (alia::is_refresh_event(*ctx))
    {
        alia_layout_leaf_emit(
            ctx,
            alia_layout_content_metrics{
                .size = {40.f, 16.f}, .ascent = ascent, .descent = 4.f},
            flags);
        return;
    }
    *baseline = alia_layout_consume_box(ctx).min.y + ascent;
}

} // namespace

TEST_CASE("button: label shares a baseline with its neighbors in a row")
{
    float label_baseline = -1.f;
    float neighbor_baseline = -2.f;
    alia::test::ui_system_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_layout_row_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        alia_button_begin(ctx, 0, ALIA_DEFAULT_LAYOUT, nullptr);
        text_like_leaf(ctx, &label_baseline);
        alia_button_end(ctx);
        text_like_leaf(ctx, &neighbor_baseline);
        alia_layout_row_end(ctx);
    });
    alia_ui_system_update(rig.ui);
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    CHECK(label_baseline > 0.f);
    CHECK(label_baseline == doctest::Approx(neighbor_baseline));
}

TEST_CASE("button: centered label shares a baseline with its neighbors too")
{
    float label_baseline = -1.f;
    float neighbor_baseline = -2.f;
    alia::test::ui_system_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_layout_row_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        alia_button_begin(ctx, 0, ALIA_DEFAULT_LAYOUT, nullptr);
        text_like_leaf(ctx, &label_baseline, ALIA_CENTER_Y);
        alia_button_end(ctx);
        text_like_leaf(ctx, &neighbor_baseline);
        alia_layout_row_end(ctx);
    });
    alia_ui_system_update(rig.ui);
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    CHECK(label_baseline > 0.f);
    CHECK(label_baseline == doctest::Approx(neighbor_baseline));
}

TEST_CASE("button: grows when it's asked to")
{
    alia_layout_flags_t flags = ALIA_DEFAULT_LAYOUT;
    alia_box after = {};
    alia::test::ui_system_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        float baseline = 0.f;
        alia_layout_row_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        alia_button_begin(ctx, 0, flags, nullptr);
        text_like_leaf(ctx, &baseline);
        alia_button_end(ctx);
        if (alia::is_refresh_event(*ctx))
        {
            alia_layout_leaf_emit(
                ctx,
                alia_layout_content_metrics{.size = {40.f, 16.f}},
                ALIA_DEFAULT_LAYOUT);
        }
        else
        {
            after = alia_layout_consume_box(ctx);
        }
        alia_layout_row_end(ctx);
    });
    alia_ui_system_update(rig.ui);
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    CHECK(after.min.x < 200.f);

    flags = ALIA_GROW;
    alia_ui_system_update(rig.ui);
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    CHECK(after.min.x > 340.f);
}
