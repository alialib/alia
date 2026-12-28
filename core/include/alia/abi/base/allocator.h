#ifndef ALIA_ABI_BASE_ALLOCATOR_H
#define ALIA_ABI_BASE_ALLOCATOR_H

#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

// interface to a source of memory
//
// Alia doesn't check for failed allocations. If an allocator that's given to
// it can't provide what was asked for, it must not return. (Normally, it
// panics.) The allocators that memory pools provide work this way (see
// `alia_memory_bind_general`). For a source of memory that can fail, see
// `alia_heap_ops`.
typedef struct alia_general_allocator
{
    // Allocate `size` bytes. `alignment` is a power of 2.
    void* (*alloc)(void* user_data, size_t size, size_t alignment);
    // Free `ptr`. `size` and `alignment` are what it was allocated with.
    void (*free)(void* user_data, void* ptr, size_t size, size_t alignment);
    void* user_data;
} alia_general_allocator;

ALIA_EXTERN_C_END

#endif // ALIA_ABI_BASE_ALLOCATOR_H
