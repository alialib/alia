#ifndef ALIA_ABI_BASE_MEMORY_CHUNK_H
#define ALIA_ABI_BASE_MEMORY_CHUNK_H

#include <alia/abi/prelude.h>

#include <stddef.h>
#include <stdint.h>

ALIA_EXTERN_C_BEGIN

// a block of memory in an arena or a stack - There can be several of these.
// They're in the order that they were added.
typedef struct alia_memory_chunk
{
    uint8_t* base;
    size_t capacity;
    // total capacity of the chunks before this one
    size_t preceding_capacity;
    struct alia_memory_chunk* previous;
    struct alia_memory_chunk* next;
} alia_memory_chunk;

// a callback that reserves more memory for an arena allocator or a stack -
// `fn` is called when `bytes_requested` bytes don't fit past `offset` in
// `chunk`. It returns a chunk with enough space for them, or it doesn't return
// at all. It can grow `chunk` in place and return that, in which case the
// bytes go at `offset`. Otherwise, it returns a later chunk, and they go at
// the start of that.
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

ALIA_EXTERN_C_END

#endif
