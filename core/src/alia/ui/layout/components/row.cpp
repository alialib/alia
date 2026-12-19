#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/utilities/line.h>
#include <alia/abi/ui/layout/utilities/placement.h>
#include <alia/abi/ui/layout/utilities/sharing.h>
#include <alia/impl/ui/layout.hpp>

using namespace alia::operators;

namespace alia {

using row_layout_node = alia_layout_container;

struct row_scratch
{
    std::uint32_t child_count = 0;
    // (The minimum and starting sizes include the gaps.)
    alia_layout_sharing_totals totals = {};
    alia_line_requirements line = {};
};

alia_horizontal_requirements
row_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    (void) main_axis;
    auto& row = *reinterpret_cast<row_layout_node*>(node);
    auto& scratch = claim_scratch<row_scratch>(ctx->scratch);
    for (alia_layout_node* child = row.first_child; child != nullptr;
         child = child->next_sibling)
    {
        ++scratch.child_count;
    }
    alia_horizontal_requirements* x_requirements
        = arena_alloc_array<alia_horizontal_requirements>(
            ctx->scratch, scratch.child_count);
    alia_layout_sharing_totals totals = {};
    for (alia_layout_node* child = row.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const child_x
            = alia_measure_horizontal(ctx, ALIA_MAIN_AXIS_X, child);
        *x_requirements++ = child_x;
        alia_layout_sharing_totals_add(
            &totals,
            child_x.min_size,
            child_x.natural_size,
            child_x.growth_factor);
    }
    alia_layout_sharing_totals_add_fixed(
        &totals, alia_layout_gap_total(row.gap, scratch.child_count));
    scratch.totals = totals;
    return alia_horizontal_requirements{
        .min_size = totals.min_size,
        .natural_size = totals.natural_size,
        .growth_factor = alia_resolve_growth_factor(row.flags)};
}

alia_vertical_requirements
row_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& row = *reinterpret_cast<row_layout_node*>(node);
    auto& scratch = use_scratch<row_scratch>(ctx->scratch);
    alia_horizontal_requirements* x_requirements
        = arena_alloc_array<alia_horizontal_requirements>(
            ctx->scratch, scratch.child_count);
    // TODO: Stop repeating this logic everywhere.
    auto const placement = alia_resolve_container_x(
        alia_resolve_alignment_flags(row.flags, main_axis),
        assigned_width,
        alia_layout_fit_size(
            scratch.totals.min_size,
            scratch.totals.natural_size,
            assigned_width));
    alia_layout_sharing_terms const terms
        = alia_layout_share_space(&scratch.totals, placement.size);
    alia_line_requirements line = {};
    for (alia_layout_node* child = row.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const child_x = *x_requirements++;
        float const child_width = alia_layout_shared_size(
            terms,
            child_x.min_size,
            child_x.natural_size,
            child_x.growth_factor);
        auto const child_y
            = alia_measure_vertical(ctx, ALIA_MAIN_AXIS_X, child, child_width);
        alia_layout_line_fold_in_child(&line, &child_y);
    }
    alia_layout_line_finalize_height(&line);
    alia_baseline_role const baseline_role
        = alia_resolve_baseline_role(row.flags, main_axis, line.baseline_role);
    line.height = alia_resolve_min_height(
        baseline_role, line.height, line.natural_height);
    scratch.line = line;
    // A baseline-aligned row gets its natural height, so its baseline is
    // where its children's baseline group lands in that.
    float const row_ascent = alia_resolve_baseline(
        row.flags, line.natural_height, line.ascent, line.descent);
    return alia_vertical_requirements{
        .min_size = line.height,
        .natural_size = line.natural_height,
        .growth_factor = alia_resolve_growth_factor(row.flags),
        .ascent = row_ascent,
        .descent = line.natural_height - row_ascent,
        .baseline_role = baseline_role};
}

void
row_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& row = *reinterpret_cast<row_layout_node*>(node);
    auto& scratch = use_scratch<row_scratch>(ctx->scratch);
    alia_horizontal_requirements* x_requirements
        = arena_alloc_array<alia_horizontal_requirements>(
            ctx->scratch, scratch.child_count);
    alia_vec2f const fitted_size = {
        alia_layout_fit_size(
            scratch.totals.min_size, scratch.totals.natural_size, box.size.x),
        alia_layout_fit_size(
            scratch.line.height, scratch.line.natural_height, box.size.y)};
    auto const placement = alia_resolve_container_box(
        alia_resolve_alignment_flags(row.flags, main_axis),
        box.size,
        baseline,
        fitted_size,
        alia_resolve_baseline(
            row.flags,
            fitted_size.y,
            scratch.line.ascent,
            scratch.line.descent));
    if ((row.flags & ALIA_REPORT_BOX) != 0)
    {
        alia_box* reported_box = arena_alloc<alia_box>(ctx->arena);
        reported_box->min = box.min + placement.min;
        reported_box->size = placement.size;
    }
    alia_layout_sharing_terms const terms
        = alia_layout_share_space(&scratch.totals, placement.size.x);
    float current_x = box.min.x + placement.min.x;
    float const baseline_in_row = alia_resolve_baseline(
        row.flags,
        placement.size.y,
        scratch.line.ascent,
        scratch.line.descent);
    for (alia_layout_node* child = row.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const child_x = *x_requirements++;
        float const child_width = alia_layout_shared_size(
            terms,
            child_x.min_size,
            child_x.natural_size,
            child_x.growth_factor);
        alia_assign_boxes(
            ctx,
            ALIA_MAIN_AXIS_X,
            child,
            {.min = {current_x, box.min.y + placement.min.y},
             .size = {child_width, placement.size.y}},
            baseline_in_row);
        current_x += child_width + row.gap;
    }
}

alia_layout_node_vtable row_vtable
    = {row_measure_horizontal,
       row_measure_vertical,
       row_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

} // namespace alia

extern "C" {

void
alia_layout_row_begin(
    alia_ui_context* ctx, alia_layout_flags_t flags, float gap)
{
    ALIA_BEGIN_CORE_COMPONENT(alia_ctx_kernel(ctx), "row");
    alia_layout_container_simple_begin(
        ctx, &alia::row_vtable, flags, alia_px(ctx, gap));
}

void
alia_layout_row_end(alia_ui_context* ctx)
{
    alia_layout_container_simple_end(ctx);
    ALIA_END_CORE_COMPONENT(alia_ctx_kernel(ctx));
}

} // extern "C"
