#include <alia/ui/layout/system.h>

#include <alia/abi/ui/layout/placement.h>
#include <alia/abi/ui/system/memory.h>

using namespace alia;

extern "C" {

void
alia_layout_system_init(alia_layout_system* system, alia_memory_system* memory)
{
    ALIA_ASSERT(system);
    ALIA_ASSERT(memory);

    system->memory = memory;
    system->root = alia_layout_container{
        .base = {.vtable = nullptr, .next_sibling = nullptr},
        .flags = 0,
        .first_child = 0};
    system->placement.generation = 0;
    system->content_height = 0;

    system->node_pool = alia_memory_register_pool(
        memory, "layout/nodes", ALIA_MEMORY_POOL_ARENA, 0);
    system->scratch_pool = alia_memory_register_pool(
        memory,
        "layout/scratch",
        ALIA_MEMORY_POOL_ARENA,
        ALIA_MEMORY_PASS_LOCAL);
    system->placement_pool = alia_memory_register_pool(
        memory, "layout/placements", ALIA_MEMORY_POOL_ARENA, 0);
    system->placement.end
        = alia_memory_arena_start(memory, system->placement_pool);
}

void
alia_layout_system_resolve(
    alia_layout_system* system, alia_vec2f available_space)
{
    alia_layout_placement_clear(system);

    system->content_height = 0;
    alia_layout_node* root_node = system->root.first_child;
    if (!root_node)
        return;

    alia_layout_placement_resolve(
        system, root_node, available_space, &system->content_height);
}

} // extern "C"
