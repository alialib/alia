#include <alia/abi/ui/layout/api.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>

// A box reader is a wrapper that leaves layout alone. It passes its child's
// measurement straight up the tree and gives its child the whole box that
// it's assigned. Its only job is to report that box back to the component
// code. Since it uses the default flow behavior, it's a single fragment in a
// flow, so (unlike other nodes that can report their boxes) it always reports
// exactly one box.

namespace alia {

struct box_reader_node
{
    alia_layout_container container;
};

alia_horizontal_requirements
box_reader_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* base_node)
{
    auto& node = *reinterpret_cast<box_reader_node*>(base_node);
    if (!node.container.first_child)
        return alia_horizontal_requirements{
            .min_size = 0.f, .growth_factor = 0.f};
    return alia_measure_horizontal(ctx, main_axis, node.container.first_child);
}

alia_vertical_requirements
box_reader_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* base_node,
    float assigned_width)
{
    auto& node = *reinterpret_cast<box_reader_node*>(base_node);
    if (!node.container.first_child)
    {
        return alia_vertical_requirements{
            .min_size = 0.f,
            .growth_factor = 0.f,
            .ascent = 0.f,
            .descent = 0.f};
    }
    return alia_measure_vertical(
        ctx, main_axis, node.container.first_child, assigned_width);
}

void
box_reader_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* base_node,
    alia_box box,
    float baseline)
{
    auto& node = *reinterpret_cast<box_reader_node*>(base_node);
    *arena_alloc<alia_box>(ctx->arena) = box;
    if (node.container.first_child)
    {
        alia_assign_boxes(
            ctx, main_axis, node.container.first_child, box, baseline);
    }
}

alia_layout_node_vtable box_reader_vtable
    = {box_reader_measure_horizontal,
       box_reader_measure_vertical,
       box_reader_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

} // namespace alia

using namespace alia;

extern "C" {

struct alia_layout_box_reader_scope
{
    box_reader_node* node;
};

void
alia_layout_box_reader_begin(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_push<alia_layout_box_reader_scope>(alia_ctx_kernel(ctx));
        auto* node = arena_alloc<box_reader_node>(
            alia_ctx_layout(ctx)->emission.arena);
        *node = box_reader_node{
            .container
            = {.base = {.vtable = &box_reader_vtable, .next_sibling = 0},
               .flags = 0,
               .first_child = 0}};
        scope.node = node;
        alia_layout_container_activate(ctx, &node->container);
    }
}

void
alia_layout_box_reader_end(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_pop<alia_layout_box_reader_scope>(alia_ctx_kernel(ctx));
        alia_layout_container_deactivate(ctx, &scope.node->container);
    }
}

} // extern "C"
