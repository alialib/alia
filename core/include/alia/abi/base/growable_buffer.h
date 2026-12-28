#ifndef ALIA_ABI_BASE_GROWABLE_BUFFER_H
#define ALIA_ABI_BASE_GROWABLE_BUFFER_H

#include <alia/abi/prelude.h>

#include <stddef.h>
#include <stdint.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_growable_buffer alia_growable_buffer;

// callback that makes room in a growable buffer - `fn` must make room for
// `bytes_requested` bytes past `buffer->size` or not return at all. It can
// raise the capacity, or it can move the contents to a bigger block and change
// `base` too. It can't change the size. A null `fn` makes an overflow a hard
// failure.
typedef struct alia_growable_buffer_callback
{
    void (*fn)(
        void* user_data, alia_growable_buffer* buffer, size_t bytes_requested);
    void* user_data;
} alia_growable_buffer_callback;

// `alia_growable_buffer` is a single block of memory that data is appended to.
// The block can move when it grows, so anything in it that's needed for longer
// than the next allocation has to be kept as an offset, and the contents can't
// include pointers to each other. (See `alia_arena` for memory that doesn't
// move.) Like an arena, this doesn't own the memory. It's a view of a pool
// that is only good while the pool is open.
struct alia_growable_buffer
{
    uint8_t* base;
    size_t capacity;
    // number of bytes that have been allocated
    size_t size;
    alia_growable_buffer_callback grow;
};

// offset from the base of a growable buffer
typedef size_t alia_offset;

// Get a pointer to what's at `offset`. This is only good until the next
// allocation.
static inline void*
alia_growable_buffer_ptr(
    alia_growable_buffer const* buffer, alia_offset offset)
{
    return buffer->base + offset;
}

// Grow `buffer` so that `bytes_requested` bytes fit past its size. If this
// returns, the buffer has enough capacity for the request.
void
alia_growable_buffer_handle_out_of_memory(
    alia_growable_buffer* buffer, size_t bytes_requested);

// Append bytes to the buffer and return their offset. (They have
// `ALIA_MIN_ALIGN` alignment.) The requested size must be a multiple of
// `ALIA_MIN_ALIGN`.
static inline alia_offset
alia_growable_buffer_alloc(alia_growable_buffer* buffer, size_t bytes)
{
    ALIA_ASSERT((bytes & (ALIA_MIN_ALIGN - 1)) == 0);

    if (bytes > buffer->capacity - buffer->size)
        alia_growable_buffer_handle_out_of_memory(buffer, bytes);

    alia_offset const offset = buffer->size;
    buffer->size += bytes;
    return offset;
}

ALIA_EXTERN_C_END

#endif
