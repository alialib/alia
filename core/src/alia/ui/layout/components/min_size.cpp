#include <alia/abi/ui/geometry/api.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>

#include <algorithm>

namespace alia {

struct min_size_node
{
    alia_layout_container container;
    alia_vec2f min_size;
};

alia_horizontal_requirements
min_size_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* base_node)
{
    auto& node = *reinterpret_cast<min_size_node*>(base_node);
    if (!node.container.first_child)
    {
        return alia_horizontal_requirements{
            .min_size = node.min_size.x,
            .natural_size = node.min_size.x,
            .growth_factor = 0.f};
    }
    auto const child_x
        = alia_measure_horizontal(ctx, main_axis, node.container.first_child);
    // A size that's specified is the natural size too, so that (for example) a
    // sidebar with a paragraph in it doesn't become as wide as the paragraph
    // is on one line. Zero means that there's no size for that axis.
    float const w = std::max(node.min_size.x, child_x.min_size);
    return alia_horizontal_requirements{
        .min_size = w,
        .natural_size = node.min_size.x > 0.f ? w : child_x.natural_size,
        .growth_factor = child_x.growth_factor};
}

alia_vertical_requirements
min_size_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* base_node,
    float assigned_width)
{
    auto& node = *reinterpret_cast<min_size_node*>(base_node);
    if (!node.container.first_child)
    {
        float const h = node.min_size.y;
        return alia_vertical_requirements{
            .min_size = h, .natural_size = h, .growth_factor = 0.f};
    }
    auto const child_y = alia_measure_vertical(
        ctx, main_axis, node.container.first_child, assigned_width);
    float const h = std::max(node.min_size.y, child_y.min_size);
    return alia_vertical_requirements{
        .min_size = h,
        .natural_size = node.min_size.y > 0.f ? h : child_y.natural_size,
        .growth_factor = child_y.growth_factor,
        .ascent = child_y.ascent,
        .descent = child_y.descent,
        .baseline_role = child_y.baseline_role};
}

void
min_size_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* base_node,
    alia_box box,
    float baseline)
{
    auto& node = *reinterpret_cast<min_size_node*>(base_node);
    if (!node.container.first_child)
        return;
    alia_assign_boxes(
        ctx, main_axis, node.container.first_child, box, baseline);
}

alia_layout_node_vtable min_size_vtable
    = {min_size_measure_horizontal,
       min_size_measure_vertical,
       min_size_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

} // namespace alia

using namespace alia;

extern "C" {

struct alia_layout_min_size_scope
{
    min_size_node* node;
};

void
alia_layout_min_size_begin(alia_ui_context* ctx, alia_vec2f min_size)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_push<alia_layout_min_size_scope>(alia_ctx_kernel(ctx));
        auto* node
            = arena_alloc<min_size_node>(alia_ctx_layout(ctx)->emission.arena);
        new (node) min_size_node{
            .container
            = {.base = {.vtable = &min_size_vtable, .next_sibling = 0},
               .flags = 0,
               .first_child = 0},
            .min_size
            = alia_vec2f{alia_px(ctx, min_size.x), alia_px(ctx, min_size.y)}};
        scope.node = node;
        alia_layout_container_activate(ctx, &node->container);
    }
}

void
alia_layout_min_size_end(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_pop<alia_layout_min_size_scope>(alia_ctx_kernel(ctx));
        alia_layout_container_deactivate(ctx, &scope.node->container);
    }
}

} // extern "C"
