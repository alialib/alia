#include <alia/test/layout/layout_test_helpers.hpp>

#include <alia/abi/base/arena.h>
#include <alia/abi/ui/layout/utilities/defaults.h>
#include <alia/abi/ui/layout/utilities/dispatch.h>
#include <alia/abi/ui/layout/utilities/emission.h>
#include <alia/impl/base/arena.hpp>
#include <alia/ui/layout/api.hpp>

#include <doctest/doctest.h>

using namespace alia;
using namespace alia::layout_test;

namespace {

// layout node whose minimum and natural sizes differ, on both axes
struct flexible_node
{
    alia_layout_node base;
    alia_vec2f min_size;
    alia_vec2f natural_size;
    float growth;
};

alia_horizontal_requirements
flexible_measure_horizontal(
    alia_measurement_context*, alia_main_axis_index, alia_layout_node* node)
{
    auto const& flexible = *reinterpret_cast<flexible_node*>(node);
    return {
        .min_size = flexible.min_size.x,
        .natural_size = flexible.natural_size.x,
        .growth_factor = flexible.growth};
}

alia_vertical_requirements
flexible_measure_vertical(
    alia_measurement_context*,
    alia_main_axis_index,
    alia_layout_node* node,
    float)
{
    auto const& flexible = *reinterpret_cast<flexible_node*>(node);
    return {
        .min_size = flexible.min_size.y,
        .natural_size = flexible.natural_size.y,
        .growth_factor = flexible.growth};
}

void
flexible_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index,
    alia_layout_node*,
    alia_box box,
    float)
{
    *arena_alloc<alia_box>(ctx->arena) = box;
}

alia_layout_node_vtable flexible_vtable
    = {flexible_measure_horizontal,
       flexible_measure_vertical,
       flexible_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

void
flexible_leaf(
    ui_context ctx,
    alia_vec2f min_size,
    alia_vec2f natural_size,
    float growth,
    alia_box* out)
{
    if (is_refresh_event(ctx))
    {
        auto& emission = alia_ctx_layout(ctx)->emission;
        auto* node = arena_alloc<flexible_node>(emission.arena);
        *node = flexible_node{
            .base = {.vtable = &flexible_vtable, .next_sibling = nullptr},
            .min_size = min_size,
            .natural_size = natural_size,
            .growth = growth};
        *emission.next_ptr = &node->base;
        emission.next_ptr = &node->base.next_sibling;
    }
    else
    {
        *out = alia_layout_consume_box(ctx);
    }
}

// wrapper that measures its child's height at half of its width before it
// measures it at its full width
alia_vertical_requirements
remeasuring_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto* child = reinterpret_cast<alia_layout_container*>(node)->first_child;
    auto const marker = alia_arena_mark(&ctx->scratch);
    alia_measure_vertical(ctx, main_axis, child, assigned_width / 2);
    alia_arena_jump(&ctx->scratch, marker);
    return alia_measure_vertical(ctx, main_axis, child, assigned_width);
}

alia_horizontal_requirements
remeasuring_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    return alia_measure_horizontal(
        ctx,
        main_axis,
        reinterpret_cast<alia_layout_container*>(node)->first_child);
}

void
remeasuring_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    alia_assign_boxes(
        ctx,
        main_axis,
        reinterpret_cast<alia_layout_container*>(node)->first_child,
        box,
        baseline);
}

alia_layout_node_vtable remeasuring_vtable
    = {remeasuring_measure_horizontal,
       remeasuring_measure_vertical,
       remeasuring_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

} // namespace

TEST_CASE("row and column children shrink from their natural sizes")
{
    alia_box boxes[3];
    auto const content = [&](ui_context ctx) {
        flexible_leaf(ctx, {20.f, 20.f}, {100.f, 100.f}, 0.f, &boxes[0]);
        flexible_leaf(ctx, {40.f, 40.f}, {60.f, 60.f}, 0.f, &boxes[1]);
        flexible_leaf(ctx, {10.f, 10.f}, {900.f, 900.f}, 1.f, &boxes[2]);
    };
    auto const check_sizes = [&](float space, float a, float b, float c) {
        run_layout_case({space, 50.f}, [&](ui_context ctx) {
            row(ctx, [&]() { content(ctx); });
        });
        CHECK(boxes[0].size.x == doctest::Approx(a));
        CHECK(boxes[1].size.x == doctest::Approx(b));
        CHECK(boxes[2].size.x == doctest::Approx(c));
        CHECK(boxes[1].min.x == doctest::Approx(a));
        CHECK(boxes[2].min.x == doctest::Approx(a + b));

        run_layout_case({50.f, space}, [&](ui_context ctx) {
            column(ctx, [&]() { content(ctx); });
        });
        CHECK(boxes[0].size.y == doctest::Approx(a));
        CHECK(boxes[1].size.y == doctest::Approx(b));
        CHECK(boxes[2].size.y == doctest::Approx(c));
        CHECK(boxes[2].min.y == doctest::Approx(a + b));
    };
    // There's space left over, which goes to the child that grows.
    check_sizes(200.f, 100.f, 60.f, 40.f);
    // Half of what the others can give up is missing.
    check_sizes(120.f, 60.f, 50.f, 10.f);
    // Even their minimums don't fit.
    check_sizes(50.f, 20.f, 40.f, 10.f);
}

TEST_CASE("grid columns share space by their natural sizes")
{
    alia_box a, b, c, d;
    auto const run = [&](float width) {
        run_layout_case({width, 50.f}, [&](ui_context ctx) {
            grid(ctx, [&](alia_layout_grid_handle g) {
                grid_row(ctx, g, [&]() {
                    flexible_leaf(ctx, {20.f, 10.f}, {80.f, 10.f}, 0.f, &a);
                    flexible_leaf(ctx, {10.f, 10.f}, {60.f, 10.f}, 0.f, &b);
                });
                grid_row(ctx, g, [&]() {
                    flexible_leaf(ctx, {10.f, 10.f}, {100.f, 10.f}, 0.f, &c);
                    flexible_leaf(ctx, {40.f, 10.f}, {40.f, 10.f}, 0.f, &d);
                });
            });
        });
        // The columns line up.
        CHECK(a.size.x == c.size.x);
        CHECK(b.min.x == d.min.x);
        CHECK(b.size.x == d.size.x);
    };
    // The columns are 20 to 100 wide and 40 to 60 wide.
    run(200.f);
    CHECK(a.size.x == doctest::Approx(100.f));
    CHECK(b.size.x == doctest::Approx(60.f));
    run(110.f);
    CHECK(a.size.x == doctest::Approx(60.f));
    CHECK(b.size.x == doctest::Approx(50.f));
}

TEST_CASE("margins and insets keep their child's natural size")
{
    alia_box boxes[2];
    auto const run = [&](float width) {
        run_layout_case({width, 50.f}, [&](ui_context ctx) {
            row(ctx, [&]() {
                alia_layout_margin_begin(
                    ctx, alia_edge_offsets_make_uniform(5.f));
                flexible_leaf(
                    ctx, {20.f, 10.f}, {100.f, 10.f}, 0.f, &boxes[0]);
                alia_layout_margin_end(ctx);
                alia_layout_inset_begin(
                    ctx, alia_edge_offsets_make_uniform(5.f), 0);
                flexible_leaf(
                    ctx, {20.f, 10.f}, {100.f, 10.f}, 0.f, &boxes[1]);
                alia_layout_inset_end(ctx);
            });
        });
    };
    run(300.f);
    CHECK(check_box_eq(boxes[0], {5.f, 5.f}, {100.f, 40.f}));
    CHECK(check_box_eq(boxes[1], {115.f, 5.f}, {100.f, 40.f}));
    run(140.f);
    CHECK(check_box_eq(boxes[0], {5.f, 5.f}, {60.f, 40.f}));
    CHECK(check_box_eq(boxes[1], {75.f, 5.f}, {60.f, 40.f}));
}

TEST_CASE("column can be measured at several widths")
{
    alia_box last;
    alia_box next;
    run_layout_case({100.f, 100.f}, [&](ui_context ctx) {
        column(ctx, [&]() {
            alia_layout_container_simple_begin(
                ctx, &remeasuring_vtable, 0, 0.f);
            column(ctx, [&]() {
                test_leaf(ctx, {10.f, 10.f});
                test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &last);
            });
            alia_layout_container_simple_end(ctx);
            test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(check_box_eq(last, {0.f, 10.f}, {10.f, 10.f}));
    CHECK(check_box_eq(next, {0.f, 20.f}, {10.f, 10.f}));
}

TEST_CASE("growing child of a block flow never gets less than its minimum")
{
    alia_box box;
    run_layout_case({30.f, 50.f}, [&](ui_context ctx) {
        alia_layout_block_flow_begin(ctx, 0, 0.f, 0.f, 0.f);
        test_leaf(ctx, {40.f, 10.f}, FILL | GROW, &box);
        alia_layout_block_flow_end(ctx);
    });
    CHECK(check_box_eq(box, {0.f, 0.f}, {40.f, 10.f}));
}

TEST_CASE("aligned containers get their natural sizes, limited to their space")
{
    alia_box boxes[4];
    auto const run = [&](alia_vec2f space) {
        auto const leaf = [&](ui_context ctx, alia_box* out) {
            flexible_leaf(ctx, {20.f, 10.f}, {100.f, 60.f}, 0.f, out);
        };
        auto const flags = ALIGN_LEFT | ALIGN_TOP;
        run_layout_case(space, [&](ui_context ctx) {
            zstack(ctx, [&]() {
                row(ctx, flags, [&]() { leaf(ctx, &boxes[0]); });
                column(ctx, flags, [&]() { leaf(ctx, &boxes[1]); });
                zstack(ctx, flags, [&]() { leaf(ctx, &boxes[2]); });
                block_flow(ctx, flags, [&]() { leaf(ctx, &boxes[3]); });
            });
        });
    };
    run({300.f, 300.f});
    for (auto const& box : boxes)
        CHECK(check_box_eq(box, {0.f, 0.f}, {100.f, 60.f}));
    run({50.f, 30.f});
    for (auto const& box : boxes)
        CHECK(check_box_near(box, {0.f, 0.f}, {50.f, 30.f}));
    run({5.f, 5.f});
    for (auto const& box : boxes)
        CHECK(check_box_eq(box, {0.f, 0.f}, {20.f, 10.f}));
}

TEST_CASE("containers report their children's natural sizes")
{
    // Each container is beside something that can't shrink, so it only gets
    // its natural width if it asks for it.
    alia_box box;
    alia_box next;
    auto const leaf = [&](ui_context ctx) {
        flexible_leaf(ctx, {20.f, 10.f}, {100.f, 60.f}, 0.f, &box);
    };
    auto const check_container = [&](auto make_container) {
        run_layout_case({300.f, 300.f}, [&](ui_context ctx) {
            row(ctx, [&]() {
                make_container(ctx);
                test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &next);
            });
        });
        CHECK(box.size.x == 100.f);
        CHECK(next.min.x == 100.f);
        run_layout_case({300.f, 300.f}, [&](ui_context ctx) {
            column(ctx, [&]() {
                make_container(ctx);
                test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &next);
            });
        });
        CHECK(box.size.y == 60.f);
        CHECK(next.min.y == 60.f);
    };
    check_container([&](ui_context ctx) { row(ctx, [&]() { leaf(ctx); }); });
    check_container([&](ui_context ctx) {
        column(ctx, [&]() { leaf(ctx); });
    });
    check_container([&](ui_context ctx) {
        zstack(ctx, [&]() { leaf(ctx); });
    });
    check_container([&](ui_context ctx) {
        block_flow(ctx, [&]() { leaf(ctx); });
    });
    check_container([&](ui_context ctx) {
        grid(ctx, [&](alia_layout_grid_handle g) {
            grid_row(ctx, g, [&]() { leaf(ctx); });
        });
    });
}

TEST_CASE("node that's aligned by its baseline doesn't shrink vertically")
{
    alia_box box;
    alia_box next;
    run_layout_case({100.f, 30.f}, [&](ui_context ctx) {
        column(ctx, [&]() {
            row(ctx, BASELINE_Y, [&]() {
                flexible_leaf(ctx, {20.f, 10.f}, {20.f, 60.f}, 0.f, &box);
            });
            test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(box.size.y == 60.f);
    CHECK(next.min.y == 60.f);
}

TEST_CASE("specified size is the natural size on its own axis only")
{
    alia_box box;
    alia_box next;
    run_layout_case({300.f, 300.f}, [&](ui_context ctx) {
        column(ctx, [&]() {
            column(ctx, ALIGN_LEFT | width(40.f), [&]() {
                flexible_leaf(ctx, {20.f, 10.f}, {100.f, 60.f}, 0.f, &box);
            });
            test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(box.size.y == 60.f);
    CHECK(next.min.y == 60.f);
    run_layout_case({300.f, 300.f}, [&](ui_context ctx) {
        row(ctx, [&]() {
            column(ctx, width(40.f), [&]() {
                flexible_leaf(ctx, {20.f, 10.f}, {100.f, 60.f}, 0.f, &box);
            });
            test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &next);
        });
    });
    CHECK(box.size.x == 40.f);
    CHECK(next.min.x == 40.f);
}

TEST_CASE("block flow breaks its lines by the sizes that children start from")
{
    alia_box boxes[3];
    auto const run = [&](alia_vec2f space, float growth) {
        run_layout_case(space, [&](ui_context ctx) {
            block_flow(ctx, [&]() {
                for (auto& box : boxes)
                {
                    flexible_leaf(
                        ctx, {40.f, 10.f}, {90.f, 30.f}, growth, &box);
                }
            });
        });
    };
    // Children that don't grow wrap rather than shrink.
    run({200.f, 200.f}, 0.f);
    CHECK(check_box_eq(boxes[1], {90.f, 0.f}, {90.f, 30.f}));
    CHECK(check_box_eq(boxes[2], {0.f, 30.f}, {90.f, 30.f}));
    // A child that has a line to itself shrinks if it has to.
    run({60.f, 200.f}, 0.f);
    CHECK(check_box_eq(boxes[0], {0.f, 0.f}, {60.f, 30.f}));
    CHECK(check_box_eq(boxes[1], {0.f, 30.f}, {60.f, 30.f}));
    // Children that grow wrap at their minimums.
    run({150.f, 200.f}, 1.f);
    CHECK(check_box_eq(boxes[2], {100.f, 0.f}, {50.f, 30.f}));
    // If there isn't enough height, the lines share it.
    run({60.f, 60.f}, 0.f);
    CHECK(check_box_near(boxes[1], {0.f, 20.f}, {60.f, 20.f}));
    CHECK(check_box_near(boxes[2], {0.f, 40.f}, {60.f, 20.f}));
}

TEST_CASE("child that a flow can't break gets its natural width")
{
    alia_box flexible;
    alia_box fixed;
    alia_box next;
    auto const run = [&](float width) {
        run_layout_case({width, 300.f}, [&](ui_context ctx) {
            column(ctx, [&]() {
                flow(ctx, [&]() {
                    test_leaf(ctx, {50.f, 10.f}, NO_FLAGS, &fixed);
                    flexible_leaf(
                        ctx, {20.f, 10.f}, {100.f, 30.f}, 0.f, &flexible);
                });
                test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &next);
            });
        });
    };
    // Both children fit on one line.
    run(200.f);
    CHECK(flexible.size.x == 100.f);
    CHECK(flexible.min.x == 50.f);
    CHECK(flexible.min.y == 0.f);
    CHECK(next.min.y == 30.f);
    // The child wraps rather than shrinking.
    run(120.f);
    CHECK(check_box_eq(flexible, {0.f, 10.f}, {100.f, 30.f}));
    CHECK(next.min.y == 40.f);
    // It only shrinks if it doesn't fit on a line by itself.
    run(60.f);
    CHECK(check_box_eq(flexible, {0.f, 10.f}, {60.f, 30.f}));
    // It's never smaller than its minimum.
    run(10.f);
    CHECK(check_box_eq(flexible, {0.f, 10.f}, {20.f, 30.f}));
}

TEST_CASE("wrapped content in a child of a flow is as tall as its width needs")
{
    // The column's width depends on the flow's, and so does its height.
    alia_box leaves[3];
    alia_box beside;
    alia_box next;
    auto const run = [&](float width) {
        run_layout_case({width, 300.f}, [&](ui_context ctx) {
            column(ctx, [&]() {
                flow(ctx, padding(5.f), [&]() {
                    column(ctx, margin(10.f), [&]() {
                        flow(ctx, [&]() {
                            for (auto& leaf : leaves)
                                test_leaf(ctx, {30.f, 10.f}, NO_FLAGS, &leaf);
                        });
                    });
                    test_leaf(ctx, {20.f, 10.f}, NO_FLAGS, &beside);
                });
                test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &next);
            });
        });
    };
    run(300.f);
    CHECK(check_box_eq(leaves[2], {75.f, 15.f}, {30.f, 10.f}));
    CHECK(beside.min.x == 115.f);
    CHECK(next.min.y == 40.f);
    // The column is exactly as wide as what's left inside of the padding and
    // margin, so its content is on two lines and nothing fits beside it.
    run(100.f);
    CHECK(check_box_eq(leaves[1], {45.f, 15.f}, {30.f, 10.f}));
    CHECK(check_box_eq(leaves[2], {15.f, 25.f}, {30.f, 10.f}));
    CHECK(check_box_eq(beside, {5.f, 45.f}, {20.f, 10.f}));
    CHECK(next.min.y == 60.f);
    run(60.f);
    CHECK(check_box_eq(leaves[2], {15.f, 35.f}, {30.f, 10.f}));
    CHECK(next.min.y == 70.f);
}

TEST_CASE("flexible and fixed children of a flow can be mixed")
{
    // Every other child leaves something extra in the scratch space, which has
    // to be stepped over when the boxes are assigned.
    alia_box boxes[8];
    alia_box last;
    run_layout_case({100.f, 300.f}, [&](ui_context ctx) {
        row(ctx, [&]() {
            flow(ctx, [&]() {
                for (int i = 0; i != 8; ++i)
                {
                    row(ctx, [&]() {
                        float const natural = i % 2 == 0 ? 20.f : 25.f;
                        flexible_leaf(
                            ctx,
                            {20.f, 10.f},
                            {natural, 10.f},
                            0.f,
                            &boxes[i]);
                    });
                }
            });
            test_leaf(ctx, {10.f, 10.f}, NO_FLAGS, &last);
        });
    });
    for (int i = 0; i != 8; ++i)
    {
        CHECK(check_box_eq(
            boxes[i],
            {float(i % 4 / 2 * 45 + i % 2 * 20), float(i / 4 * 10)},
            {i % 2 == 0 ? 20.f : 25.f, 10.f}));
    }
    CHECK(last.min.x == 90.f);
}
