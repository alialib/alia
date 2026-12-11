#pragma once

#include <alia/abi/base/memory.h>
#include <alia/abi/ui/layout/utilities/emission.h>

#include <stddef.h>
#include <stdint.h>

extern "C" {

struct alia_layout_placement_state
{
    // generation counter - bumped by `alia_layout_placement_clear`
    uint64_t generation;
    // end offset of the last resolved region
    size_t high_water;
};

struct alia_layout_system
{
    // pool table that owns the layout backing
    alia_memory_system* memory;
    // pool ID for the layout tree nodes
    alia_memory_pool_id node_pool;
    // pool ID for measurement scratch
    alia_memory_pool_id scratch_pool;
    // pool ID for the placement stream
    alia_memory_pool_id placement_pool;
    // the root node of the layout tree
    alia_layout_container root;
    // shared placement stream
    alia_layout_placement_state placement;
    // height that the root content needed at the width of the last resolve
    float content_height;
};

} // extern "C"

namespace alia {

// A layout resolution opens one scratch cursor and keeps it open across all
// of its phases. Each phase starts at the beginning of the scratch space, but
// the data that earlier phases left there is preserved, since later phases
// read it. (See `alia/abi/ui/layout/protocol.h`.)

// Rewind `scratch` to the start for the next phase, keeping its contents.
// `high_water` tracks the furthest point that any phase has reached.
inline void
rewind_layout_scratch(alia_bump_allocator& scratch, alia_offset& high_water)
{
    if (scratch.offset > high_water)
        high_water = scratch.offset;
    scratch.offset = 0;
}

// Publish the usage of all phases, close `scratch`, and trim its pool.
inline void
commit_layout_scratch(
    alia_layout_system* system,
    alia_bump_allocator& scratch,
    alia_offset high_water)
{
    if (scratch.offset < high_water)
        scratch.offset = high_water;
    alia_memory_commit_bump(system->memory, system->scratch_pool, &scratch);
    alia_memory_trim(
        system->memory, system->scratch_pool, ALIA_MEMORY_RETAIN_PEAK);
}

} // namespace alia
