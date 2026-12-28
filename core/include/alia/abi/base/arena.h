#ifndef ALIA_ABI_BASE_ARENA_H
#define ALIA_ABI_BASE_ARENA_H

#include <alia/abi/prelude.h>

#include <stddef.h>
#include <stdint.h>

ALIA_EXTERN_C_BEGIN

// in-place grow callback for an arena or a stack - `fn` returns the new
// capacity and must not move `base`, since code holds pointers to what's been
// allocated. `bytes_requested` is the number of bytes needed beyond
// `existing_capacity`, so `fn` must return at least `existing_capacity +
// bytes_requested` or not return at all. A null `fn` makes an overflow a hard
// failure.
typedef struct alia_grow_callback
{
    size_t (*fn)(
        void* user_data,
        void* base,
        size_t existing_capacity,
        size_t bytes_requested);
    void* user_data;
} alia_grow_callback;

static inline alia_grow_callback
alia_grow_callback_none(void)
{
    return ALIA_BRACED_INIT(alia_grow_callback, NULL, NULL);
}

// `alia_arena` allocates memory that's all freed at once. It doesn't own any
// of it. It's a view of memory that belongs to a pool (or to whoever bound
// it), and it's only good while that pool is open. What it allocates never
// moves, so it gives out pointers. (See `alia_growable_buffer` for memory that
// can move.)
typedef struct alia_arena
{
    uint8_t* base;
    size_t capacity;
    size_t offset;
    alia_grow_callback grow;
} alia_arena;

// Bind a caller-owned buffer. The caller frees `base`.
static inline void
alia_arena_bind(
    alia_arena* arena, void* base, size_t capacity, alia_grow_callback grow)
{
    arena->base = (uint8_t*) base;
    arena->capacity = capacity;
    arena->offset = 0;
    arena->grow = grow;
}

static inline bool
alia_arena_is_bound(alia_arena const* arena)
{
    return arena->base != NULL;
}

// Grow `arena` so that `bytes_requested` bytes fit past its offset. If this
// returns, the arena has enough capacity for the request.
void
alia_arena_handle_out_of_memory(alia_arena* arena, size_t bytes_requested);

// Allocate bytes from the arena, with `ALIA_MIN_ALIGN` alignment.
// The requested size must be a multiple of `ALIA_MIN_ALIGN`.
static inline void*
alia_arena_alloc(alia_arena* arena, size_t bytes)
{
    ALIA_ASSERT((bytes & (ALIA_MIN_ALIGN - 1)) == 0);

    if (bytes > arena->capacity - arena->offset)
        alia_arena_handle_out_of_memory(arena, bytes);

    void* const ptr = arena->base + arena->offset;
    arena->offset += bytes;
    return ptr;
}

// Allocate bytes from the arena, with custom alignment.
void*
alia_arena_alloc_aligned(alia_arena* arena, size_t bytes, size_t align);

// NAVIGATION

// position in an arena
typedef struct alia_arena_marker
{
    size_t offset;
} alia_arena_marker;

static inline alia_arena_marker
alia_arena_mark(alia_arena const* arena)
{
    return ALIA_BRACED_INIT(alia_arena_marker, arena->offset);
}

// Go back (or forward) to `marker`. If the same allocations are made from
// there, they get the same memory, with its contents intact.
static inline void
alia_arena_jump(alia_arena* arena, alia_arena_marker marker)
{
    arena->offset = marker.offset;
}

// Go back to the start of the arena. This does not publish usage.
static inline void
alia_arena_reset(alia_arena* arena)
{
    arena->offset = 0;
}

ALIA_EXTERN_C_END

#endif
