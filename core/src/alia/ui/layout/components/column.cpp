#include <alia/ui/layout/components/column.h>

#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/utilities/placement.h>
#include <alia/abi/ui/layout/utilities/sharing.h>
#include <alia/impl/ui/layout.hpp>

#include <algorithm>

using namespace alia::operators;

namespace alia {

struct column_scratch
{
    std::uint32_t child_count = 0;
    // the largest requirements of any child
    float min_width = 0, natural_width = 0;
    // (The minimum and starting sizes include the gaps.)
    alia_layout_sharing_totals totals = {};
    float baseline = 0;
};

alia_horizontal_requirements
column_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    (void) main_axis;
    auto& column = *reinterpret_cast<column_layout_node*>(node);
    auto& scratch = claim_scratch<column_scratch>(ctx->scratch);

    for (alia_layout_node* child = column.first_child; child != nullptr;
         child = child->next_sibling)
    {
        ++scratch.child_count;
    }
    alia_vertical_requirements* y_requirements
        = arena_alloc_array<alia_vertical_requirements>(
            ctx->scratch, scratch.child_count);

    for (alia_layout_node* child = column.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const child_x
            = alia_measure_horizontal(ctx, ALIA_MAIN_AXIS_Y, child);
        scratch.min_width = (std::max) (scratch.min_width, child_x.min_size);
        scratch.natural_width
            = (std::max) (scratch.natural_width, child_x.natural_size);
    }
    return alia_horizontal_requirements{
        .min_size = scratch.min_width,
        .natural_size = scratch.natural_width,
        .growth_factor = alia_resolve_growth_factor(column.flags)};
}

alia_vertical_requirements
column_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& column = *reinterpret_cast<column_layout_node*>(node);
    auto& scratch = use_scratch<column_scratch>(ctx->scratch);
    alia_vertical_requirements* y_requirements
        = arena_alloc_array<alia_vertical_requirements>(
            ctx->scratch, scratch.child_count);
    auto const assignment = alia_resolve_container_x(
        alia_resolve_alignment_flags(column.flags, main_axis),
        assigned_width,
        alia_layout_fit_size(
            scratch.min_width, scratch.natural_width, assigned_width));
    alia_layout_sharing_totals totals = {};
    alia_vertical_requirements* requirement_i = y_requirements;
    for (alia_layout_node* child = column.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const child_y = alia_measure_vertical(
            ctx, ALIA_MAIN_AXIS_Y, child, assignment.size);
        *requirement_i++ = child_y;
        alia_layout_sharing_totals_add(
            &totals,
            child_y.min_size,
            child_y.natural_size,
            child_y.growth_factor);
    }
    alia_layout_sharing_totals_add_fixed(
        &totals, alia_layout_gap_total(column.gap, scratch.child_count));
    // A column's baseline is that of its first child.
    alia_baseline_role baseline_role = ALIA_BASELINE_ROLE_NONE;
    if (scratch.child_count > 0)
    {
        scratch.baseline = y_requirements->ascent;
        baseline_role = y_requirements->baseline_role;
    }
    baseline_role
        = alia_resolve_baseline_role(column.flags, main_axis, baseline_role);
    scratch.totals = totals;
    return alia_vertical_requirements{
        .min_size = alia_resolve_min_height(
            baseline_role, totals.min_size, totals.natural_size),
        .natural_size = totals.natural_size,
        .growth_factor = alia_resolve_growth_factor(column.flags),
        .ascent = scratch.baseline,
        .descent = totals.natural_size - scratch.baseline,
        .baseline_role = baseline_role};
}

void
column_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& column = *reinterpret_cast<column_layout_node*>(node);
    auto& scratch = use_scratch<column_scratch>(ctx->scratch);
    alia_vertical_requirements* y_requirements
        = arena_alloc_array<alia_vertical_requirements>(
            ctx->scratch, scratch.child_count);
    auto const assignment = alia_resolve_container_box(
        alia_resolve_alignment_flags(column.flags, main_axis),
        box.size,
        baseline,
        {alia_layout_fit_size(
             scratch.min_width, scratch.natural_width, box.size.x),
         alia_layout_fit_size(
             scratch.totals.min_size,
             scratch.totals.natural_size,
             box.size.y)},
        scratch.baseline);
    if ((column.flags & ALIA_REPORT_BOX) != 0)
    {
        alia_box* reported_box = arena_alloc<alia_box>(ctx->arena);
        reported_box->min = box.min + assignment.min;
        reported_box->size = assignment.size;
    }
    alia_layout_sharing_terms const terms
        = alia_layout_share_space(&scratch.totals, assignment.size.y);
    float current_y = box.min.y + assignment.min.y;
    for (alia_layout_node* child = column.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const child_y = *y_requirements++;
        float const assigned_height = alia_layout_shared_size(
            terms,
            child_y.min_size,
            child_y.natural_size,
            child_y.growth_factor);
        alia_assign_boxes(
            ctx,
            ALIA_MAIN_AXIS_Y,
            child,
            {.min = {box.min.x + assignment.min.x, current_y},
             .size = {assignment.size.x, assigned_height}},
            alia_resolve_baseline(
                column.flags,
                assigned_height,
                child_y.ascent,
                child_y.descent));
        current_y += assigned_height + column.gap;
    }
}

alia_layout_node_vtable column_vtable
    = {column_measure_horizontal,
       column_measure_vertical,
       column_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

} // namespace alia

extern "C" {

void
alia_layout_column_begin(
    alia_ui_context* ctx, alia_layout_flags_t flags, float gap)
{
    ALIA_BEGIN_CORE_COMPONENT(alia_ctx_kernel(ctx), "column");
    alia_layout_container_simple_begin(
        ctx, &alia::column_vtable, flags, alia_px(ctx, gap));
}

void
alia_layout_column_end(alia_ui_context* ctx)
{
    alia_layout_container_simple_end(ctx);
    ALIA_END_CORE_COMPONENT(alia_ctx_kernel(ctx));
}

} // extern "C"
