#include <alia/test/layout/layout_test_helpers.hpp>

#include <alia/abi/base/geometry/edge_offsets.h>
#include <alia/abi/base/geometry/vec2.h>
#include <alia/ui/layout/api.hpp>

#include <doctest/doctest.h>

using namespace alia;
using namespace alia::layout_test;

TEST_CASE("margin adds space around a component")
{
    alia_box leaf;
    alia_box next;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            column(
                ctx,
                margin(alia_edge_offsets{
                    .left = 5.f, .right = 6.f, .top = 7.f, .bottom = 8.f}),
                [&]() { test_leaf(ctx, {20.f, 10.f}, FILL, &leaf); });
            test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(leaf, {5.f, 7.f}, {89.f, 10.f}));
    CHECK(check_box_eq(next, {0.f, 25.f}, {20.f, 10.f}));
}

TEST_CASE("margin keeps its child's alignment, growth and baseline")
{
    alia_box aligned;
    alia_box grown;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            row(ctx, margin(5.f) | ALIGN_RIGHT, [&]() {
                test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &aligned);
            });
            row(ctx, margin(5.f) | GROW, [&]() {
                test_leaf(ctx, {20.f, 10.f}, FILL, &grown);
            });
        });
    });
    CHECK(check_box_eq(aligned, {75.f, 5.f}, {20.f, 10.f}));
    CHECK(check_box_eq(grown, {5.f, 25.f}, {20.f, 50.f}));

    alia_box inside;
    alia_box outside;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        row(ctx, [&]() {
            row(ctx, margin(5.f) | BASELINE_Y, [&]() {
                test_leaf(ctx, {20.f, 10.f}, BASELINE_Y, &inside, 8.f, 2.f);
            });
            test_leaf(ctx, {20.f, 16.f}, BASELINE_Y, &outside, 12.f, 4.f);
        });
    });
    CHECK(inside.min.y + 8.f == doctest::Approx(outside.min.y + 12.f));
}

TEST_CASE("margin around inline content applies to each line")
{
    // The margined flow starts after the leading leaf and wraps once.
    alia_box leaves[4];
    alia_box next;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, {30.f, 10.f});
            flow(ctx, margin(5.f), [&]() {
                for (auto& leaf : leaves)
                    test_leaf(ctx, {30.f, 10.f}, NO_FLAGS, &leaf);
            });
            test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(leaves[0], {35.f, 5.f}, {30.f, 10.f}));
    CHECK(check_box_eq(leaves[1], {65.f, 5.f}, {30.f, 10.f}));
    CHECK(check_box_eq(leaves[2], {5.f, 25.f}, {30.f, 10.f}));
    CHECK(check_box_eq(leaves[3], {35.f, 25.f}, {30.f, 10.f}));
    CHECK(check_box_eq(next, {70.f, 20.f}, {20.f, 10.f}));
}

TEST_CASE("margin of a nested flow is outside of its boxes")
{
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        alia_layout_box_array boxes{};
        flow(ctx, [&]() {
            flow(ctx, report_boxes(boxes) | padding(3.f), margin(5.f), [&]() {
                if (!is_refresh_event(ctx))
                {
                    CHECK(check_boxes_eq(
                        boxes,
                        {{{5.f, 5.f}, {66.f, 16.f}},
                         {{5.f, 31.f}, {36.f, 16.f}}}));
                }
                for (int i = 0; i != 3; ++i)
                    test_leaf(ctx, {30.f, 10.f});
            });
        });
    });
}

TEST_CASE("margin around a block in a flow applies on every side")
{
    alia_box leaf;
    alia_box next;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            column(ctx, margin(8.f), [&]() {
                test_leaf(ctx, {30.f, 10.f}, NO_FLAGS, &leaf);
            });
            test_leaf(ctx, {95.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(leaf, {8.f, 8.f}, {30.f, 10.f}));
    CHECK(check_box_eq(next, {0.f, 26.f}, {95.f, 10.f}));
}

TEST_CASE("margin scales and can be negative or empty")
{
    alia_box leaf;
    run_layout_case_with_scale(
        2.f, alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
            row(ctx, margin(5.f), [&]() {
                test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &leaf);
            });
        });
    CHECK(check_box_eq(leaf, {10.f, 10.f}, {40.f, 20.f}));

    alia_box next;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            row(ctx, margin(-2.f), [&]() {
                test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &leaf);
            });
            alia_layout_margin_begin(ctx, alia_edge_offsets_make_uniform(3.f));
            alia_layout_margin_end(ctx);
            test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(leaf, {-2.f, -2.f}, {20.f, 10.f}));
    CHECK(check_box_eq(next, {0.f, 12.f}, {20.f, 10.f}));
}
