#include <alia/abi/base/arena.h>

#include <alia/abi/panic.h>
#include <alia/impl/base/prelude.hpp>

#include <cassert>
#include <cstdint>

using namespace alia;

namespace {

void
panic_arena(void)
{
    alia_panic_info info = {
        .reason = ALIA_PANIC_OUT_OF_MEMORY,
        .subsystem = "memory",
        .msg = "arena exceeded its buffer",
    };
    alia_panic_now(&info);
}

} // namespace

extern "C" {

void
alia_arena_handle_out_of_memory(alia_arena* arena, size_t bytes_requested)
{
    if (!arena->grow.fn)
        panic_arena();

    // `bytes_requested` counts from the offset, but the callback wants what's
    // needed beyond the current capacity.
    if (bytes_requested > SIZE_MAX - arena->offset)
        panic_arena();
    size_t const required = arena->offset + bytes_requested;
    ALIA_ASSERT(required > arena->capacity);

    size_t const new_capacity = arena->grow.fn(
        arena->grow.user_data,
        arena->base,
        arena->capacity,
        required - arena->capacity);
    // A callback that breaks its contract would let the arena overrun its
    // buffer, so this is checked in every build.
    if (new_capacity < required)
        panic_arena();
    arena->capacity = new_capacity;
}

void*
alia_arena_alloc_aligned(alia_arena* arena, size_t bytes, size_t align)
{
    ALIA_ASSERT((bytes & (align - 1)) == 0);
    ALIA_ASSERT(align <= ALIA_MAX_ALIGN);

    if (align <= ALIA_MIN_ALIGN)
        return alia_arena_alloc(arena, alia_min_aligned_size(bytes));

    // The padding counts toward what's requested from the offset.
    size_t const aligned_offset = align_offset(arena->offset, align);
    if (aligned_offset + bytes > arena->capacity)
    {
        alia_arena_handle_out_of_memory(
            arena, aligned_offset - arena->offset + bytes);
    }

    arena->offset = aligned_offset + bytes;
    return arena->base + aligned_offset;
}

} // extern "C"
