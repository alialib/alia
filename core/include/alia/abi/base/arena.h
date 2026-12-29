#ifndef ALIA_ABI_BASE_ARENA_H
#define ALIA_ABI_BASE_ARENA_H

#include <alia/abi/prelude.h>

#include <stddef.h>
#include <stdint.h>

ALIA_EXTERN_C_BEGIN

// a block of memory in an arena - An arena can have several of these. They're
// in the order that they were added.
typedef struct alia_memory_chunk
{
    uint8_t* base;
    size_t capacity;
    // total capacity of the chunks before this one
    size_t preceding_capacity;
    struct alia_memory_chunk* previous;
    struct alia_memory_chunk* next;
} alia_memory_chunk;

// a callback that reserves more memory for an arena allocator - `fn` is called
// when `bytes_requested` bytes don't fit past `offset` in `chunk`. It returns
// a chunk with enough space for them, or it doesn't return at all. It can grow
// `chunk` in place and return that, in which case the bytes go at `offset`.
// Otherwise, it returns a later chunk, and they go at the start of that.
//
// Asking again under the same conditions must lead to the same response, even
// if chunks have been added in the meantime. (Code can go back to a marker and
// repeat its allocations to find what it stored there.)
//
typedef struct alia_grow_callback
{
    alia_memory_chunk* (*fn)(
        void* user_data,
        alia_memory_chunk* chunk,
        size_t offset,
        size_t bytes_requested);
    void* user_data;
} alia_grow_callback;

// `alia_arena_allocator` is an allocator for a (possibly chunk-based) arena.
// It doesn't own the arena's memory, so it's essentially just a cursor for a
// particular position within a particular chunk in the arena. The arena itself
// is typically backed by a memory pool (in which case this is only good while
// the pool is open), but a caller can also supply a raw buffer. By convention,
// anything allocated by this is guaranteed not to move (until the arena's
// scope ends), so allocation returns a pointer. (See `alia_growable_buffer`
// for memory that is guaranteed contiguous and can move.)
//
// Also note that this is designed so that all the fast-path operations stay
// inlinable while the slow path (growth and out-of-memory scenarios) is
// controlled by a callback.
//
typedef struct alia_arena_allocator
{
    // base and capacity of the current chunk
    uint8_t* base;
    size_t capacity;
    // offset in the current chunk
    size_t offset;
    // the current chunk, or null if this is bound to a caller's buffer
    alia_memory_chunk* chunk;
    // how to reserve more memory
    alia_grow_callback grow;
} alia_arena_allocator;

// Use a caller-owned buffer as the arena. The caller frees `base`. This arena
// can't grow, so running out of space is a hard failure.
static inline void
alia_arena_bind(alia_arena_allocator* arena, void* base, size_t capacity)
{
    arena->base = (uint8_t*) base;
    arena->capacity = capacity;
    arena->offset = 0;
    arena->chunk = NULL;
    arena->grow = ALIA_BRACED_INIT(alia_grow_callback, NULL, NULL);
}

static inline bool
alia_arena_is_bound(alia_arena_allocator const* arena)
{
    return arena->base != NULL;
}

// Reserve space for `bytes_requested` more bytes at the allocator's position.
// This can move it to another chunk.
void
alia_arena_reserve(alia_arena_allocator* arena, size_t bytes_requested);

// Allocate bytes from the arena, with `ALIA_MIN_ALIGN` alignment.
// The requested size must be a multiple of `ALIA_MIN_ALIGN`.
static inline void*
alia_arena_alloc(alia_arena_allocator* arena, size_t bytes)
{
    ALIA_ASSERT((bytes & (ALIA_MIN_ALIGN - 1)) == 0);

    if (bytes > arena->capacity - arena->offset)
        alia_arena_reserve(arena, bytes);

    void* const ptr = arena->base + arena->offset;
    arena->offset += bytes;
    return ptr;
}

// Allocate bytes from the arena, with custom alignment.
void*
alia_arena_alloc_aligned(
    alia_arena_allocator* arena, size_t bytes, size_t align);

// NAVIGATION

// position in an arena
typedef struct alia_arena_marker
{
    alia_memory_chunk* chunk;
    // offset in `chunk`
    size_t offset;
} alia_arena_marker;

static inline alia_arena_marker
alia_arena_mark(alia_arena_allocator const* arena)
{
    return ALIA_BRACED_INIT(alia_arena_marker, arena->chunk, arena->offset);
}

// Go back (or forward) to `marker`. If the same allocations are made from
// there, they get the same memory, with its contents intact.
static inline void
alia_arena_jump(alia_arena_allocator* arena, alia_arena_marker marker)
{
    if (marker.chunk != arena->chunk)
    {
        arena->chunk = marker.chunk;
        arena->base = marker.chunk->base;
        arena->capacity = marker.chunk->capacity;
    }
    arena->offset = marker.offset;
}

// Go back to the start of the arena. This does not publish usage.
void
alia_arena_reset(alia_arena_allocator* arena);

// Get how much of an arena comes before `marker`, in bytes. This includes
// whatever was left unused at the ends of its chunks.
static inline size_t
alia_arena_marker_position(alia_arena_marker marker)
{
    return (marker.chunk ? marker.chunk->preceding_capacity : 0)
         + marker.offset;
}

ALIA_EXTERN_C_END

#endif
