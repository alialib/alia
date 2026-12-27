#include <alia/abi/base/geometry/box.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/layout/utilities/flow.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>

#include <algorithm>

// A margin is only space around its child, so it takes on its child's behavior
// in every other way. In particular, if its child breaks across lines in a
// flow, so does the margin. It marks its child's fragments as a run, and the
// flow that does the layout applies the offsets. A child that doesn't break is
// a run of one fragment, so it's handled in the same way.

namespace alia {

struct margin_layout_node
{
    alia_layout_container container;
    alia_edge_offsets offsets;
};

alia_horizontal_requirements
margin_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    auto& margin = *reinterpret_cast<margin_layout_node*>(node);
    alia_horizontal_requirements x = {};
    if (margin.container.first_child)
    {
        x = alia_measure_horizontal(
            ctx, main_axis, margin.container.first_child);
    }
    // (The offsets can be negative.)
    x.min_size = (std::max)(
        0.f, x.min_size + margin.offsets.left + margin.offsets.right);
    x.natural_size = (std::max)(
        0.f, x.natural_size + margin.offsets.left + margin.offsets.right);
    return x;
}

alia_vertical_requirements
margin_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& margin = *reinterpret_cast<margin_layout_node*>(node);
    alia_vertical_requirements y = {};
    if (margin.container.first_child)
    {
        y = alia_measure_vertical(
            ctx,
            main_axis,
            margin.container.first_child,
            assigned_width - margin.offsets.left - margin.offsets.right);
    }
    y.min_size = (std::max)(
        0.f, y.min_size + margin.offsets.top + margin.offsets.bottom);
    y.natural_size = (std::max)(
        0.f, y.natural_size + margin.offsets.top + margin.offsets.bottom);
    y.ascent += margin.offsets.top;
    y.descent += margin.offsets.bottom;
    return y;
}

void
margin_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& margin = *reinterpret_cast<margin_layout_node*>(node);
    if (margin.container.first_child)
    {
        alia_assign_boxes(
            ctx,
            main_axis,
            margin.container.first_child,
            alia_box_shrink(box, margin.offsets),
            baseline - margin.offsets.top);
    }
}

alia_flow_emission_counts
margin_count_flow_emissions(
    alia_measurement_context* ctx, alia_layout_node* node)
{
    auto& margin = *reinterpret_cast<margin_layout_node*>(node);
    alia_flow_emission_counts counts = {0};
    if (margin.container.first_child)
        counts = alia_count_flow_emissions(ctx, margin.container.first_child);
    return alia_flow_emission_counts_with_run_scope(counts);
}

void
margin_emit_flow_fragments(
    alia_measurement_context* ctx,
    alia_layout_node* node,
    alia_flow_fragment_emitter* emitter)
{
    auto& margin = *reinterpret_cast<margin_layout_node*>(node);
    alia_flow_emit_run_push_control(emitter, margin.offsets);
    if (margin.container.first_child)
        alia_emit_flow_fragments(ctx, margin.container.first_child, emitter);
    alia_flow_emit_run_pop_control(emitter);
}

void
margin_read_fragment_placements(
    alia_placement_context* ctx,
    alia_layout_node* node,
    alia_flow_fragment_reader* reader)
{
    auto& margin = *reinterpret_cast<margin_layout_node*>(node);
    alia_layout_skip_flow_run_push_fragment(reader);
    if (margin.container.first_child)
    {
        alia_layout_read_fragment_placements(
            ctx, margin.container.first_child, reader);
    }
    alia_layout_skip_flow_run_pop_fragment(reader);
}

alia_layout_node_vtable margin_vtable
    = {margin_measure_horizontal,
       margin_measure_vertical,
       margin_assign_boxes,
       margin_count_flow_emissions,
       margin_emit_flow_fragments,
       margin_read_fragment_placements};

} // namespace alia

extern "C" {

using namespace alia;

struct alia_layout_margin_scope
{
    margin_layout_node* node;
};

void
alia_layout_margin_begin(alia_ui_context* ctx, alia_edge_offsets offsets)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_push<alia_layout_margin_scope>(alia_ctx_kernel(ctx));
        auto* node = arena_alloc<margin_layout_node>(
            alia_ctx_layout(ctx)->emission.arena);
        new (node) margin_layout_node{
            .container
            = {.base = {.vtable = &margin_vtable, .next_sibling = 0},
               .flags = 0,
               .first_child = 0},
            .offsets
            = alia_edge_offsets_scale(offsets, alia_ctx_geometry(ctx)->scale)};
        scope.node = node;
        alia_layout_container_activate(ctx, &node->container);
    }
}

void
alia_layout_margin_end(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_pop<alia_layout_margin_scope>(alia_ctx_kernel(ctx));
        alia_layout_container_deactivate(ctx, &scope.node->container);
    }
}

} // extern "C"
