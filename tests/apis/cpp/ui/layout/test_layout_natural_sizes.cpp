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
