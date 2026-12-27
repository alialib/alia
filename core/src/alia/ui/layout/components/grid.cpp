#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/layout/utilities/line.h>
#include <alia/abi/ui/layout/utilities/placement.h>
#include <alia/abi/ui/layout/utilities/sharing.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>
#include <alia/ui/layout/components/column.h>

#include <algorithm>

namespace alia {

struct grid_row_layout_node;

struct grid_scratch;

struct grid_layout_node
{
    alia_layout_node base = {};
    grid_row_layout_node* first_row = nullptr;
    grid_scratch* scratch = nullptr;
    column_layout_node column = {};
    alia_arena_marker scratch_marker = {};
};

struct grid_row_layout_node
{
    alia_layout_container container = {};
    grid_layout_node* grid = nullptr;
    alia_arena_marker scratch_marker = {};
    grid_row_layout_node* next_row = nullptr;
};

struct grid_scratch
{
    int column_count = 0;
    alia_horizontal_requirements* columns = nullptr;
    alia_layout_sharing_totals totals = {};
};

struct grid_row_scratch
{
    alia_line_requirements line = {};
};

int
count_columns(grid_layout_node* grid)
{
    // TODO: Add faster paths.
    int max_column_count = 0;
    for (auto row = grid->first_row; row; row = row->next_row)
    {
        int column_count = 0;
        for (auto child = row->container.first_child; child;
             child = child->next_sibling)
        {
            ++column_count;
        }
        max_column_count = (std::max) (max_column_count, column_count);
    }
    return max_column_count;
}

alia_horizontal_requirements
grid_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    auto& grid = *reinterpret_cast<grid_layout_node*>(node);
    grid.scratch = &claim_scratch<grid_scratch>(ctx->scratch);
    grid.scratch->column_count = count_columns(&grid);
    grid.scratch->columns = arena_alloc_array<alia_horizontal_requirements>(
        ctx->scratch, grid.scratch->column_count);
    // Initialize the column requirements to zero.
    // (Each row's requirements will be folded in using `max`.)
    for (int i = 0; i < grid.scratch->column_count; ++i)
        grid.scratch->columns[i] = alia_horizontal_requirements{};
    // All the work of actually measuring the horizontal requirements of the
    // grid rows is done up-front, here. The grid rows will be contained within
    // the nested column below, and they will simply report these results back
    // to the column (uniformly).
    for (auto row = grid.first_row; row; row = row->next_row)
    {
        row->scratch_marker = alia_arena_mark(&ctx->scratch);
        claim_scratch<grid_row_scratch>(ctx->scratch);
        int column_index = 0;
        for (alia_layout_node* child = row->container.first_child;
             child != nullptr;
             child = child->next_sibling, ++column_index)
        {
            auto const child_x
                = alia_measure_horizontal(ctx, ALIA_MAIN_AXIS_X, child);
            auto& column = grid.scratch->columns[column_index];
            column.min_size = (std::max) (column.min_size, child_x.min_size);
            column.natural_size
                = (std::max) (column.natural_size, child_x.natural_size);
            column.growth_factor
                = (std::max) (column.growth_factor, child_x.growth_factor);
        }
    }
    alia_layout_sharing_totals totals = {};
    for (int i = 0; i < grid.scratch->column_count; ++i)
    {
        auto const& column = grid.scratch->columns[i];
        alia_layout_sharing_totals_add(
            &totals,
            column.min_size,
            column.natural_size,
            column.growth_factor);
    }
    grid.scratch->totals = totals;
    // We still invoke the column, even though we know what the rows are going
    // to contribute to it. There might be other nodes in the column that
    // affect the results.
    grid.scratch_marker = alia_arena_mark(&ctx->scratch);
    return column_measure_horizontal(
        ctx, main_axis, upcast<alia_layout_node>(&grid.column));
}

alia_vertical_requirements
grid_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& grid = *reinterpret_cast<grid_layout_node*>(node);
    alia_arena_jump(&ctx->scratch, grid.scratch_marker);
    return column_measure_vertical(
        ctx,
        main_axis,
        upcast<alia_layout_node>(&grid.column),
        assigned_width);
}

void
grid_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& grid = *reinterpret_cast<grid_layout_node*>(node);
    alia_arena_jump(&ctx->scratch, grid.scratch_marker);
    column_assign_boxes(
        ctx, main_axis, upcast<alia_layout_node>(&grid.column), box, baseline);
}

alia_layout_node_vtable grid_vtable
    = {grid_measure_horizontal,
       grid_measure_vertical,
       grid_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

alia_horizontal_requirements
grid_row_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    (void) main_axis;
    auto& grid_row = *reinterpret_cast<grid_row_layout_node*>(node);
    auto const marker = alia_arena_mark(&ctx->scratch);
    alia_arena_jump(&ctx->scratch, grid_row.scratch_marker);
    auto& scratch = use_scratch<grid_row_scratch>(ctx->scratch);
    alia_arena_jump(&ctx->scratch, marker);
    return alia_horizontal_requirements{
        .min_size = grid_row.grid->scratch->totals.min_size,
        .natural_size = grid_row.grid->scratch->totals.natural_size,
        .growth_factor = alia_resolve_growth_factor(grid_row.container.flags)};
}

alia_vertical_requirements
grid_row_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& grid_row = *reinterpret_cast<grid_row_layout_node*>(node);
    auto const marker = alia_arena_mark(&ctx->scratch);
    alia_arena_jump(&ctx->scratch, grid_row.scratch_marker);
    auto& scratch = use_scratch<grid_row_scratch>(ctx->scratch);
    auto& grid = *grid_row.grid;
    auto const placement = alia_resolve_container_x(
        alia_resolve_alignment_flags(grid_row.container.flags, main_axis),
        assigned_width,
        alia_layout_fit_size(
            grid.scratch->totals.min_size,
            grid.scratch->totals.natural_size,
            assigned_width));
    alia_layout_sharing_terms const terms
        = alia_layout_share_space(&grid.scratch->totals, placement.size);
    alia_line_requirements line = {};
    auto const* column_data = grid.scratch->columns;
    for (alia_layout_node* child = grid_row.container.first_child;
         child != nullptr;
         child = child->next_sibling)
    {
        auto const child_x = *column_data++;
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
    alia_baseline_role const baseline_role = alia_resolve_baseline_role(
        grid_row.container.flags, main_axis, line.baseline_role);
    line.height = alia_resolve_min_height(
        baseline_role, line.height, line.natural_height);
    scratch.line = line;
    alia_arena_jump(&ctx->scratch, marker);
    // A baseline-aligned row gets its natural height, so its baseline is
    // where its children's baseline group lands in that.
    float const row_ascent = alia_resolve_baseline(
        grid_row.container.flags,
        line.natural_height,
        line.ascent,
        line.descent);
    return alia_vertical_requirements{
        .min_size = line.height,
        .natural_size = line.natural_height,
        .growth_factor = alia_resolve_growth_factor(grid_row.container.flags),
        .ascent = row_ascent,
        .descent = line.natural_height - row_ascent,
        .baseline_role = baseline_role};
}

void
grid_row_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& grid_row = *reinterpret_cast<grid_row_layout_node*>(node);
    auto const marker = alia_arena_mark(&ctx->scratch);
    alia_arena_jump(&ctx->scratch, grid_row.scratch_marker);
    auto& scratch = use_scratch<grid_row_scratch>(ctx->scratch);
    auto& grid = *grid_row.grid;
    alia_vec2f const fitted_size
        = {alia_layout_fit_size(
               grid.scratch->totals.min_size,
               grid.scratch->totals.natural_size,
               box.size.x),
           alia_layout_fit_size(
               scratch.line.height, scratch.line.natural_height, box.size.y)};
    auto const placement = alia_resolve_container_box(
        alia_resolve_alignment_flags(grid_row.container.flags, main_axis),
        box.size,
        baseline,
        fitted_size,
        alia_resolve_baseline(
            grid_row.container.flags,
            fitted_size.y,
            scratch.line.ascent,
            scratch.line.descent));
    if ((grid_row.container.flags & ALIA_REPORT_BOX) != 0)
    {
        alia_box* reported_box = arena_alloc<alia_box>(ctx->arena);
        reported_box->min = alia_vec2f_add(box.min, placement.min);
        reported_box->size = placement.size;
    }
    float current_x = box.min.x + placement.min.x;
    alia_layout_sharing_terms const terms
        = alia_layout_share_space(&grid.scratch->totals, placement.size.x);
    float const baseline_in_row = alia_resolve_baseline(
        grid_row.container.flags,
        placement.size.y,
        scratch.line.ascent,
        scratch.line.descent);
    auto const* column_data = grid.scratch->columns;
    for (alia_layout_node* child = grid_row.container.first_child;
         child != nullptr;
         child = child->next_sibling)
    {
        auto const child_x = *column_data++;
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
        current_x += child_width;
    }
    alia_arena_jump(&ctx->scratch, marker);
}

alia_layout_node_vtable grid_row_vtable = {
    grid_row_measure_horizontal,
    grid_row_measure_vertical,
    grid_row_assign_boxes,
};

} // namespace alia

using namespace alia;

extern "C" {

typedef struct alia_layout_grid_scope
{
    grid_layout_node* grid = nullptr;
    grid_row_layout_node** next_row_ptr = nullptr;
} alia_layout_grid_scope;

alia_layout_grid_handle
alia_layout_grid_begin(alia_ui_context* ctx, alia_layout_flags_t flags)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope = stack_push<alia_layout_grid_scope>(alia_ctx_kernel(ctx));
        auto& emission = alia_ctx_layout(ctx)->emission;
        grid_layout_node* node = arena_alloc<grid_layout_node>(emission.arena);
        scope.grid = node;
        scope.next_row_ptr = &node->first_row;
        new (node) grid_layout_node{
            .base = {.vtable = &grid_vtable, .next_sibling = nullptr},
            .first_row = nullptr,
            .scratch = nullptr,
            .column
            = {.base
               = {.vtable = &alia::column_vtable, .next_sibling = nullptr},
               .flags = flags,
               .first_child = nullptr},
        };
        *emission.next_ptr = &node->base;
        emission.next_ptr = &node->column.first_child;
        return &scope;
    }
    return nullptr;
}

void
alia_layout_grid_end(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope = stack_pop<alia_layout_grid_scope>(alia_ctx_kernel(ctx));
        *scope.next_row_ptr = 0;
        auto& emission = alia_ctx_layout(ctx)->emission;
        *emission.next_ptr = 0;
        emission.next_ptr = &scope.grid->base.next_sibling;
    }
}

struct grid_row_layout_node_scope
{
    grid_row_layout_node* node;
};

void
alia_layout_grid_row_begin(
    alia_ui_context* ctx,
    alia_layout_grid_handle grid,
    alia_layout_flags_t flags)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_push<grid_row_layout_node_scope>(alia_ctx_kernel(ctx));
        auto& emission = alia_ctx_layout(ctx)->emission;
        auto* node = arena_alloc<grid_row_layout_node>(emission.arena);
        new (node) grid_row_layout_node{
            .container
            = {.base = {.vtable = &grid_row_vtable, .next_sibling = nullptr},
               .flags = flags,
               .first_child = nullptr},
            .grid = grid->grid,
            .next_row = nullptr};
        scope.node = node;
        alia_layout_container_activate(ctx, &node->container);
        *grid->next_row_ptr = node;
        grid->next_row_ptr = &node->next_row;
    }
}

void
alia_layout_grid_row_end(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_pop<grid_row_layout_node_scope>(alia_ctx_kernel(ctx));
        alia_layout_container_deactivate(ctx, &scope.node->container);
    }
}

} // extern "C"
