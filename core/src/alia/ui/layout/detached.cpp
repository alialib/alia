#include <alia/abi/ui/layout/detached.h>

#include <alia/abi/base/memory.h>
#include <alia/abi/ui/layout/utilities.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>
#include <alia/ui/layout/system.h>

using namespace alia;

namespace {

struct detached_emission_scope
{
    alia_layout_node** old_next_ptr;
};

struct detached_placement_scope
{
    alia_arena_marker old_placement;
};

alia_vec2f
measure_detached_size(
    alia_layout_system* system, alia_layout_node* root, alia_vec2f max_size)
{
    alia_measurement_context ctx{};
    ctx.scratch = alia_memory_open_arena(system->memory, system->scratch_pool);
    alia_arena_marker scratch_high_water = alia_arena_mark(&ctx.scratch);
    alia_horizontal_requirements const horizontal
        = alia_measure_horizontal(&ctx, ALIA_MAIN_AXIS_X, root);

    float const width = alia_layout_fit_size(
        horizontal.min_size, horizontal.natural_size, max_size.x);

    rewind_layout_scratch(ctx.scratch, scratch_high_water);
    alia_vertical_requirements const vertical
        = alia_measure_vertical(&ctx, ALIA_MAIN_AXIS_X, root, width);
    commit_layout_scratch(system, ctx.scratch, scratch_high_water);

    return {
        .x = width,
        .y = alia_layout_fit_size(
            vertical.min_size, vertical.natural_size, max_size.y)};
}

} // namespace

extern "C" {

alia_vec2f
alia_layout_detached_measure(
    alia_ui_context* ctx, alia_layout_detached* detached, alia_vec2f max_size)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(detached);
    ALIA_ASSERT(alia_ctx_layout(ctx));
    ALIA_ASSERT(alia_ctx_layout(ctx)->system);

    if (!detached->root)
        return {0.f, 0.f};

    return measure_detached_size(
        alia_ctx_layout(ctx)->system, detached->root, max_size);
}

void
alia_layout_detached_assign(
    alia_ui_context* ctx, alia_layout_detached* detached, alia_vec2f size)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(detached);
    ALIA_ASSERT(alia_ctx_layout(ctx));
    ALIA_ASSERT(alia_ctx_layout(ctx)->system);

    alia_layout_system* system = alia_ctx_layout(ctx)->system;
    if (detached->generation == system->placement.generation)
        return;

    if (!detached->root)
    {
        detached->region = {.start = system->placement.end};
        detached->size = {0.f, 0.f};
        detached->generation = system->placement.generation;
        return;
    }

    detached->region
        = alia_layout_placement_resolve(system, detached->root, size, nullptr);
    detached->size = size;
    detached->generation = system->placement.generation;
}

void
alia_layout_detached_begin(
    alia_ui_context* ctx, alia_layout_detached* detached)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(detached);
    ALIA_ASSERT(alia_ctx_layout(ctx));

    if (is_refresh_event(*ctx))
    {
        auto& scope
            = stack_push<detached_emission_scope>(alia_ctx_kernel(ctx));
        scope.old_next_ptr = alia_ctx_layout(ctx)->emission.next_ptr;
        detached->root = nullptr;
        alia_ctx_layout(ctx)->emission.next_ptr = &detached->root;
    }
    else
    {
        ALIA_ASSERT(alia_ctx_layout(ctx)->system);
        ALIA_ASSERT(
            detached->generation
            == alia_ctx_layout(ctx)->system->placement.generation);
        auto& scope
            = stack_push<detached_placement_scope>(alia_ctx_kernel(ctx));
        alia_arena_allocator* placement = &alia_ctx_layout(ctx)->placement;
        scope.old_placement = alia_arena_mark(placement);
        alia_arena_jump(placement, detached->region.start);
    }
}

void
alia_layout_detached_end(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_ctx_layout(ctx));

    if (is_refresh_event(*ctx))
    {
        auto& scope = stack_pop<detached_emission_scope>(alia_ctx_kernel(ctx));
        *alia_ctx_layout(ctx)->emission.next_ptr = nullptr;
        alia_ctx_layout(ctx)->emission.next_ptr = scope.old_next_ptr;
    }
    else
    {
        auto& scope
            = stack_pop<detached_placement_scope>(alia_ctx_kernel(ctx));
        alia_arena_jump(&alia_ctx_layout(ctx)->placement, scope.old_placement);
    }
}

} // extern "C"
