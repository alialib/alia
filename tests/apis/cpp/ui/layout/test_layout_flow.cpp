#include <alia/test/layout/layout_test_helpers.hpp>

#include <alia/abi/base/geometry/edge_offsets.h>
#include <alia/abi/base/geometry/vec2.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/layout/protocol.h>
#include <alia/abi/ui/layout/utilities.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>
#include <alia/ui/layout/api.hpp>

#include <doctest/doctest.h>

using namespace alia;
using namespace alia::layout_test;

TEST_CASE("layout horizontal flow single line")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(50.f, 50.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_spacer(ctx, alia_vec2f_make(10.f, 20.f));
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_spacer(ctx, alia_vec2f_make(30.f, 20.f));
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), FILL, &leaf2);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(10.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(30.f, 20.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow inside column")
{
    alia_box flow_leaf;
    alia_box column_leaf;
    run_layout_case(alia_vec2f_make(50.f, 100.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            flow(ctx, [&]() {
                test_spacer(ctx, alia_vec2f_make(10.f, 20.f));
                test_leaf(
                    ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &flow_leaf);
                test_spacer(ctx, alia_vec2f_make(30.f, 20.f));
                test_leaf(ctx, alia_vec2f_make(20.f, 10.f), FILL);
            });
            test_leaf(
                ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &column_leaf);
        });
    });
    CHECK(check_box_eq(
        flow_leaf, alia_vec2f_make(10.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        column_leaf, alia_vec2f_make(0.f, 40.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow line wrap")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(35.f, 50.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(0.f, 10.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow that's narrower than its first fragment")
{
    // The first fragment doesn't fit, but wrapping wouldn't help, so it's
    // still on the first line.
    alia_box leaves[3];
    alia_box after;
    run_layout_case(alia_vec2f_make(10.f, 100.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            flow(ctx, line_gap(5.f), FILL, [&]() {
                for (alia_box& leaf : leaves)
                {
                    test_leaf(
                        ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf);
                }
            });
            test_leaf(ctx, alia_vec2f_make(10.f, 10.f), NO_FLAGS, &after);
        });
    });
    CHECK(check_box_eq(
        leaves[0], alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaves[1], alia_vec2f_make(0.f, 15.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaves[2], alia_vec2f_make(0.f, 30.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        after, alia_vec2f_make(0.f, 40.f), alia_vec2f_make(10.f, 10.f)));
}

TEST_CASE("layout block flow vertical stack")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(50.f, 50.f), [&](ui_context ctx) {
        block_flow(ctx, [&]() {
            test_spacer(ctx, alia_vec2f_make(20.f, 20.f));
            test_leaf(ctx, alia_vec2f_make(10.f, 20.f), FILL, &leaf1);
            test_spacer(ctx, alia_vec2f_make(20.f, 10.f));
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), FILL, &leaf2);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(20.f, 0.f), alia_vec2f_make(10.f, 20.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(0.f, 20.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow justify space between single line")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(100.f, 20.f), [&](ui_context ctx) {
        flow(ctx, JUSTIFY_SPACE_BETWEEN, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_flow_spring(ctx);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(20.f, 0.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow justify space between full line")
{
    alia_box leaf1;
    alia_box leaf2;
    alia_box leaf3;
    alia_box leaf4;
    run_layout_case(alia_vec2f_make(70.f, 30.f), [&](ui_context ctx) {
        flow(ctx, JUSTIFY_SPACE_BETWEEN, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_flow_spring(ctx);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
            test_flow_spring(ctx);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf3);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf4);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(25.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf3, alia_vec2f_make(50.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf4, alia_vec2f_make(0.f, 10.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow justify space around full line")
{
    alia_box leaf1;
    alia_box leaf2;
    alia_box leaf3;
    alia_box leaf4;
    run_layout_case(alia_vec2f_make(70.f, 30.f), [&](ui_context ctx) {
        flow(ctx, JUSTIFY_SPACE_AROUND, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_flow_spring(ctx);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
            test_flow_spring(ctx);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf3);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf4);
        });
    });
    CHECK(check_box_near(
        leaf1, alia_vec2f_make(1.6666667f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_near(
        leaf2, alia_vec2f_make(25.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_near(
        leaf3, alia_vec2f_make(48.333332f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf4, alia_vec2f_make(0.f, 10.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow justify space evenly full line")
{
    alia_box leaf1;
    alia_box leaf2;
    alia_box leaf3;
    alia_box leaf4;
    run_layout_case(alia_vec2f_make(70.f, 30.f), [&](ui_context ctx) {
        flow(ctx, JUSTIFY_SPACE_EVENLY, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_flow_spring(ctx);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
            test_flow_spring(ctx);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf3);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf4);
        });
    });
    CHECK(check_box_near(
        leaf1, alia_vec2f_make(2.5f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_near(
        leaf2, alia_vec2f_make(25.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_near(
        leaf3, alia_vec2f_make(47.5f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf4, alia_vec2f_make(0.f, 10.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow justify end")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(100.f, 20.f), [&](ui_context ctx) {
        flow(ctx, JUSTIFY_END, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(60.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(80.f, 0.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow justify center")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(100.f, 20.f), [&](ui_context ctx) {
        flow(ctx, JUSTIFY_CENTER, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(30.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(50.f, 0.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow line gap")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(35.f, 50.f), [&](ui_context ctx) {
        flow(ctx, line_gap(10.f), [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(0.f, 20.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow minimum line height")
{
    alia_box leaf;
    run_layout_case(alia_vec2f_make(50.f, 50.f), [&](ui_context ctx) {
        flow(ctx, minimum_line_height(30.f), [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf);
        });
    });
    CHECK(check_box_eq(
        leaf, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout block flow justify center")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(50.f, 100.f), [&](ui_context ctx) {
        block_flow(ctx, JUSTIFY_CENTER, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(5.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(25.f, 0.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout block flow wraps against resolved width")
{
    alia_box leaf1;
    alia_box leaf2;
    auto const run = [&](float width) {
        run_layout_case(alia_vec2f_make(width, 50.f), [&](ui_context ctx) {
            block_flow(ctx, CENTER_X, [&]() {
                test_leaf(ctx, alia_vec2f_make(40.f, 10.f), NO_FLAGS, &leaf1);
                test_leaf(ctx, alia_vec2f_make(40.f, 10.f), NO_FLAGS, &leaf2);
            });
        });
    };
    // Both children fit on a line, so the block flow is 80 wide, and that's
    // what's centered.
    run(100.f);
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(10.f, 0.f), alia_vec2f_make(40.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(50.f, 0.f), alia_vec2f_make(40.f, 10.f)));
    // Otherwise, it takes all of the width and wraps.
    run(70.f);
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(40.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(0.f, 10.f), alia_vec2f_make(40.f, 10.f)));
}

TEST_CASE("block flow puts its line gap between all of its lines")
{
    alia_box boxes[3];
    alia_box next;
    run_layout_case(alia_vec2f_make(50.f, 100.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            block_flow(ctx, line_gap(5.f), [&]() {
                for (auto& box : boxes)
                    test_leaf(ctx, {40.f, 10.f}, NO_FLAGS, &box);
            });
            test_leaf(ctx, {40.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(boxes[0].min.y == 0.f);
    CHECK(boxes[1].min.y == 15.f);
    CHECK(boxes[2].min.y == 30.f);
    CHECK(next.min.y == 40.f);
}

TEST_CASE("layout flow incomplete line justify")
{
    alia_box leaf1;
    alia_box leaf2;
    alia_box leaf3;
    run_layout_case(alia_vec2f_make(45.f, 40.f), [&](ui_context ctx) {
        flow(ctx, JUSTIFY_SPACE_BETWEEN, FILL, [&]() {
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf1);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf2);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf3);
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(20.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf3, alia_vec2f_make(0.f, 10.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow growth override passthrough")
{
    alia_box plain_a;
    alia_box plain_b;
    alia_box plain_c;
    run_layout_case(alia_vec2f_make(100.f, 30.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, alia_vec2f_make(10.f, 10.f), NO_FLAGS, &plain_a);
            test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &plain_b);
            test_leaf(ctx, alia_vec2f_make(15.f, 10.f), NO_FLAGS, &plain_c);
        });
    });

    alia_box wrapped_a;
    alia_box wrapped_b;
    alia_box wrapped_c;
    run_layout_case(alia_vec2f_make(100.f, 30.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, alia_vec2f_make(10.f, 10.f), NO_FLAGS, &wrapped_a);
            growth_override(ctx, 2.f, [&]() {
                test_leaf(
                    ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &wrapped_b);
            });
            test_leaf(ctx, alia_vec2f_make(15.f, 10.f), NO_FLAGS, &wrapped_c);
        });
    });

    CHECK(check_box_eq(wrapped_a, plain_a.min, plain_a.size));
    CHECK(check_box_eq(wrapped_b, plain_b.min, plain_b.size));
    CHECK(check_box_eq(wrapped_c, plain_c.min, plain_c.size));
}

TEST_CASE("layout flow edge offsets single leaf")
{
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 50.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            flow(
                ctx,
                padding(alia_edge_offsets_make_trbl(2.f, 5.f, 2.f, 5.f)),
                [&]() {
                    test_leaf(
                        ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf);
                });
        });
    });
    CHECK(check_box_eq(
        leaf, alia_vec2f_make(5.f, 2.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow edge offsets between plain leaves")
{
    alia_box leaf_a;
    alia_box leaf_b;
    alia_box leaf_c;
    run_layout_case(alia_vec2f_make(100.f, 30.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, alia_vec2f_make(10.f, 10.f), NO_FLAGS, &leaf_a);
            flow(
                ctx,
                padding(alia_edge_offsets_make_trbl(0.f, 5.f, 0.f, 5.f)),
                [&]() {
                    test_leaf(
                        ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf_b);
                });
            test_leaf(ctx, alia_vec2f_make(15.f, 10.f), NO_FLAGS, &leaf_c);
        });
    });
    CHECK(check_box_eq(
        leaf_a, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(10.f, 10.f)));
    CHECK(check_box_eq(
        leaf_b, alia_vec2f_make(15.f, 0.f), alia_vec2f_make(20.f, 10.f)));
    CHECK(check_box_eq(
        leaf_c, alia_vec2f_make(40.f, 0.f), alia_vec2f_make(15.f, 10.f)));
}

TEST_CASE("layout flow edge offsets line wrap")
{
    alia_box leaf_a;
    alia_box leaf_b;
    run_layout_case(alia_vec2f_make(35.f, 50.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, alia_vec2f_make(10.f, 10.f), NO_FLAGS, &leaf_a);
            flow(
                ctx,
                padding(alia_edge_offsets_make_trbl(0.f, 8.f, 0.f, 8.f)),
                [&]() {
                    test_leaf(
                        ctx, alia_vec2f_make(15.f, 10.f), NO_FLAGS, &leaf_b);
                });
        });
    });
    CHECK(check_box_eq(
        leaf_a, alia_vec2f_make(0.f, 0.f), alia_vec2f_make(10.f, 10.f)));
    CHECK(check_box_eq(
        leaf_b, alia_vec2f_make(8.f, 10.f), alia_vec2f_make(15.f, 10.f)));
}

TEST_CASE("layout flow edge offsets groups multiple children")
{
    alia_box leaf1;
    alia_box leaf2;
    run_layout_case(alia_vec2f_make(100.f, 30.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            flow(
                ctx,
                padding(alia_edge_offsets_make_trbl(0.f, 5.f, 0.f, 5.f)),
                [&]() {
                    test_leaf(
                        ctx, alia_vec2f_make(10.f, 10.f), NO_FLAGS, &leaf1);
                    test_leaf(
                        ctx, alia_vec2f_make(15.f, 10.f), NO_FLAGS, &leaf2);
                });
        });
    });
    CHECK(check_box_eq(
        leaf1, alia_vec2f_make(5.f, 0.f), alia_vec2f_make(10.f, 10.f)));
    CHECK(check_box_eq(
        leaf2, alia_vec2f_make(15.f, 0.f), alia_vec2f_make(15.f, 10.f)));
}

TEST_CASE("layout flow edge offsets report box single line")
{
    alia_box leaf;
    run_layout_case(alia_vec2f_make(100.f, 30.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, alia_vec2f_make(10.f, 10.f));
            if (is_refresh_event(ctx))
            {
                alia_layout_flow_begin(
                    ctx,
                    ALIA_REPORT_BOX,
                    alia_edge_offsets_make_trbl(0.f, 5.f, 0.f, 5.f),
                    0.f,
                    0.f,
                    0.f);
                test_leaf(ctx, alia_vec2f_make(20.f, 10.f));
                alia_layout_flow_end(ctx);
            }
            else
            {
                alia_layout_box_array const boxes
                    = alia_layout_consume_box_array(ctx);
                CHECK(boxes.count == 1);
                CHECK(check_box_eq(
                    boxes.boxes[0],
                    alia_vec2f_make(10.f, 0.f),
                    alia_vec2f_make(30.f, 10.f)));
                test_leaf(ctx, alia_vec2f_make(20.f, 10.f), NO_FLAGS, &leaf);
            }
        });
    });
    CHECK(check_box_eq(
        leaf, alia_vec2f_make(15.f, 0.f), alia_vec2f_make(20.f, 10.f)));
}

TEST_CASE("layout flow edge offsets report box wrapped lines")
{
    run_layout_case(alia_vec2f_make(40.f, 50.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            if (is_refresh_event(ctx))
            {
                alia_layout_flow_begin(
                    ctx,
                    ALIA_REPORT_BOX,
                    alia_edge_offsets_make_trbl(0.f, 4.f, 0.f, 4.f),
                    0.f,
                    0.f,
                    0.f);
                test_leaf(ctx, alia_vec2f_make(20.f, 10.f));
                test_leaf(ctx, alia_vec2f_make(20.f, 10.f));
                alia_layout_flow_end(ctx);
            }
            else
            {
                alia_layout_box_array const boxes
                    = alia_layout_consume_box_array(ctx);
                CHECK(boxes.count == 2);
                CHECK(check_box_eq(
                    boxes.boxes[0],
                    alia_vec2f_make(0.f, 0.f),
                    alia_vec2f_make(28.f, 10.f)));
                CHECK(check_box_eq(
                    boxes.boxes[1],
                    alia_vec2f_make(0.f, 10.f),
                    alia_vec2f_make(28.f, 10.f)));
                test_leaf(ctx, alia_vec2f_make(20.f, 10.f));
                test_leaf(ctx, alia_vec2f_make(20.f, 10.f));
            }
        });
    });
}

TEST_CASE("nested flow applies its padding to each line")
{
    alia_box first;
    alia_box leaves[3];
    alia_box next;
    run_layout_case(alia_vec2f_make(60.f, 100.f), [&](ui_context ctx) {
        alia_layout_box_array boxes{};
        flow(ctx, [&]() {
            test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &first);
            flow(
                ctx,
                report_boxes(boxes)
                    | padding(
                        alia_edge_offsets{
                            .left = 4.f,
                            .right = 4.f,
                            .top = 3.f,
                            .bottom = 2.f}),
                [&]() {
                    if (!is_refresh_event(ctx))
                    {
                        CHECK(check_boxes_eq(
                            boxes,
                            {{{20.f, 0.f}, {28.f, 15.f}},
                             {{0.f, 15.f}, {48.f, 15.f}}}));
                    }
                    for (auto& leaf : leaves)
                        test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &leaf);
                });
            test_leaf(ctx, {50.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(first, {0.f, 0.f}, {20.f, 10.f}));
    CHECK(check_box_eq(leaves[0], {24.f, 3.f}, {20.f, 10.f}));
    CHECK(check_box_eq(leaves[1], {4.f, 18.f}, {20.f, 10.f}));
    CHECK(check_box_eq(leaves[2], {24.f, 18.f}, {20.f, 10.f}));
    CHECK(check_box_eq(next, {0.f, 30.f}, {50.f, 10.f}));
}

TEST_CASE("nested flow reports a box for each line")
{
    run_layout_case(alia_vec2f_make(60.f, 100.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_leaf(ctx, {20.f, 10.f});
            alia_layout_flow_begin(
                ctx,
                ALIA_REPORT_BOX,
                alia_edge_offsets_make_uniform(2.f),
                0.f,
                0.f,
                0.f);
            if (!is_refresh_event(ctx))
            {
                CHECK(check_boxes_eq(
                    alia_layout_consume_box_array(ctx),
                    {{{20.f, 0.f}, {24.f, 14.f}},
                     {{0.f, 14.f}, {36.f, 24.f}}}));
            }
            test_leaf(ctx, {20.f, 10.f});
            // A run inside of the run has padding of its own, which the outer
            // one's boxes surround.
            flow(ctx, padding(3.f), [&]() { test_leaf(ctx, {26.f, 14.f}); });
            alia_layout_flow_end(ctx);
        });
    });
}

TEST_CASE("nested flow lines up with the baseline around it")
{
    alia_box outside;
    alia_box inside;
    run_layout_case(alia_vec2f_make(100.f, 50.f), [&](ui_context ctx) {
        alia_layout_box_array boxes{};
        flow(ctx, [&]() {
            test_leaf(ctx, {20.f, 10.f}, BASELINE_Y, &outside, 8.f, 2.f);
            flow(ctx, report_boxes(boxes) | padding(4.f), [&]() {
                if (!is_refresh_event(ctx))
                    CHECK(
                        check_boxes_eq(boxes, {{{20.f, 0.f}, {28.f, 24.f}}}));
                test_leaf(ctx, {20.f, 16.f}, BASELINE_Y, &inside, 12.f, 4.f);
            });
        });
    });
    CHECK(check_box_eq(inside, {24.f, 4.f}, {20.f, 16.f}));
    CHECK(check_box_eq(outside, {0.f, 8.f}, {20.f, 10.f}));
}

TEST_CASE("flow has its padding around all of its lines when it isn't nested")
{
    alia_box leaves[2];
    alia_box next;
    run_layout_case(alia_vec2f_make(40.f, 100.f), [&](ui_context ctx) {
        alia_layout_box_array boxes{};
        column(ctx, [&]() {
            flow(ctx, report_boxes(boxes) | padding(5.f), [&]() {
                if (!is_refresh_event(ctx))
                    CHECK(check_boxes_eq(boxes, {{{0.f, 0.f}, {40.f, 30.f}}}));
                for (auto& leaf : leaves)
                    test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &leaf);
            });
            test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(leaves[0], {5.f, 5.f}, {20.f, 10.f}));
    CHECK(check_box_eq(leaves[1], {5.f, 15.f}, {20.f, 10.f}));
    CHECK(check_box_eq(next, {0.f, 30.f}, {20.f, 10.f}));
}

TEST_CASE("nested flow's boxes surround content that isn't on the baseline")
{
    alia_box text;
    alia_box plain;
    run_layout_case(alia_vec2f_make(200.f, 100.f), [&](ui_context ctx) {
        alia_spacing_push(ctx, 6.f);
        alia_layout_box_array boxes{};
        flow(ctx, [&]() {
            test_leaf(ctx, {40.f, 40.f}, BASELINE_Y | FLUSH, &text, 32.f, 8.f);
            flow(ctx, report_boxes(boxes), [&]() {
                if (!is_refresh_event(ctx))
                    CHECK(
                        check_boxes_eq(boxes, {{{40.f, 0.f}, {32.f, 22.f}}}));
                test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &plain);
            });
        });
        alia_spacing_pop(ctx);
    });
    CHECK(check_box_eq(text, {0.f, 0.f}, {40.f, 40.f}));
    CHECK(check_box_eq(plain, {46.f, 6.f}, {20.f, 10.f}));
}

TEST_CASE("nested flow without content takes part in the outer one")
{
    alia_box next;
    run_layout_case(alia_vec2f_make(100.f, 50.f), [&](ui_context ctx) {
        alia_layout_box_array boxes{};
        flow(ctx, [&]() {
            flow(ctx, line_gap(5.f), [] {});
            flow(ctx, report_boxes(boxes), [&]() { CHECK(boxes.count == 0); });
            test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(next, {0.f, 0.f}, {20.f, 10.f}));
}

namespace {

// layout node that emits a single 10-pixel-high flow fragment with the given
// width and flags
struct test_fragment_node
{
    alia_layout_node base;
    float width;
    unsigned flags;
};

alia_horizontal_requirements
test_fragment_measure_horizontal(
    alia_measurement_context*, alia_main_axis_index, alia_layout_node* node)
{
    float const width = reinterpret_cast<test_fragment_node*>(node)->width;
    return {.min_size = width, .natural_size = width, .growth_factor = 0};
}

alia_vertical_requirements
test_fragment_measure_vertical(
    alia_measurement_context*, alia_main_axis_index, alia_layout_node*, float)
{
    return {.min_size = 10, .natural_size = 10, .growth_factor = 0};
}

void
test_fragment_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index,
    alia_layout_node*,
    alia_box box,
    float)
{
    *arena_alloc<alia_box>(ctx->arena) = box;
}

alia_flow_emission_counts
test_fragment_count_flow_emissions(
    alia_measurement_context*, alia_layout_node*)
{
    return {.fragment_count = 1};
}

void
test_fragment_emit_flow_fragments(
    alia_measurement_context*,
    alia_layout_node* node,
    alia_flow_fragment_emitter* emitter)
{
    auto const& fragment_node = *reinterpret_cast<test_fragment_node*>(node);
    alia_flow_fragment fragment{};
    fragment.kind = ALIA_FLOW_FRAGMENT_KIND_CONTENT;
    fragment.flags = fragment_node.flags;
    fragment.content.size = alia_vec2f_make(fragment_node.width, 10.f);
    alia_layout_emit_flow_fragment(emitter, fragment);
}

// box that a suppressed test fragment reports
alia_box const suppressed_box
    = alia_box_make(alia_vec2f_make(-1.f, -1.f), alia_vec2f_make(0.f, 0.f));

// Report the fragment's position (with a 1x1 size) or `suppressed_box`.
void
test_fragment_read_fragment_placements(
    alia_placement_context* ctx,
    alia_layout_node*,
    alia_flow_fragment_reader* reader)
{
    auto const* placement = alia_layout_read_fragment_placement(reader);
    *arena_alloc<alia_box>(ctx->arena)
        = (placement->flags & ALIA_FLOW_FRAGMENT_PLACEMENT_SUPPRESSED)
            ? suppressed_box
            : alia_box_make(placement->position, alia_vec2f_make(1.f, 1.f));
    alia_layout_advance_fragment(reader);
}

alia_layout_node_vtable test_fragment_vtable = {
    test_fragment_measure_horizontal,
    test_fragment_measure_vertical,
    test_fragment_assign_boxes,
    test_fragment_count_flow_emissions,
    test_fragment_emit_flow_fragments,
    test_fragment_read_fragment_placements,
};

void
test_fragment(
    ui_context ctx, float width, unsigned flags, alia_box* out = nullptr)
{
    if (is_refresh_event(ctx))
    {
        auto& emission = alia_ctx_layout(ctx)->emission;
        auto* node = arena_alloc<test_fragment_node>(emission.arena);
        *node = test_fragment_node{
            .base = {.vtable = &test_fragment_vtable, .next_sibling = 0},
            .width = width,
            .flags = flags};
        *emission.next_ptr = &node->base;
        emission.next_ptr = &node->base.next_sibling;
    }
    else
    {
        alia_box const box = alia_layout_consume_box(ctx);
        if (out)
            *out = box;
    }
}

// flags of a text space
unsigned const space_flags = ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_EDGES;

// flags of a text hard break
unsigned const break_flags
    = ALIA_FLOW_FRAGMENT_BREAK_AFTER | ALIA_FLOW_FRAGMENT_OMIT_FROM_BOUNDS;

// Run `make_flow` inside a column and return the height of what it makes.
template<class MakeFlow>
float
measure_height(float width, MakeFlow&& make_flow)
{
    alia_box after;
    run_layout_case(alia_vec2f_make(width, 200.f), [&](ui_context ctx) {
        column(ctx, [&]() {
            make_flow(ctx);
            test_leaf(ctx, alia_vec2f_make(1.f, 1.f), NO_FLAGS, &after);
        });
    });
    return after.min.y;
}

// Run `content` inside a flow with `width` available, and return the height
// of the flow.
template<class Content>
float
flow_height(float width, Content&& content)
{
    return measure_height(
        width, [&](ui_context ctx) { flow(ctx, [&]() { content(ctx); }); });
}

// Run `content` inside a flow with `options` and `width` available, and
// return the height of the flow.
template<class Options, class Content>
float
flow_height(float width, Options const& options, Content&& content)
{
    return measure_height(width, [&](ui_context ctx) {
        flow(ctx, options, [&]() { content(ctx); });
    });
}

alia_vec2f
at(float x, float y)
{
    return alia_vec2f_make(x, y);
}

alia_vec2f const unit = alia_vec2f_make(1.f, 1.f);

} // namespace

TEST_CASE("layout flow trailing break")
{
    alia_box a, b, br;
    float const height = flow_height(200.f, [&](ui_context ctx) {
        test_fragment(ctx, 20.f, 0, &a);
        test_fragment(ctx, 30.f, 0, &b);
        test_fragment(ctx, 0.f, break_flags, &br);
    });
    CHECK(check_box_eq(a, at(0.f, 0.f), unit));
    CHECK(check_box_eq(b, at(20.f, 0.f), unit));
    CHECK(check_box_eq(br, at(50.f, 0.f), unit));
    CHECK(height == 10.f);
}

TEST_CASE("layout flow two trailing breaks")
{
    alia_box a, br1, br2;
    float const height = flow_height(200.f, [&](ui_context ctx) {
        test_fragment(ctx, 20.f, 0, &a);
        test_fragment(ctx, 0.f, break_flags, &br1);
        test_fragment(ctx, 0.f, break_flags, &br2);
    });
    CHECK(check_box_eq(a, at(0.f, 0.f), unit));
    CHECK(check_box_eq(br1, at(20.f, 0.f), unit));
    CHECK(check_box_eq(br2, at(0.f, 10.f), unit));
    CHECK(height == 20.f);
}

TEST_CASE("layout flow blank line")
{
    alia_box a, br1, br2, b;
    float const height = flow_height(200.f, [&](ui_context ctx) {
        test_fragment(ctx, 20.f, 0, &a);
        test_fragment(ctx, 0.f, break_flags, &br1);
        test_fragment(ctx, 0.f, break_flags, &br2);
        test_fragment(ctx, 30.f, 0, &b);
    });
    CHECK(check_box_eq(a, at(0.f, 0.f), unit));
    CHECK(check_box_eq(br1, at(20.f, 0.f), unit));
    CHECK(check_box_eq(br2, at(0.f, 10.f), unit));
    CHECK(check_box_eq(b, at(0.f, 20.f), unit));
    CHECK(height == 30.f);
}

TEST_CASE("layout flow trailing space that wraps")
{
    alia_box a, b, space;
    float const height = flow_height(50.f, [&](ui_context ctx) {
        test_fragment(ctx, 20.f, 0, &a);
        test_fragment(ctx, 30.f, 0, &b);
        test_fragment(ctx, 5.f, space_flags, &space);
    });
    CHECK(check_box_eq(a, at(0.f, 0.f), unit));
    CHECK(check_box_eq(b, at(20.f, 0.f), unit));
    CHECK(alia_box_equal(space, suppressed_box));
    CHECK(height == 10.f);
}

TEST_CASE("layout flow trailing space that fits")
{
    alia_box a, b, space;
    float const height = flow_height(200.f, [&](ui_context ctx) {
        test_fragment(ctx, 20.f, 0, &a);
        test_fragment(ctx, 30.f, 0, &b);
        test_fragment(ctx, 5.f, space_flags, &space);
    });
    CHECK(check_box_eq(a, at(0.f, 0.f), unit));
    CHECK(check_box_eq(b, at(20.f, 0.f), unit));
    CHECK(alia_box_equal(space, suppressed_box));
    CHECK(height == 10.f);
}

TEST_CASE("layout flow line that ends without an anchor")
{
    // `x` can start a line but not end one, so the second line has a first
    // anchor but no last one.
    unsigned const x_flags = ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_END;

    alia_box a, b, x;
    run_layout_case(alia_vec2f_make(50.f, 200.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_fragment(ctx, 20.f, 0, &a);
            test_fragment(ctx, 30.f, 0, &b);
            test_fragment(ctx, 5.f, x_flags, &x);
        });
    });
    CHECK(check_box_eq(a, at(0.f, 0.f), unit));
    CHECK(check_box_eq(b, at(20.f, 0.f), unit));
    CHECK(alia_box_equal(x, suppressed_box));

    // The same goes for a line that's ended by a break.
    alia_box c;
    run_layout_case(alia_vec2f_make(50.f, 200.f), [&](ui_context ctx) {
        flow(ctx, [&]() {
            test_fragment(ctx, 20.f, 0, &a);
            test_fragment(ctx, 30.f, 0, &b);
            test_fragment(
                ctx, 5.f, x_flags | ALIA_FLOW_FRAGMENT_BREAK_AFTER, &x);
            test_fragment(ctx, 20.f, 0, &c);
        });
    });
    CHECK(check_box_eq(a, at(0.f, 0.f), unit));
    CHECK(check_box_eq(b, at(20.f, 0.f), unit));
    CHECK(alia_box_equal(x, suppressed_box));
    CHECK(check_box_eq(c, at(0.f, 20.f), unit));
}

TEST_CASE("layout flow without anchors")
{
    // An empty flow has no height at all, since it doesn't even apply its
    // minimum line height.
    CHECK(
        flow_height(200.f, minimum_line_height(30.f), [&](ui_context) {})
        == 0.f);

    // A flow with only suppressed fragments has one (empty) line.
    alia_box space;
    float const height = flow_height(
        200.f,
        line_gap(10.f) | minimum_line_height(30.f),
        [&](ui_context ctx) { test_fragment(ctx, 5.f, space_flags, &space); });
    CHECK(alia_box_equal(space, suppressed_box));
    CHECK(height == 30.f);
}

TEST_CASE("layout flow trailing lines with a line gap")
{
    auto const options = line_gap(10.f) | minimum_line_height(30.f);

    // A trailing break doesn't add a line.
    CHECK(
        flow_height(
            200.f,
            options,
            [&](ui_context ctx) { test_fragment(ctx, 20.f, 0); })
        == 30.f);
    CHECK(
        flow_height(
            200.f,
            options,
            [&](ui_context ctx) {
                test_fragment(ctx, 20.f, 0);
                test_fragment(ctx, 0.f, break_flags);
            })
        == 30.f);

    // Two trailing breaks do.
    alia_box br2;
    CHECK(
        flow_height(
            200.f,
            options,
            [&](ui_context ctx) {
                test_fragment(ctx, 20.f, 0);
                test_fragment(ctx, 0.f, break_flags);
                test_fragment(ctx, 0.f, break_flags, &br2);
            })
        == 70.f);
    CHECK(check_box_eq(br2, at(0.f, 40.f), unit));

    // A trailing space that wraps doesn't.
    alia_box b;
    CHECK(
        flow_height(
            50.f,
            options,
            [&](ui_context ctx) {
                test_fragment(ctx, 20.f, 0);
                test_fragment(ctx, 30.f, 0, &b);
                test_fragment(ctx, 5.f, space_flags);
            })
        == 30.f);
    CHECK(check_box_eq(b, at(20.f, 0.f), unit));
}

TEST_CASE("layout flow space that overflows before a break")
{
    // The space hangs over the end of the line, so the break is still on it.
    alia_box a, space, br, b;
    float const height = flow_height(50.f, [&](ui_context ctx) {
        test_fragment(ctx, 48.f, 0, &a);
        test_fragment(ctx, 5.f, space_flags, &space);
        test_fragment(ctx, 0.f, break_flags, &br);
        test_fragment(ctx, 30.f, 0, &b);
    });
    CHECK(check_box_eq(a, at(0.f, 0.f), unit));
    CHECK(br.min.y == 0.f);
    CHECK(check_box_eq(b, at(0.f, 10.f), unit));
    CHECK(height == 20.f);
}

TEST_CASE("flow is as wide as its widest line if there's room")
{
    alia_box a, b, c, next;
    auto const run = [&](float width) {
        run_layout_case(alia_vec2f_make(width, 100.f), [&](ui_context ctx) {
            row(ctx, [&]() {
                flow(ctx, [&]() {
                    test_fragment(ctx, 20.f, 0, &a);
                    test_fragment(ctx, 5.f, space_flags);
                    test_fragment(ctx, 30.f, 0, &b);
                    // The space before the break doesn't count.
                    test_fragment(ctx, 5.f, space_flags);
                    test_fragment(ctx, 0.f, break_flags);
                    test_fragment(ctx, 40.f, 0, &c);
                });
                test_leaf(ctx, {10.f, 10.f}, FILL | GROW, &next);
            });
        });
    };
    run(200.f);
    CHECK(check_box_eq(b, at(25.f, 0.f), unit));
    CHECK(check_box_eq(c, at(0.f, 10.f), unit));
    CHECK(check_box_eq(next, {55.f, 0.f}, {145.f, 100.f}));
    // There's just enough room.
    run(65.f);
    CHECK(check_box_eq(b, at(25.f, 0.f), unit));
    CHECK(check_box_eq(next, {55.f, 0.f}, {10.f, 100.f}));
    // The flow gives way before its neighbor does, down to its widest
    // fragment.
    run(60.f);
    CHECK(check_box_eq(b, at(0.f, 10.f), unit));
    CHECK(check_box_eq(c, at(0.f, 20.f), unit));
    CHECK(check_box_eq(next, {50.f, 0.f}, {10.f, 100.f}));
    run(30.f);
    CHECK(check_box_eq(next, {40.f, 0.f}, {10.f, 100.f}));
}

TEST_CASE("flow's natural width includes padding and gaps")
{
    alia_box a, b, c, next;
    run_layout_case(alia_vec2f_make(300.f, 100.f), [&](ui_context ctx) {
        row(ctx, [&]() {
            flow(ctx, gap(3.f) | padding(4.f), [&]() {
                test_fragment(ctx, 20.f, 0, &a);
                flow(ctx, padding(6.f), [&]() {
                    test_fragment(ctx, 30.f, 0, &b);
                });
                test_fragment(ctx, 40.f, 0, &c);
            });
            test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(a.min.x == 4.f);
    CHECK(b.min.x == 4.f + 20.f + 3.f + 6.f);
    CHECK(c.min.x == b.min.x + 30.f + 6.f + 3.f);
    CHECK(next.min.x == c.min.x + 40.f + 4.f);
}

TEST_CASE("flow that gets its natural width doesn't wrap")
{
    // The insets' offsets don't have exact representations, so adding them up
    // and subtracting them again doesn't always yield the same width.
    for (int i = 0; i != 500; ++i)
    {
        float const x = float(i) * 0.37f + 0.1f;
        alia_box last;
        run_layout_case(alia_vec2f_make(4000.f, 100.f), [&](ui_context ctx) {
            row(ctx, [&]() {
                for (int j = 0; j != 3; ++j)
                {
                    alia_layout_inset_begin(
                        ctx, alia_edge_offsets_make_uniform(x * 0.3f), 0);
                }
                flow(ctx, [&]() {
                    test_fragment(ctx, x * 7.f, 0);
                    test_fragment(ctx, x, 0);
                    test_fragment(ctx, x * 3.f, 0, &last);
                });
                for (int j = 0; j != 3; ++j)
                    alia_layout_inset_end(ctx);
            });
        });
        CHECK(last.min.x > x * 8.f);
    }
}

TEST_CASE(
    "layout flow content on one line goes where the line breaker puts it")
{
    // Flows skip the line breaker if all of their content fits on one line.
    // A flow with a minimum line height doesn't, so one that's too small to
    // matter gives us something to compare with.
    struct result
    {
        alia_box flow;
        alia_box fragments[6];
        alia_box leaf;
        alia_box after;
    };
    auto const lay_out = [](float width,
                            alia_layout_flags_t flags,
                            alia_edge_offsets padding,
                            float minimum_line_height) {
        result r;
        run_layout_case(alia_vec2f_make(width, 200.f), [&](ui_context ctx) {
            column(ctx, [&]() {
                alia_layout_flow_begin(
                    ctx,
                    flags | ALIA_REPORT_BOX,
                    padding,
                    3.f,
                    0.f,
                    minimum_line_height);
                if (!is_refresh_event(ctx))
                {
                    alia_layout_box_array const boxes
                        = alia_layout_consume_box_array(ctx);
                    REQUIRE(boxes.count == 1);
                    r.flow = boxes.boxes[0];
                }
                test_fragment(ctx, 5.f, space_flags, &r.fragments[0]);
                test_fragment(ctx, 20.f, 0, &r.fragments[1]);
                test_fragment(ctx, 5.f, space_flags, &r.fragments[2]);
                alia_layout_flow_begin(
                    ctx, 0, {.left = 7.f, .right = 2.f}, 1.f, 0.f, 0.f);
                test_fragment(ctx, 30.f, 0, &r.fragments[3]);
                test_fragment(
                    ctx, 4.f, ALIA_FLOW_FRAGMENT_EXPANDABLE, &r.fragments[4]);
                alia_layout_flow_end(ctx);
                test_leaf(
                    ctx, alia_vec2f_make(10.f, 25.f), BASELINE_Y, &r.leaf);
                test_fragment(ctx, 5.f, space_flags, &r.fragments[5]);
                alia_layout_flow_end(ctx);
                test_leaf(ctx, alia_vec2f_make(1.f, 1.f), NO_FLAGS, &r.after);
            });
        });
        return r;
    };
    auto const check_same = [](alia_box a, alia_box b) {
        CHECK(check_box_eq(a, b.min, b.size));
    };

    alia_layout_flags_t const all_flags[]
        = {ALIA_DEFAULT_LAYOUT,
           ALIA_ALIGN_LEFT,
           ALIA_CENTER_X,
           ALIA_FILL_X | ALIA_JUSTIFY_END,
           ALIA_FILL_X | ALIA_JUSTIFY_CENTER,
           ALIA_FILL_X | ALIA_JUSTIFY_SPACE_BETWEEN};
    alia_edge_offsets const all_padding[]
        = {{}, {.left = 6.f, .right = 8.f, .top = 2.f, .bottom = 4.f}};
    for (alia_layout_flags_t flags : all_flags)
    {
        for (alia_edge_offsets padding : all_padding)
        {
            // This includes widths that the content only just fits in and ones
            // that it doesn't fit in.
            for (float width = 60.f; width <= 160.f; width += 1.f)
            {
                CAPTURE(flags);
                CAPTURE(padding.left);
                CAPTURE(width);
                result const a = lay_out(width, flags, padding, 0.f);
                result const b = lay_out(width, flags, padding, 1.f);
                check_same(a.flow, b.flow);
                for (int i = 0; i != 6; ++i)
                    check_same(a.fragments[i], b.fragments[i]);
                check_same(a.leaf, b.leaf);
                check_same(a.after, b.after);
            }
        }
    }
}
