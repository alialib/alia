#include <alia/test/layout/layout_test_helpers.hpp>

#include <alia/abi/base/geometry/edge_offsets.h>
#include <alia/abi/base/geometry/vec2.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/impl/events.hpp>
#include <alia/ui/layout/api.hpp>

#include <doctest/doctest.h>

using namespace alia;
using namespace alia::layout_test;

TEST_CASE("layout row report box")
{
    alia_box container;
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 50.f), [&](ui_context ctx) {
        row(ctx, report_box(container), [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf);
        });
    });
    CHECK(check_box_eq(
        container, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(100.f, 50.f)));
    CHECK(check_box_eq(
        leaf, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout column report box")
{
    alia_box container;
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        column(ctx, report_box(container), [&]() {
            test_leaf(ctx, alia_vec2f_make(40.f, 20.f), NO_FLAGS, &leaf);
        });
    });
    CHECK(check_box_eq(
        container, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(100.f, 80.f)));
    CHECK(check_box_eq(
        leaf, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(40.f, 20.f)));
}

TEST_CASE("layout flow report box")
{
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 30.f), [&](ui_context ctx) {
        alia_layout_box_array boxes{};
        flow(ctx, report_boxes(boxes), [&]() {
            if (!is_refresh_event(ctx))
                CHECK(check_boxes_eq(boxes, {{{0.f, 0.f}, {100.f, 30.f}}}));
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf);
        });
    });
    CHECK(check_box_eq(
        leaf, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout grid report box")
{
    alia_box grid_box;
    alia_box row_box;
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 50.f), [&](ui_context ctx) {
        grid(ctx, report_box(grid_box), [&](alia_layout_grid_handle handle) {
            grid_row(ctx, handle, report_box(row_box), ALIGN_RIGHT, [&]() {
                test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf);
            });
        });
    });
    CHECK(check_box_eq(
        grid_box, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(100.f, 50.f)));
    CHECK(check_box_eq(
        row_box, alia_vec2f_make(80.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf, alia_vec2f_make(80.f, 0.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout edge offsets report box")
{
    alia_box outer;
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 100.f), [&](ui_context ctx) {
        if (is_refresh_event(ctx))
        {
            alia_layout_inset_begin(
                ctx,
                alia_edge_offsets_make_trbl(10.f, 10.f, 10.f, 10.f),
                ALIA_REPORT_BOX);
            test_leaf(ctx, alia_vec2f_make(50.f, 50.f));
            alia_layout_inset_end(ctx);
        }
        else
        {
            outer = alia_layout_consume_box(ctx);
            test_leaf(ctx, alia_vec2f_make(50.f, 50.f), FILL, &leaf);
        }
    });
    CHECK(check_box_eq(
        outer, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(100.f, 100.f)));
    CHECK(check_box_eq(
        leaf, alia_vec2f_make(10.f, 10.f), alia_vec2f_make(50.f, 50.f)));
}

TEST_CASE("layout empty inset reports its box without changing layout")
{
    alia_box box;
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            if (is_refresh_event(ctx))
            {
                alia_layout_inset_begin(
                    ctx, alia_edge_offsets{}, ALIA_REPORT_BOX);
                test_leaf(ctx, alia_vec2f_make(40.f, 20.f), ALIGN_RIGHT);
                alia_layout_inset_end(ctx);
            }
            else
            {
                box = alia_layout_consume_box(ctx);
                test_leaf(
                    ctx, alia_vec2f_make(40.f, 20.f), ALIGN_RIGHT, &leaf);
            }
        });
    });
    // The leaf is placed just as it would be without the inset, and the
    // inset reports the box that the column assigns (which the leaf is
    // aligned within).
    CHECK(check_box_eq(
        leaf, alia_vec2f_make(60.f, 0.f), alia_vec2f_make(40.f, 20.f)));
    CHECK(check_box_eq(
        box, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(100.f, 20.f)));
}

TEST_CASE("layout empty inset reports one box in a flow")
{
    // The content doesn't fit next to the leading leaf, so it moves to the
    // next line as a unit, and the inset reports a single box for it.
    alia_box box;
    alia_box leaves[2];
    run_layout_case(alia_vec2f_make(50.f, 50.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f));
            if (is_refresh_event(ctx))
            {
                alia_layout_inset_begin(
                    ctx, alia_edge_offsets{}, ALIA_REPORT_BOX);
                row(ctx, [&]() {
                    test_leaf(ctx, alia_vec2f_make(20.f, 10.f));
                    test_leaf(ctx, alia_vec2f_make(20.f, 10.f));
                });
                alia_layout_inset_end(ctx);
            }
            else
            {
                box = alia_layout_consume_box(ctx);
                row(ctx, [&]() {
                    test_leaf(
                        ctx,
                        alia_vec2f_make(20.f, 10.f),
                        NO_FLAGS,
                        &leaves[0]);
                    test_leaf(
                        ctx,
                        alia_vec2f_make(20.f, 10.f),
                        NO_FLAGS,
                        &leaves[1]);
                });
            }
        });
    });
    CHECK(check_box_eq(
        box, alia_vec2f_make(0.f, 10.f), alia_vec2f_make(40.f, 10.f)));
    CHECK(check_box_eq(
        leaves[0], alia_vec2f_make(0.f, 10.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaves[1], alia_vec2f_make(20.f, 10.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout containers without children report their boxes")
{
    // Check that the empty container that `emit` adds to a column reports a
    // box with the given height, and that the leaf after it still gets its own
    // box.
    auto check = [](float height, auto&& emit) {
        alia_box container;
        alia_box leaf;
        run_layout_case(alia_vec2f_make(100.f, 80.f), [&](ui_context ctx) {
            column(ctx, [&]() {
                emit(ctx, container);
                test_leaf(ctx, alia_vec2f_make(40.f, 20.f), NO_FLAGS, &leaf);
            });
        });
        CHECK(check_box_eq(
            container,
            alia_vec2f_make(0.f, 0.f),
            alia_vec2f_make(100.f, height)));
        CHECK(check_box_eq(
            leaf, alia_vec2f_make(0.f, height), alia_vec2f_make(40.f, 20.f)));
    };
    check(0.f, [](ui_context ctx, alia_box& box) {
        row(ctx, report_box(box), FILL, [] {});
    });
    check(0.f, [](ui_context ctx, alia_box& box) {
        column(ctx, report_box(box), FILL, [] {});
    });
    check(0.f, [](ui_context ctx, alia_box& box) {
        zstack(ctx, report_box(box), FILL, [] {});
    });
    check(0.f, [](ui_context ctx, alia_box& box) {
        grid(ctx, report_box(box), FILL, [](alia_layout_grid_handle) {});
    });
    check(8.f, [](ui_context ctx, alia_box& box) {
        inset(ctx, padding(4.f) | report_box(box), FILL, [] {});
    });
    check(0.f, [](ui_context ctx, alia_box& box) {
        block_flow(ctx, report_box(box), FILL, [] {});
    });
    check(30.f, [](ui_context ctx, alia_box& box) {
        block_flow(
            ctx, minimum_line_height(30.f) | report_box(box), FILL, [] {});
    });
}
