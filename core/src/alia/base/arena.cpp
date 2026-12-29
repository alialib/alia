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
alia_arena_reserve(alia_arena_allocator* arena, size_t bytes_requested)
{
    if (bytes_requested <= arena->capacity - arena->offset)
        return;
    if (!arena->grow.fn)
        panic_arena();

    alia_memory_chunk* const chunk = arena->grow.fn(
        arena->grow.user_data, arena->chunk, arena->offset, bytes_requested);
    if (chunk != arena->chunk)
    {
        arena->chunk = chunk;
        arena->base = chunk->base;
        arena->offset = 0;
    }
    // Even if it's the same chunk, it may have grown.
    arena->capacity = chunk->capacity;
    // A callback that breaks its contract would let the arena overrun its
    // chunk, so this is checked in every build.
    if (arena->offset > arena->capacity
        || bytes_requested > arena->capacity - arena->offset)
    {
        panic_arena();
    }
}

void*
alia_arena_alloc_aligned(
    alia_arena_allocator* arena, size_t bytes, size_t align)
{
    ALIA_ASSERT((bytes & (align - 1)) == 0);
    ALIA_ASSERT(align <= ALIA_MAX_ALIGN);

    if (align <= ALIA_MIN_ALIGN)
        return alia_arena_alloc(arena, alia_min_aligned_size(bytes));

    size_t aligned_offset = align_offset(arena->offset, align);
    if (aligned_offset + bytes > arena->capacity)
    {
        // The padding counts toward what's requested from the offset. (If this
        // moves to another chunk, there isn't any, since chunks have
        // `ALIA_MAX_ALIGN` alignment.)
        alia_arena_reserve(arena, aligned_offset - arena->offset + bytes);
        aligned_offset = align_offset(arena->offset, align);
    }

    arena->offset = aligned_offset + bytes;
    return arena->base + aligned_offset;
}

void
alia_arena_reset(alia_arena_allocator* arena)
{
    alia_memory_chunk* first = arena->chunk;
    while (first && first->previous)
        first = first->previous;
    alia_arena_jump(arena, {.chunk = first, .offset = 0});
}

} // extern "C"
