#include <alia/abi/ui/layout/utilities/line.h>
#include <alia/abi/ui/layout/utilities/placement.h>
#include <alia/impl/ui/layout.hpp>

#include <algorithm>

using namespace alia::operators;

namespace alia {

using zstack_layout_node = alia_layout_container;

struct zstack_scratch
{
    // the largest requirements of any layer
    float min_width = 0, natural_width = 0;
    // The layers share a baseline, as the children on a line do.
    alia_line_requirements line = {};
};

alia_horizontal_requirements
zstack_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    auto& zstack = *reinterpret_cast<zstack_layout_node*>(node);
    auto& scratch = claim_scratch<zstack_scratch>(ctx->scratch);

    for (alia_layout_node* child = zstack.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const child_x = alia_measure_horizontal(ctx, main_axis, child);
        scratch.min_width = (std::max) (scratch.min_width, child_x.min_size);
        scratch.natural_width
            = (std::max) (scratch.natural_width, child_x.natural_size);
    }
    return alia_horizontal_requirements{
        .min_size = scratch.min_width,
        .natural_size = scratch.natural_width,
        .growth_factor = alia_resolve_growth_factor(zstack.flags)};
}

alia_vertical_requirements
zstack_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& zstack = *reinterpret_cast<zstack_layout_node*>(node);
    auto& scratch = use_scratch<zstack_scratch>(ctx->scratch);

    auto const assignment = alia_resolve_container_x(
        alia_resolve_alignment_flags(zstack.flags, main_axis),
        assigned_width,
        alia_layout_fit_size(
            scratch.min_width, scratch.natural_width, assigned_width));

    alia_line_requirements line = {};
    for (alia_layout_node* child = zstack.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const child_y
            = alia_measure_vertical(ctx, main_axis, child, assignment.size);
        alia_layout_line_fold_in_child(&line, &child_y);
    }
    alia_layout_line_finalize_height(&line);
    alia_baseline_role const baseline_role = alia_resolve_baseline_role(
        zstack.flags, main_axis, line.baseline_role);
    line.height = alia_resolve_min_height(
        baseline_role, line.height, line.natural_height);
    scratch.line = line;

    // A baseline-aligned stack gets its natural height, so its baseline is
    // where the layers' baseline group lands in that.
    float const stack_ascent = alia_resolve_baseline(
        zstack.flags, line.natural_height, line.ascent, line.descent);
    return alia_vertical_requirements{
        .min_size = line.height,
        .natural_size = line.natural_height,
        .growth_factor = alia_resolve_growth_factor(zstack.flags),
        .ascent = stack_ascent,
        .descent = line.natural_height - stack_ascent,
        .baseline_role = baseline_role};
}

void
zstack_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& zstack = *reinterpret_cast<zstack_layout_node*>(node);
    auto& scratch = use_scratch<zstack_scratch>(ctx->scratch);

    alia_vec2f const fitted_size
        = {alia_layout_fit_size(
               scratch.min_width, scratch.natural_width, box.size.x),
           alia_layout_fit_size(
               scratch.line.height, scratch.line.natural_height, box.size.y)};
    auto const placement = alia_resolve_container_box(
        alia_resolve_alignment_flags(zstack.flags, main_axis),
        box.size,
        baseline,
        fitted_size,
        alia_resolve_baseline(
            zstack.flags,
            fitted_size.y,
            scratch.line.ascent,
            scratch.line.descent));
    if ((zstack.flags & ALIA_REPORT_BOX) != 0)
    {
        alia_box* reported_box = arena_alloc<alia_box>(ctx->arena);
        reported_box->min = box.min + placement.min;
        reported_box->size = placement.size;
    }

    alia_box const child_box
        = {.min = box.min + placement.min, .size = placement.size};
    float const child_baseline = alia_resolve_baseline(
        zstack.flags,
        placement.size.y,
        scratch.line.ascent,
        scratch.line.descent);

    for (alia_layout_node* child = zstack.first_child; child != nullptr;
         child = child->next_sibling)
    {
        alia_assign_boxes(ctx, main_axis, child, child_box, child_baseline);
    }
}

alia_layout_node_vtable zstack_vtable
    = {zstack_measure_horizontal,
       zstack_measure_vertical,
       zstack_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

} // namespace alia

extern "C" {

void
alia_layout_zstack_begin(alia_ui_context* ctx, alia_layout_flags_t flags)
{
    alia_layout_container_simple_begin(ctx, &alia::zstack_vtable, flags, 0.f);
}

void
alia_layout_zstack_end(alia_ui_context* ctx)
{
    alia_layout_container_simple_end(ctx);
}

} // extern "C"
