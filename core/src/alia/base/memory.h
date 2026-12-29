#pragma once

#include <alia/abi/base/memory.h>

#include <stdint.h>

// fixed count of memory pool slots - An app uses about 30 for the kernel, the
// UI, a renderer, a text engine and the pass log. The rest are for its own
// pools and whatever else it uses.
#define ALIA_MEMORY_POOL_SLOT_COUNT 64

#define ALIA_MEMORY_COMMIT_CHUNK (64u * 1024u)
// default cap for pools that can grow
#define ALIA_MEMORY_DEFAULT_GROWABLE_CAP (64u * 1024u * 1024u)
// default cap for `ALIA_MEMORY_ONE_CHUNK` pools without virtual memory, which
// are allocated at full size
#define ALIA_MEMORY_DEFAULT_ONE_CHUNK_CAP (1u * 1024u * 1024u)
#define ALIA_MEMORY_DEFAULT_GENERAL_CAP (64u * 1024u * 1024u)

// size of the first heap block of a pool that can grow - Each one after it is
// at least twice as big (unless that's over the cap).
#define ALIA_MEMORY_FIRST_BLOCK_SIZE (4u * 1024u)

// backing of one pool slot - The memory system is the only owner.
struct alia_memory_pool
{
    // what the pool holds (see `alia_memory_register_pool`)
    char const* name;
    // hard ceiling in bytes
    size_t cap;

    union
    {
        // arena, buffer or stack pool
        struct
        {
            // first (and normally only) chunk - Its base is null until the
            // backing is installed, and again after a heap block is released.
            // (Caller backing is installed by `alia_memory_set_storage`.) With
            // virtual memory, its capacity is what's committed.
            //
            // Only arenas and stacks ever have more chunks. Those are heap
            // blocks, and each one's `alia_memory_chunk` is at the end of its
            // block.
            alia_memory_chunk first;
            // last chunk (or null if there's no backing)
            alia_memory_chunk* last;
            // reserved address range, or the total size of the heap blocks or
            // caller buffer
            size_t reserved;
            // last published cursor
            size_t used;
            // high water of published cursors since the last idle release -
            // This is the trim retain line, and new heap blocks start out big
            // enough for this much.
            size_t retain_peak;
            // high water of published cursors across idle releases
            size_t peak;
            // open cursors - `alia_memory_release_idle` asserts when this is
            // non-zero on a pass-local pool.
            uint8_t open_count;
            // backing type
            uint8_t backing;
        } cursor;

        // general pool
        struct
        {
            // bytes currently outstanding
            size_t outstanding;
            // high water of outstanding bytes
            size_t peak;
        } general;
    };

    // index of this slot in `alia_memory_system::pools`
    uint32_t flags;
    alia_memory_pool_id id;
    uint8_t kind;
    uint8_t registered;
    // cap and caller storage are frozen
    uint8_t frozen;
};

// `alia_memory_system` is the pool table for one kernel instance.
// A slot recovers this object from its ID. `pools` must stay an embedded
// array, and this struct must stay standard layout.
struct alia_memory_system
{
    alia_memory_ops ops;
    alia_memory_exhausted_fn on_exhausted;
    void* exhausted_user;
    // pool slots - An ID is an index into this array.
    alia_memory_pool pools[ALIA_MEMORY_POOL_SLOT_COUNT];
    // number of registered pools
    alia_memory_pool_id pool_count;
    // number of pools that have more than one chunk
    uint8_t chunked_pool_count;
};
