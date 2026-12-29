#ifndef ALIA_ABI_BASE_STACK_H
#define ALIA_ABI_BASE_STACK_H

#include <alia/abi/base/memory_chunk.h>
#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_stack_vtable alia_stack_vtable;

// `alia_stack` manages allocations in a stack-like manner. (i.e., It holds
// entries that are popped in the opposite order that they were pushed.) The
// entries that it allocates don't move, so callers can hold pointers to them.
// Like an arena allocator, a stack doesn't own its memory and is typically
// backed by a pool in the memory system, so it is only valid as long as that
// pool is open. (And also like an arena allocator, it can be bound to a raw
// buffer when needed.)
//
// Without virtual memory, a stack that outgrows its memory continues in
// another chunk, just like an arena does. When that chunk is empty again, the
// stack goes back to where it was.
//
typedef struct alia_stack
{
    // base and capacity of the current chunk
    uint8_t* base;
    size_t capacity;
    // offset of the write cursor in the current chunk (always aligned to
    // ALIA_MIN_ALIGN)
    size_t top;
    // size of the top entry in bytes (0 if the stack is empty)
    uint16_t top_entry_size;
    // highest that `top` has been since the stack switched to this chunk
    size_t chunk_peak;
    // highest position that the stack reached before that - Like the position
    // of an arena marker, this includes the chunks that come before it.
    size_t previous_peak;
    // the current chunk, or null if this is bound to a caller's buffer
    alia_memory_chunk* chunk;
    // how to reserve more memory
    alia_grow_callback grow;
} alia_stack;

// Bind `s` to a caller-owned buffer. `buffer` must be aligned to
// ALIA_MAX_ALIGN. The caller frees `buffer`. This stack can't grow, so running
// out of space is a hard failure.
static inline void
alia_stack_bind(alia_stack* s, void* buffer, size_t capacity)
{
    ALIA_ASSERT(s);
    ALIA_ASSERT(buffer);
    ALIA_ASSERT(
        ((uintptr_t) buffer & (uintptr_t) (ALIA_MAX_ALIGN - 1u)) == 0u);

    s->base = (uint8_t*) buffer;
    s->capacity = capacity;
    s->top = 0;
    s->top_entry_size = 0;
    s->chunk_peak = 0;
    s->previous_peak = 0;
    s->chunk = NULL;
    s->grow = ALIA_BRACED_INIT(alia_grow_callback, NULL, NULL);
}

// Reset the stack to empty. This doesn't affect its peak.
ALIA_API void
alia_stack_reset(alia_stack* s);

// Get the offset of the top of the stack from its start, in bytes. This
// includes whatever was left unused at the ends of its chunks.
static inline size_t
alia_stack_position(alia_stack const* s)
{
    return (s->chunk ? s->chunk->preceding_capacity : 0) + s->top;
}

// Get the highest that `alia_stack_position` has been.
static inline size_t
alia_stack_peak(alia_stack const* s)
{
    size_t const current
        = (s->chunk ? s->chunk->preceding_capacity : 0) + s->chunk_peak;
    return current > s->previous_peak ? current : s->previous_peak;
}

// PUSH/PEEK/POP

// `ALIA_STACK_MAX_ENTRY_SIZE` is the largest possible size for an entry in the
// stack (including overhead).
// An entry must:
// - fit in uint16_t
// - be a multiple of ALIA_MIN_ALIGN
#define ALIA_STACK_MAX_ENTRY_SIZE                                             \
    ((uint16_t) (0xFFFFu & ~(ALIA_MIN_ALIGN - 1u)))

// Push an entry with ALIA_MIN_ALIGN alignment and return a pointer to the
// payload bytes. The payload_size must be a multiple of ALIA_MIN_ALIGN.
ALIA_API void*
alia_stack_push(
    alia_stack* s, uint16_t payload_size, alia_stack_vtable const* vt);

// Push an entry with a specific alignment and return a pointer to the payload
// bytes.
ALIA_API void*
alia_stack_push_aligned(
    alia_stack* s,
    uint16_t payload_size,
    uint16_t payload_align,
    alia_stack_vtable const* vt);

typedef struct alia_stack_entry_header
{
    // size of the previous entry (0 if this is the first entry in its chunk)
    uint16_t prev_entry_size;

    // offset (in bytes) from the start of this entry to the payload
    uint16_t payload_offset;

    // payload size (in bytes) - primarily for tools/introspection
    uint16_t payload_size;

    // reserved for future use (flags, debug cookie, etc.)
    uint16_t reserved;

    // nullable (for introspection/debugging/future use)
    alia_stack_vtable const* vtable;
} alia_stack_entry_header;

// Peek at the header of the top entry.
ALIA_API alia_stack_entry_header const*
alia_stack_peek_header(alia_stack const* s);

// Peek at the payload of the top entry.
ALIA_API void*
alia_stack_peek_payload(alia_stack const* s);

// Pop the top entry. (Its memory is left alone until the next push.)
ALIA_API void
alia_stack_pop(alia_stack* s);

// Go back to where the stack was before it switched to the current chunk. If
// this is the first chunk, do nothing. (Popping an entry does this when
// there's nothing below it in its chunk, so it's only for code that does its
// own popping.)
ALIA_API void
alia_stack_leave_empty_chunk(alia_stack* s);

// INTROSPECTION

struct alia_stack_vtable
{
    char const* name; // e.g. "transform", "clip", "style"
    // Called by debug tools to print/inspect one entry. May be NULL.
    void (*describe)(void const* payload, uint16_t payload_size, void* out);
};

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_BASE_STACK_H */
