#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/utilities/emission.h>
#include <alia/abi/ui/layout/utilities/line.h>
#include <alia/abi/ui/layout/utilities/placement.h>
#include <alia/abi/ui/layout/utilities/sharing.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>

#include <algorithm>

using namespace alia::operators;

namespace alia {

struct block_flow_layout_node
{
    alia_layout_node base;
    alia_layout_flags_t flags;
    alia_layout_node* first_child;
    float gap;
    float line_gap;
    float minimum_line_height;
};

static alia_layout_container*
block_flow_as_container(block_flow_layout_node* node)
{
    return reinterpret_cast<alia_layout_container*>(node);
}

struct block_flow_child_scratch
{
    alia_horizontal_requirements x;
    float assigned_width;
    alia_vertical_requirements y;
};

struct block_flow_scratch
{
    std::uint32_t child_count = 0;
    float max_child_width = 0, total_height = 0, ascent = 0;
};

alia_horizontal_requirements
block_flow_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    (void) main_axis;
    auto& block_flow = *reinterpret_cast<block_flow_layout_node*>(node);
    auto& scratch = claim_scratch<block_flow_scratch>(ctx->scratch);

    for (alia_layout_node* child = block_flow.first_child; child != nullptr;
         child = child->next_sibling)
    {
        ++scratch.child_count;
    }

    auto* child_scratch = arena_alloc_array<block_flow_child_scratch>(
        ctx->scratch, scratch.child_count);

    float max_child_width = 0;
    for (alia_layout_node* child = block_flow.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const child_x
            = alia_measure_horizontal(ctx, ALIA_MAIN_AXIS_X, child);
        max_child_width = (std::max) (max_child_width, child_x.min_size);
        child_scratch->x = child_x;
        ++child_scratch;
    }

    scratch.max_child_width = max_child_width;

    return alia_horizontal_requirements{
        .min_size = max_child_width,
        .natural_size = max_child_width,
        .growth_factor = alia_resolve_growth_factor(block_flow.flags)};
}

// Get the baseline of `line`, relative to the top of it. If the line is taller
// than its baseline group, this is where the group lands in it.
static float
block_flow_resolve_line_baseline(
    alia_layout_flags_t flags, alia_line_requirements const& line)
{
    return alia_resolve_baseline(
        flags, line.height, line.ascent, line.descent);
}

static alia_line_requirements
block_flow_measure_line_vertical(
    alia_measurement_context* ctx,
    int child_count,
    alia_layout_node* line_start_child,
    block_flow_child_scratch* child_scratch,
    alia_layout_sharing_terms terms,
    float minimum_line_height)
{
    alia_line_requirements line = {0};
    alia_layout_node* child = line_start_child;
    for (int i = 0; i < child_count; ++i)
    {
        auto& cs = child_scratch[i];
        float const assigned_width = alia_layout_shared_size(
            terms, cs.x.min_size, cs.x.natural_size, cs.x.growth_factor);
        cs.assigned_width = assigned_width;
        auto const child_y = alia_measure_vertical(
            ctx, ALIA_MAIN_AXIS_X, child, assigned_width);
        cs.y = child_y;
        alia_layout_line_fold_in_child(&line, &child_y);
        child = child->next_sibling;
    }
    alia_layout_line_finalize_height_with_minimum(&line, minimum_line_height);
    return line;
}

alia_vertical_requirements
block_flow_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& block_flow = *reinterpret_cast<block_flow_layout_node*>(node);
    auto& scratch = use_scratch<block_flow_scratch>(ctx->scratch);

    auto* child_scratch = arena_alloc_array<block_flow_child_scratch>(
        ctx->scratch, scratch.child_count);

    auto const assignment = alia_resolve_container_x(
        alia_resolve_alignment_flags(block_flow.flags, main_axis),
        assigned_width,
        scratch.max_child_width);

    float overall_height = 0, overall_ascent = 0;
    alia_baseline_role baseline_role = ALIA_BASELINE_ROLE_NONE;
    // totals for the current line, including its gaps
    alia_layout_sharing_totals line_totals = {};
    bool wrapping_has_occurred = false;
    alia_layout_node* line_start_child = block_flow.first_child;
    int child_index = 0, line_start_index = 0;
    float current_gap = 0;
    float current_line_gap = 0;
    for (alia_layout_node* child = block_flow.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const& cs = child_scratch[child_index];
        if (child_index > line_start_index
            && line_totals.min_size + current_gap + cs.x.min_size
                   > assignment.size)
        {
            int const line_child_count = child_index - line_start_index;
            auto line = block_flow_measure_line_vertical(
                ctx,
                line_child_count,
                line_start_child,
                child_scratch + line_start_index,
                alia_layout_share_space(&line_totals, assignment.size),
                block_flow.minimum_line_height);

            overall_height += current_line_gap;
            current_line_gap = block_flow.line_gap;
            if (!wrapping_has_occurred)
            {
                overall_ascent
                    = block_flow_resolve_line_baseline(block_flow.flags, line);
                baseline_role = line.baseline_role;
                wrapping_has_occurred = true;
            }
            overall_height += line.height;

            line_totals = {};
            line_start_index = child_index;
            line_start_child = child;
            current_gap = 0;
        }

        alia_layout_sharing_totals_add_fixed(&line_totals, current_gap);
        alia_layout_sharing_totals_add(
            &line_totals,
            cs.x.min_size,
            cs.x.natural_size,
            cs.x.growth_factor);
        ++child_index;
        current_gap = block_flow.gap;
    }

    {
        int const line_child_count = child_index - line_start_index;
        auto line = block_flow_measure_line_vertical(
            ctx,
            line_child_count,
            line_start_child,
            child_scratch + line_start_index,
            alia_layout_share_space(&line_totals, assignment.size),
            block_flow.minimum_line_height);

        overall_height += current_line_gap;
        if (!wrapping_has_occurred)
        {
            overall_ascent
                = block_flow_resolve_line_baseline(block_flow.flags, line);
            baseline_role = line.baseline_role;
            wrapping_has_occurred = true;
        }
        overall_height += line.height;
    }

    scratch.total_height = overall_height;
    scratch.ascent = overall_ascent;

    return alia_vertical_requirements{
        .min_size = overall_height,
        .natural_size = overall_height,
        .growth_factor = alia_resolve_growth_factor(block_flow.flags),
        .ascent = overall_ascent,
        .descent = overall_height - overall_ascent,
        .baseline_role = alia_resolve_baseline_role(
            block_flow.flags, main_axis, baseline_role)};
}

static void
block_flow_assign_line_boxes(
    alia_placement_context* ctx,
    alia_layout_flags_t block_flags,
    alia_vec2f position,
    float gap,
    alia_line_requirements& line,
    int child_count,
    alia_layout_node* line_start_child,
    block_flow_child_scratch* child_scratch)
{
    alia_layout_line_finalize_height(&line);
    float const baseline = block_flow_resolve_line_baseline(block_flags, line);
    alia_layout_node* child = line_start_child;
    for (int i = 0; i < child_count; ++i)
    {
        auto const& cs = child_scratch[i];
        alia_assign_boxes(
            ctx,
            ALIA_MAIN_AXIS_X,
            child,
            {.min = position, .size = {cs.assigned_width, line.height}},
            baseline);
        position.x += cs.assigned_width + gap;
        child = child->next_sibling;
    }
}

void
block_flow_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& block_flow = *reinterpret_cast<block_flow_layout_node*>(node);
    auto& scratch = use_scratch<block_flow_scratch>(ctx->scratch);

    auto* child_scratch = arena_alloc_array<block_flow_child_scratch>(
        ctx->scratch, scratch.child_count);

    if (scratch.child_count == 0)
        return;

    auto const placement = alia_resolve_container_box(
        alia_resolve_alignment_flags(block_flow.flags, main_axis),
        box.size,
        baseline,
        {scratch.max_child_width, scratch.total_height},
        scratch.ascent);

    if ((block_flow.flags & ALIA_REPORT_BOX) != 0)
    {
        alia_box* reported_box = arena_alloc<alia_box>(ctx->arena);
        reported_box->min = box.min + placement.min;
        reported_box->size = placement.size;
    }

    alia_line_requirements line = {0};
    float assignment_x_base = box.min.x + placement.min.x,
          assignment_x_offset = 0, assignment_y = box.min.y + placement.min.y;
    // Redo the wrapping process from measurement using min sizes against the
    // resolved content width. (In theory, the assigned child widths should
    // yield the same break positions, but they are more susceptible to
    // floating point error.)
    float wrapping_x_offset = 0;
    alia_layout_node* line_start_child = block_flow.first_child;
    int child_index = 0, line_start_index = 0;
    float current_gap = 0;
    for (alia_layout_node* child = block_flow.first_child; child != nullptr;
         child = child->next_sibling)
    {
        auto const& cs = child_scratch[child_index];
        // TODO: This index check is probably overly defensive w.r.t. floating
        // point errors.
        if (child_index > line_start_index
            && wrapping_x_offset + current_gap + cs.x.min_size
                   > placement.size.x)
        {
            int const line_child_count = child_index - line_start_index;

            auto const spacing = alia_layout_justify_line(
                block_flow.flags,
                placement.size.x - assignment_x_offset,
                line_child_count);

            alia_layout_line_finalize_height_with_minimum(
                &line, block_flow.minimum_line_height);

            block_flow_assign_line_boxes(
                ctx,
                block_flow.flags,
                {assignment_x_base + spacing.before_items, assignment_y},
                spacing.between_items + block_flow.gap,
                line,
                line_child_count,
                line_start_child,
                child_scratch + line_start_index);

            assignment_x_offset = 0;
            assignment_y += line.height + block_flow.line_gap;
            alia_layout_line_reset(&line);
            line_start_index = child_index;
            line_start_child = child;
            wrapping_x_offset = 0;
            current_gap = 0;
        }

        // (This is added up in the same order as it is in measurement.)
        wrapping_x_offset += current_gap;
        wrapping_x_offset += cs.x.min_size;
        alia_layout_line_fold_in_child(&line, &cs.y);
        assignment_x_offset += current_gap + cs.assigned_width;
        current_gap = block_flow.gap;
        ++child_index;
    }

    if (line_start_child != nullptr)
    {
        int const line_child_count
            = static_cast<int>(scratch.child_count) - line_start_index;
        auto const spacing = alia_layout_justify_line(
            block_flow.flags,
            placement.size.x - assignment_x_offset,
            line_child_count);

        alia_layout_line_finalize_height_with_minimum(
            &line, block_flow.minimum_line_height);

        block_flow_assign_line_boxes(
            ctx,
            block_flow.flags,
            {assignment_x_base + spacing.before_items, assignment_y},
            spacing.between_items + block_flow.gap,
            line,
            line_child_count,
            line_start_child,
            child_scratch + line_start_index);
    }
}

alia_layout_node_vtable block_flow_vtable
    = {block_flow_measure_horizontal,
       block_flow_measure_vertical,
       block_flow_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

} // namespace alia

extern "C" {

struct alia_layout_block_flow_scope
{
    alia::block_flow_layout_node* node;
};

void
alia_layout_block_flow_begin(
    alia_ui_context* ctx,
    alia_layout_flags_t flags,
    float gap,
    float line_gap,
    float minimum_line_height)
{
    if (alia::is_refresh_event(*ctx))
    {
        auto& scope = alia::stack_push<alia_layout_block_flow_scope>(
            alia_ctx_kernel(ctx));
        auto& emission = alia_ctx_layout(ctx)->emission;
        auto* node
            = alia::arena_alloc<alia::block_flow_layout_node>(emission.arena);
        scope.node = node;
        *node = alia::block_flow_layout_node{
            .base = {.vtable = &alia::block_flow_vtable, .next_sibling = 0},
            .flags = flags,
            .first_child = 0,
            .gap = alia_px(ctx, gap),
            .line_gap = alia_px(ctx, line_gap),
            .minimum_line_height = alia_px(ctx, minimum_line_height)};
        alia_layout_container_activate(
            ctx, alia::block_flow_as_container(node));
    }
}

void
alia_layout_block_flow_end(alia_ui_context* ctx)
{
    if (alia::is_refresh_event(*ctx))
    {
        auto& scope = alia::stack_pop<alia_layout_block_flow_scope>(
            alia_ctx_kernel(ctx));
        alia_layout_container_deactivate(
            ctx, alia::block_flow_as_container(scope.node));
    }
}

} // extern "C"
