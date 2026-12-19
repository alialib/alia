#include <alia/test/layout/layout_test_helpers.hpp>

#include <alia/abi/base/geometry/edge_offsets.h>
#include <alia/abi/base/geometry/vec2.h>
#include <alia/ui/layout/api.hpp>

#include <doctest/doctest.h>

using namespace alia;
using namespace alia::layout_test;

TEST_CASE("inset fills its space and insets its child")
{
    alia_box box;
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        inset(
            ctx,
            report_box(box)
                | padding(alia_edge_offsets{
                    .left = 5.f, .right = 6.f, .top = 7.f, .bottom = 8.f}),
            [&]() { test_leaf(ctx, {20.f, 10.f}, FILL, &leaf); });
    });
    CHECK(check_box_eq(box, {0.f, 0.f}, {100.f, 80.f}));
    CHECK(check_box_eq(leaf, {5.f, 7.f}, {89.f, 65.f}));
}

TEST_CASE("inset applies its own alignment and reports where it ends up")
{
    alia_box box;
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        inset(
            ctx,
            report_box(box) | padding(5.f),
            ALIGN_RIGHT | CENTER_Y,
            [&]() { test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &leaf); });
    });
    CHECK(check_box_eq(box, {70.f, 30.f}, {30.f, 20.f}));
    CHECK(check_box_eq(leaf, {75.f, 35.f}, {20.f, 10.f}));
}

TEST_CASE("inset without flags leaves alignment to its child")
{
    alia_box box;
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            inset(ctx, report_box(box) | padding(5.f), [&]() {
                test_leaf(ctx, {20.f, 10.f}, ALIGN_RIGHT, &leaf);
            });
        });
    });
    CHECK(check_box_eq(box, {0.f, 0.f}, {100.f, 20.f}));
    CHECK(check_box_eq(leaf, {75.f, 5.f}, {20.f, 10.f}));
}

TEST_CASE("inset grows if it's asked to or if its child does")
{
    layout_flag_set outer = NO_FLAGS;
    layout_flag_set inner = NO_FLAGS;
    alia_box box;
    alia_box leaf;
    auto const run = [&] {
        run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
            column(ctx, [&]() {
                test_leaf(ctx, {20.f, 10.f});
                inset(ctx, report_box(box) | padding(5.f), outer, [&]() {
                    test_leaf(ctx, {20.f, 10.f}, inner | FILL, &leaf);
                });
            });
        });
    };

    run();
    CHECK(check_box_eq(box, {0.f, 10.f}, {100.f, 20.f}));

    outer = layout_flag_set(GROW);
    run();
    CHECK(check_box_eq(box, {0.f, 10.f}, {100.f, 70.f}));
    CHECK(check_box_eq(leaf, {5.f, 15.f}, {90.f, 60.f}));

    outer = NO_FLAGS;
    inner = layout_flag_set(GROW);
    run();
    CHECK(check_box_eq(box, {0.f, 10.f}, {100.f, 70.f}));
}

TEST_CASE("inset passes out the baseline of its child")
{
    layout_flag_set flags = NO_FLAGS;
    alia_box box;
    alia_box inside;
    alia_box outside;
    auto const run = [&] {
        run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
            row(ctx, [&]() {
                inset(ctx, report_box(box) | padding(5.f), flags, [&]() {
                    test_leaf(
                        ctx, {20.f, 10.f}, BASELINE_Y, &inside, 8.f, 2.f);
                });
                test_leaf(ctx, {20.f, 16.f}, BASELINE_Y, &outside, 12.f, 4.f);
            });
        });
    };

    run();
    CHECK(inside.min.y + 8.f == doctest::Approx(outside.min.y + 12.f));
    // Nothing places the inset itself, so it fills the row.
    CHECK(box.size.y == doctest::Approx(80.f));

    flags = layout_flag_set(BASELINE_Y);
    run();
    CHECK(inside.min.y + 8.f == doctest::Approx(outside.min.y + 12.f));
    CHECK(box.min.y == doctest::Approx(inside.min.y - 5.f));
    CHECK(box.size.y == doctest::Approx(20.f));
}

TEST_CASE("inset is a single box in a flow")
{
    // The box doesn't fit next to the leading leaf, so it moves to the next
    // line as a unit, with its padding on every side.
    alia_box box;
    alia_box leaf;
    alia_box next;
    run_layout_case(alia_vec2f_make(50.f, 60.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, {20.f, 10.f});
            inset(ctx, report_box(box) | padding(5.f), [&]() {
                test_leaf(ctx, {30.f, 10.f}, NO_FLAGS, &leaf);
            });
            test_leaf(ctx, {45.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(box, {0.f, 10.f}, {40.f, 20.f}));
    CHECK(check_box_eq(leaf, {5.f, 15.f}, {30.f, 10.f}));
    CHECK(check_box_eq(next, {0.f, 30.f}, {45.f, 10.f}));
}

TEST_CASE("inset scales its offsets")
{
    alia_box box;
    alia_box leaf;
    run_layout_case_with_scale(
        2.f, alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
            inset(
                ctx,
                report_box(box) | padding(5.f),
                ALIGN_LEFT | ALIGN_TOP,
                [&]() { test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &leaf); });
        });
    CHECK(check_box_eq(box, {0.f, 0.f}, {60.f, 40.f}));
    CHECK(check_box_eq(leaf, {10.f, 10.f}, {40.f, 20.f}));
}

TEST_CASE("inset allows negative offsets and no child")
{
    alia_box box;
    alia_box leaf;
    alia_box empty;
    alia_box next;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            inset(ctx, report_box(box) | padding(-2.f), ALIGN_LEFT, [&]() {
                test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &leaf);
            });
            // An empty one doesn't end up with a negative size.
            inset(ctx, report_box(empty) | padding(-2.f), ALIGN_LEFT, [] {});
            test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(box, {0.f, 0.f}, {16.f, 6.f}));
    CHECK(check_box_eq(leaf, {-2.f, -2.f}, {20.f, 10.f}));
    CHECK(check_box_eq(empty, {0.f, 6.f}, {0.f, 0.f}));
    CHECK(check_box_eq(next, {0.f, 6.f}, {20.f, 10.f}));
}
