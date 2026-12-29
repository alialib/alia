#include <alia/abi/ui/layout/placement.h>

#include <alia/abi/base/arena.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/ui/layout/utilities.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/stack.hpp>
#include <alia/ui/layout/system.h>

#include <alia/abi/ui/context.h>

using namespace alia;

namespace {

struct placement_consume_scope
{
    alia_arena_marker old_position;
};

} // namespace

extern "C" {

void
alia_layout_placement_clear(alia_layout_system* system)
{
    ALIA_ASSERT(system);
    ++system->placement.generation;
    alia_memory_clear_pool(system->memory, system->placement_pool);
    system->placement.end
        = alia_memory_arena_start(system->memory, system->placement_pool);
}

alia_layout_placement_generation
alia_layout_placement_current_generation(alia_layout_system const* system)
{
    ALIA_ASSERT(system);
    return system->placement.generation;
}

alia_layout_placement_region
alia_layout_placement_resolve(
    alia_layout_system* system,
    alia_layout_node* root,
    alia_vec2f available_space,
    float* required_height)
{
    ALIA_ASSERT(system);
    ALIA_ASSERT(root);
    // Only a single root node is placed (and given all of the available
    // space). Content with several top-level nodes must put them in a
    // container (as the shell does with a column).
    ALIA_ASSERT(root->next_sibling == nullptr);

    alia_layout_placement_region const region
        = {.start = system->placement.end};

    alia_memory_system* memory = system->memory;
    alia_measurement_context measurement{};
    measurement.scratch = alia_memory_open_arena(memory, system->scratch_pool);
    alia_arena_marker scratch_high_water
        = alia_arena_mark(&measurement.scratch);
    alia_measure_horizontal(&measurement, ALIA_MAIN_AXIS_X, root);
    rewind_layout_scratch(measurement.scratch, scratch_high_water);
    alia_vertical_requirements const vertical = alia_measure_vertical(
        &measurement, ALIA_MAIN_AXIS_X, root, available_space.x);
    if (required_height)
        *required_height = vertical.natural_size;

    alia_placement_context placement;
    placement.scratch = measurement.scratch;
    rewind_layout_scratch(placement.scratch, scratch_high_water);
    placement.arena = alia_memory_open_arena(memory, system->placement_pool);
    alia_arena_jump(&placement.arena, region.start);
    alia_assign_boxes(
        &placement,
        ALIA_MAIN_AXIS_X,
        root,
        {.min = {0, 0}, .size = available_space},
        vertical.ascent);
    system->placement.end = alia_arena_mark(&placement.arena);

    commit_layout_scratch(system, placement.scratch, scratch_high_water);
    alia_memory_commit_arena(memory, system->placement_pool, &placement.arena);
    alia_memory_trim(memory, system->placement_pool, ALIA_MEMORY_RETAIN_USED);

    return region;
}

void
alia_layout_placement_push(
    alia_ui_context* ctx, alia_layout_placement_region region)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_ctx_layout(ctx));
    auto& scope = stack_push<placement_consume_scope>(alia_ctx_kernel(ctx));
    alia_arena_allocator* placement = &alia_ctx_layout(ctx)->placement;
    scope.old_position = alia_arena_mark(placement);
    alia_arena_jump(placement, region.start);
}

void
alia_layout_placement_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_ctx_layout(ctx));
    auto& scope = stack_pop<placement_consume_scope>(alia_ctx_kernel(ctx));
    alia_arena_jump(&alia_ctx_layout(ctx)->placement, scope.old_position);
}

} // extern "C"
