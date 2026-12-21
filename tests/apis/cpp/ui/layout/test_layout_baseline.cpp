#include <alia/test/layout/layout_test_helpers.hpp>

#include <alia/abi/base/geometry/vec2.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/ui/layout/api.hpp>

#include <doctest/doctest.h>

using namespace alia;
using namespace alia::layout_test;

TEST_CASE("layout row shared baseline y")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(60.f, 50.f), [&](ui_context ctx) {
        row(ctx, [&]() {
            test_leaf(
                ctx,
                alia_vec2f_make(20.f, 10.f),
                BASELINE_Y,
                &leaf1,
                8.f,
                2.f);
            test_leaf(
                ctx,
                alia_vec2f_make(20.f, 12.f),
                BASELINE_Y,
                &leaf2,
                4.f,
                8.f);
        });
    });
    // Shared row baseline at y=25; tops differ by ascent (25-8=17, 25-4=21).
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 17.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(20.f, 21.f), alia_vec2f_make(20.f, 12.f)));
}

TEST_CASE("layout row baseline group align top")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(60.f, 50.f), [&](ui_context ctx) {
        row(ctx, BASELINE_GROUP_ALIGN_TOP, [&]() {
            test_leaf(
                ctx,
                alia_vec2f_make(20.f, 10.f),
                BASELINE_Y,
                &leaf1,
                8.f,
                2.f);
            test_leaf(
                ctx,
                alia_vec2f_make(20.f, 12.f),
                BASELINE_Y,
                &leaf2,
                4.f,
                8.f);
        });
    });
    // Group pinned to top; shared baseline at y=8 within the row.
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(20.f, 4.f), alia_vec2f_make(20.f, 12.f)));
}

TEST_CASE("layout baseline-aligned zstack joins its row's baseline group")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(60.f, 50.f), [&](ui_context ctx) {
        row(ctx, [&]() {
            test_leaf(
                ctx,
                alia_vec2f_make(20.f, 10.f),
                BASELINE_Y,
                &leaf1,
                8.f,
                2.f);
            zstack(ctx, BASELINE_Y, [&]() {
                test_leaf(
                    ctx,
                    alia_vec2f_make(20.f, 12.f),
                    BASELINE_Y | ALIGN_LEFT,
                    &leaf2,
                    4.f,
                    8.f);
            });
        });
    });
    // The stack reports its layer's ascent and descent, so this is the same
    // as "layout row shared baseline y".
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 17.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(20.f, 21.f), alia_vec2f_make(20.f, 12.f)));
}

// In the next two tests, a baseline-aligned container holds a 30-pixel leaf
// that isn't baseline-aligned, so it's taller than its baseline group (whose
// ascent is 4 and descent is 8), and it centers the group, with the baseline
// at y=13. It has to report that as its ascent (and the remaining 17 as its
// descent) for its group to line up with its neighbors. The outer row is
// then 30 tall, and centering it in 50 puts the shared baseline at y=23.

TEST_CASE("layout taller baseline-aligned row reports where its baseline is")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(60.f, 50.f), [&](ui_context ctx) {
        row(ctx, [&]() {
            test_leaf(
                ctx,
                alia_vec2f_make(20.f, 10.f),
                BASELINE_Y,
                &leaf1,
                8.f,
                2.f);
            row(ctx, BASELINE_Y, [&]() {
                test_leaf(ctx, alia_vec2f_make(20.f, 30.f));
                test_leaf(
                    ctx,
                    alia_vec2f_make(20.f, 12.f),
                    BASELINE_Y,
                    &leaf2,
                    4.f,
                    8.f);
            });
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 15.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(40.f, 19.f), alia_vec2f_make(20.f, 12.f)));
}

TEST_CASE("layout taller baseline-aligned zstack reports where its baseline is")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(60.f, 50.f), [&](ui_context ctx) {
        row(ctx, [&]() {
            test_leaf(
                ctx,
                alia_vec2f_make(20.f, 10.f),
                BASELINE_Y,
                &leaf1,
                8.f,
                2.f);
            // This is a badge, with a background that's taller than its
            // label.
            zstack(ctx, BASELINE_Y, [&]() {
                test_leaf(ctx, alia_vec2f_make(20.f, 30.f));
                test_leaf(
                    ctx,
                    alia_vec2f_make(20.f, 12.f),
                    BASELINE_Y | ALIGN_LEFT,
                    &leaf2,
                    4.f,
                    8.f);
            });
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 15.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(20.f, 19.f), alia_vec2f_make(20.f, 12.f)));
}

TEST_CASE("layout column baseline cross stacks children")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(50.f, 60.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            test_leaf(
                ctx,
                alia_vec2f_make(40.f, 10.f),
                BASELINE_CROSS,
                &leaf1,
                8.f,
                2.f);
            test_leaf(
                ctx,
                alia_vec2f_make(40.f, 12.f),
                BASELINE_CROSS,
                &leaf2,
                4.f,
                8.f);
        });
    });
    // BASELINE_CROSS is the cross-axis baseline flag for column children (X is
    // cross).
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(50.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(0.f, 10.f), alia_vec2f_make(50.f, 12.f)));
    CHECK(leaf2.min.y == leaf1.min.y + leaf1.size.y);
}

TEST_CASE("layout flow line height from tallest fragment")
{
    alia_box short_leaf;
    alia_box tall_leaf;
    run_layout_case(alia_vec2f_make(50.f, 50.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(
                ctx,
                alia_vec2f_make(20.f, 8.f),
                NO_FLAGS,
                &short_leaf,
                6.f,
                2.f);
            test_leaf(
                ctx,
                alia_vec2f_make(20.f, 16.f),
                NO_FLAGS,
                &tall_leaf,
                12.f,
                4.f);
        });
    });
    CHECK(check_box_eq(
        short_leaf, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 8.f)));
    CHECK(check_box_eq(
        tall_leaf, alia_vec2f_make(20.f, 0.f), alia_vec2f_make(20.f, 16.f)));
}

TEST_CASE("layout row only lines up the children that are baseline-aligned")
{
    // The first leaf has a baseline, but it isn't aligned by it, so the other
    // two are centered as a group in its height. (Their shared baseline is 12
    // pixels from the top of the group, which is 16 tall.)
    alia_box tall;
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(100.f, 100.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            row(ctx, [&]() {
                test_leaf(ctx, {40.f, 40.f}, ALIGN_TOP, &tall, 32.f, 8.f);
                test_leaf(ctx, {20.f, 16.f}, BASELINE_Y, &leaf1, 12.f, 4.f);
                test_leaf(ctx, {20.f, 10.f}, BASELINE_Y, &leaf2, 8.f, 2.f);
            });
        });
    });
    CHECK(check_box_eq(tall, {0.f, 0.f}, {40.f, 40.f}));
    CHECK(check_box_eq(leaf1, {40.f, 12.f}, {20.f, 16.f}));
    CHECK(check_box_eq(leaf2, {60.f, 16.f}, {20.f, 10.f}));
}

TEST_CASE("layout spacing doesn't give a component a baseline")
{
    alia_box plain;
    alia_box text;
    run_layout_case(alia_vec2f_make(100.f, 100.f), [&](ui_context ctx) {
        alia_spacing_push(ctx, 5.f);
        column(ctx, [&]() {
            row(ctx, [&]() {
                test_leaf(ctx, {20.f, 40.f}, NO_FLAGS, &plain);
                test_leaf(
                    ctx, {20.f, 16.f}, BASELINE_Y | FLUSH, &text, 12.f, 4.f);
            });
        });
        alia_spacing_pop(ctx);
    });
    CHECK(check_box_eq(plain, {5.f, 5.f}, {20.f, 40.f}));
    CHECK(check_box_eq(text, {30.f, 17.f}, {20.f, 16.f}));
}

// Check that a baseline-aligned container or wrapper lines up with its
// neighbor by the baseline of its content, even if the content isn't aligned
// by it. `emit` takes the context and a function that emits the content.
template<class Emit>
static void
check_reports_content_baseline(Emit emit)
{
    for (auto content_flags :
         {layout_flag_set(BASELINE_Y), layout_flag_set(CENTER_Y)})
    {
        alia_box content;
        alia_box neighbor;
        run_layout_case(alia_vec2f_make(200.f, 100.f), [&](ui_context ctx) {
            column(ctx, [&]() {
                row(ctx, [&]() {
                    emit(ctx, [&]() {
                        test_leaf(
                            ctx,
                            {40.f, 16.f},
                            content_flags,
                            &content,
                            12.f,
                            4.f);
                    });
                    test_leaf(
                        ctx, {40.f, 34.f}, BASELINE_Y, &neighbor, 28.f, 6.f);
                });
            });
        });
        CHECK(
            content.min.y + 12.f == doctest::Approx(neighbor.min.y + 28.f));
    }
}

TEST_CASE("layout content that isn't baseline-aligned still has a baseline")
{
    SUBCASE("row")
    {
        check_reports_content_baseline([](ui_context ctx, auto const& fn) {
            row(ctx, BASELINE_Y, fn);
        });
    }
    SUBCASE("row in a column")
    {
        check_reports_content_baseline([](ui_context ctx, auto const& fn) {
            column(ctx, BASELINE_Y, [&]() { row(ctx, fn); });
        });
    }
    SUBCASE("zstack")
    {
        check_reports_content_baseline([](ui_context ctx, auto const& fn) {
            zstack(ctx, BASELINE_Y, [&]() {
                test_leaf(ctx, {40.f, 24.f});
                fn();
            });
        });
    }
    SUBCASE("flow")
    {
        check_reports_content_baseline([](ui_context ctx, auto const& fn) {
            flow(ctx, padding(3.f), BASELINE_Y, fn);
        });
    }
    SUBCASE("block flow")
    {
        check_reports_content_baseline([](ui_context ctx, auto const& fn) {
            block_flow(ctx, BASELINE_Y, fn);
        });
    }
    SUBCASE("inset")
    {
        check_reports_content_baseline([](ui_context ctx, auto const& fn) {
            inset(ctx, padding(5.f), BASELINE_Y, fn);
        });
    }
    SUBCASE("margin and transparent inset")
    {
        check_reports_content_baseline([](ui_context ctx, auto const& fn) {
            row(ctx, BASELINE_Y, [&]() {
                row(ctx, margin(4.f), [&]() {
                    inset(ctx, padding(5.f), fn);
                });
            });
        });
    }
}

TEST_CASE("layout aligned content decides a row's baseline over other content")
{
    alia_box centered;
    alia_box aligned;
    alia_box neighbor;
    run_layout_case(alia_vec2f_make(200.f, 100.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            row(ctx, [&]() {
                row(ctx, BASELINE_Y, [&]() {
                    test_leaf(
                        ctx, {20.f, 30.f}, CENTER_Y, &centered, 28.f, 2.f);
                    test_leaf(
                        ctx, {20.f, 16.f}, BASELINE_Y, &aligned, 12.f, 4.f);
                });
                test_leaf(ctx, {20.f, 10.f}, BASELINE_Y, &neighbor, 8.f, 2.f);
            });
        });
    });
    CHECK(check_box_eq(centered, {0.f, 0.f}, {20.f, 30.f}));
    CHECK(check_box_eq(aligned, {20.f, 7.f}, {20.f, 16.f}));
    CHECK(check_box_eq(neighbor, {40.f, 11.f}, {20.f, 10.f}));
}

// Check that text beside something taller lines up with its neighbor when both
// are in a baseline-aligned container. `emit` takes the context and a function
// that emits the content.
template<class Emit>
static void
check_taller_line(Emit emit)
{
    alia_box tall;
    alia_box text;
    alia_box neighbor;
    run_layout_case(alia_vec2f_make(200.f, 100.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            row(ctx, [&]() {
                test_leaf(ctx, {20.f, 16.f}, BASELINE_Y, &neighbor, 12.f, 4.f);
                emit(ctx, [&]() {
                    test_leaf(ctx, {10.f, 40.f}, NO_FLAGS, &tall);
                    test_leaf(ctx, {20.f, 16.f}, BASELINE_Y, &text, 12.f, 4.f);
                });
            });
        });
    });
    // The text is centered beside the tall leaf.
    CHECK(check_box_eq(neighbor, {0.f, 12.f}, {20.f, 16.f}));
    CHECK(check_box_eq(tall, {20.f, 0.f}, {10.f, 40.f}));
    CHECK(check_box_eq(text, {30.f, 12.f}, {20.f, 16.f}));
}

TEST_CASE("layout containers with taller lines report where their baseline is")
{
    SUBCASE("flow")
    {
        check_taller_line([](ui_context ctx, auto const& fn) {
            flow(ctx, BASELINE_Y | GROW, fn);
        });
    }
    SUBCASE("block flow")
    {
        check_taller_line([](ui_context ctx, auto const& fn) {
            block_flow(ctx, BASELINE_Y | GROW, fn);
        });
    }
    SUBCASE("grid row")
    {
        check_taller_line([](ui_context ctx, auto const& fn) {
            grid(ctx, BASELINE_Y, [&](alia_layout_grid_handle handle) {
                grid_row(ctx, handle, BASELINE_Y, fn);
            });
        });
    }
}
