#include <alia/abi/base/geometry/box.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/layout/utilities/placement.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>

#include <algorithm>

using namespace alia::operators;

// An inset is a box with its child inside of it. It's transparent to layout
// where its flags don't say otherwise: without any, it fills the region that
// it's assigned, and it passes on its child's growth factor and baseline. It
// uses the default flow behavior, so it's always a single box.

namespace alia {

struct inset_layout_node
{
    alia_layout_container container;
    alia_edge_offsets offsets;
};

struct inset_scratch
{
    // These are for the inset as a whole (including its offsets).
    float min_width = 0.f;
    float natural_width = 0.f;
    float min_height = 0.f;
    float natural_height = 0.f;
    float ascent = 0.f;
};

// Is the inset's vertical placement up to its parent (and its child), rather
// than set by its own flags?
static bool
inset_has_transparent_y(
    inset_layout_node const& inset, alia_main_axis_index main_axis)
{
    return (alia_resolve_alignment_flags(inset.container.flags, main_axis)
            & ALIA_Y_ALIGNMENT_MASK)
        == 0;
}

alia_horizontal_requirements
inset_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    auto& inset = *reinterpret_cast<inset_layout_node*>(node);
    auto& scratch = claim_scratch<inset_scratch>(ctx->scratch);
    alia_horizontal_requirements x = {};
    if (inset.container.first_child)
    {
        x = alia_measure_horizontal(
            ctx, main_axis, inset.container.first_child);
    }
    // (The offsets can be negative.)
    x.min_size
        = (std::max) (0.f,
                      x.min_size + inset.offsets.left + inset.offsets.right);
    x.natural_size = (std::max) (0.f,
                                 x.natural_size + inset.offsets.left
                                     + inset.offsets.right);
    if ((inset.container.flags & ALIA_GROW) != 0)
        x.growth_factor = alia_resolve_growth_factor(inset.container.flags);
    scratch.min_width = x.min_size;
    scratch.natural_width = x.natural_size;
    return x;
}

alia_vertical_requirements
inset_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& inset = *reinterpret_cast<inset_layout_node*>(node);
    auto& scratch = use_scratch<inset_scratch>(ctx->scratch);
    alia_vertical_requirements y = {};
    if (inset.container.first_child)
    {
        auto const x = alia_resolve_container_x(
            alia_resolve_alignment_flags(inset.container.flags, main_axis),
            assigned_width,
            alia_layout_fit_size(
                scratch.min_width, scratch.natural_width, assigned_width));
        y = alia_measure_vertical(
            ctx,
            main_axis,
            inset.container.first_child,
            x.size - inset.offsets.left - inset.offsets.right);
    }
    y.min_size
        = (std::max) (0.f,
                      y.min_size + inset.offsets.top + inset.offsets.bottom);
    y.natural_size = (std::max) (0.f,
                                 y.natural_size + inset.offsets.top
                                     + inset.offsets.bottom);
    y.ascent += inset.offsets.top;
    y.descent += inset.offsets.bottom;
    if ((inset.container.flags & ALIA_GROW) != 0)
        y.growth_factor = alia_resolve_growth_factor(inset.container.flags);
    if (!inset_has_transparent_y(inset, main_axis))
    {
        y.baseline_role = alia_resolve_baseline_role(
            inset.container.flags, main_axis, y.baseline_role);
        y.min_size = alia_resolve_min_height(
            y.baseline_role, y.min_size, y.natural_size);
    }
    scratch.min_height = y.min_size;
    scratch.natural_height = y.natural_size;
    scratch.ascent = y.ascent;
    return y;
}

void
inset_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& inset = *reinterpret_cast<inset_layout_node*>(node);
    auto& scratch = use_scratch<inset_scratch>(ctx->scratch);

    alia_box const placement = alia_resolve_container_box(
        alia_resolve_alignment_flags(inset.container.flags, main_axis),
        box.size,
        baseline,
        {alia_layout_fit_size(
             scratch.min_width, scratch.natural_width, box.size.x),
         alia_layout_fit_size(
             scratch.min_height, scratch.natural_height, box.size.y)},
        scratch.ascent);
    alia_box const inset_box
        = {.min = box.min + placement.min, .size = placement.size};

    if ((inset.container.flags & ALIA_REPORT_BOX) != 0)
        *arena_alloc<alia_box>(ctx->arena) = inset_box;

    if (inset.container.first_child)
    {
        float const inset_baseline
            = inset_has_transparent_y(inset, main_axis)
                ? baseline
                : scratch.ascent;
        alia_assign_boxes(
            ctx,
            main_axis,
            inset.container.first_child,
            alia_box_shrink(inset_box, inset.offsets),
            inset_baseline - inset.offsets.top);
    }
}

alia_layout_node_vtable inset_vtable
    = {inset_measure_horizontal,
       inset_measure_vertical,
       inset_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

} // namespace alia

extern "C" {

using namespace alia;

struct alia_layout_inset_scope
{
    inset_layout_node* node;
};

void
alia_layout_inset_begin(
    alia_ui_context* ctx, alia_edge_offsets offsets, alia_layout_flags_t flags)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_push<alia_layout_inset_scope>(alia_ctx_kernel(ctx));
        inset_layout_node* node = arena_alloc<inset_layout_node>(
            alia_ctx_layout(ctx)->emission.arena);
        new (node) inset_layout_node{
            .container
            = {.base = {.vtable = &inset_vtable, .next_sibling = 0},
               .flags = flags,
               .first_child = 0},
            .offsets
            = alia_edge_offsets_scale(offsets, alia_ctx_geometry(ctx)->scale)};
        scope.node = node;
        alia_layout_container_activate(ctx, &node->container);
    }
}

void
alia_layout_inset_end(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope = stack_pop<alia_layout_inset_scope>(alia_ctx_kernel(ctx));
        alia_layout_container_deactivate(ctx, &scope.node->container);
    }
}

} // extern "C"
