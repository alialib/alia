#include <alia/abi/base/memory.h>
#include <alia/abi/base/stack.h>
#include <alia/abi/panic.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

#if defined(__SANITIZE_ADDRESS__)
#define HAS_ADDRESS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HAS_ADDRESS_SANITIZER 1
#endif
#endif
#if defined(HAS_ADDRESS_SANITIZER)
#include <sanitizer/asan_interface.h>
#endif

static void*
aligned_alloc_portable(size_t align, size_t size)
{
#if defined(_MSC_VER)
    return _aligned_malloc(size, align);
#else
    size_t rounded = (size + align - 1u) / align * align;
    return aligned_alloc(align, rounded);
#endif
}

static void
aligned_free_portable(void* p)
{
#if defined(_MSC_VER)
    _aligned_free(p);
#else
    free(p);
#endif
}

static alia_memory_system*
make_system(alia_memory_ops ops, void** storage_out)
{
    alia_struct_spec spec = alia_memory_system_object_spec();
    void* storage = aligned_alloc_portable(spec.align, spec.size);
    TEST_ASSERT(storage != NULL);
    *storage_out = storage;
    alia_memory_system* memory = alia_memory_system_init(storage, ops);
    TEST_ASSERT(memory != NULL);
    return memory;
}

static void
test_heap_arena_and_idle_release(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    ops.vm = NULL;

    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);

    alia_memory_pool_id id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_ARENA, ALIA_MEMORY_PASS_LOCAL);
    alia_memory_set_cap(memory, id, 4096);

    alia_arena_allocator arena = alia_memory_open_arena(memory, id);
    TEST_CHECK(arena.base != NULL);
    TEST_CHECK(arena.capacity == 4096);

    (void) alia_arena_alloc(&arena, 128);
    alia_memory_commit_arena(memory, id, &arena);

    alia_memory_pool_stats stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.used == 128);
    TEST_CHECK(stats.peak_used == 128);
    TEST_CHECK(stats.committed == 4096);

    alia_memory_release_idle(memory);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.reserved == 0);
    TEST_CHECK(stats.committed == 0);
    TEST_CHECK(stats.used == 0);
    TEST_CHECK(stats.peak_used == 128);

    arena = alia_memory_open_arena(memory, id);
    TEST_CHECK(arena.base != NULL);
    TEST_CHECK(arena.capacity == 4096);
    alia_memory_commit_arena(memory, id, &arena);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.used == 0);
    TEST_CHECK(stats.peak_used == 128);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

static void
test_publish_keeps_peak(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    ops.vm = NULL;

    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);

    alia_memory_pool_id id
        = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_ARENA, 0);
    alia_memory_set_cap(memory, id, 4096);

    alia_arena_allocator arena = alia_memory_open_arena(memory, id);
    (void) alia_arena_alloc(&arena, 64);
    (void) alia_arena_alloc(&arena, 80);
    (void) alia_arena_alloc(&arena, 96);
    alia_memory_commit_arena(memory, id, &arena);

    alia_memory_pool_stats stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.peak_used == 240);
    TEST_CHECK(stats.used == 240);

    arena = alia_memory_open_arena(memory, id);
    (void) alia_arena_alloc(&arena, 64);
    (void) alia_arena_alloc(&arena, 80);
    alia_memory_commit_arena(memory, id, &arena);

    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.peak_used == 240);
    TEST_CHECK(stats.used == 144);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

// heap that keeps track of its blocks
typedef struct counted_heap
{
    alia_heap_ops system;
    // total size of the blocks that haven't been freed
    size_t live_bytes;
    // size of the last block that was allocated
    size_t last_size;
    // if this isn't 0, bigger blocks can't be allocated
    size_t max_size;
} counted_heap;

static void*
counted_heap_alloc(void* user, size_t size, size_t alignment)
{
    counted_heap* const heap = (counted_heap*) user;
    if (heap->max_size != 0 && size > heap->max_size)
        return NULL;
    heap->live_bytes += size;
    heap->last_size = size;
    return heap->system.alloc(heap->system.user, size, alignment);
}

static void
counted_heap_free(void* user, void* ptr, size_t size, size_t alignment)
{
    counted_heap* const heap = (counted_heap*) user;
    TEST_CHECK(size <= heap->live_bytes);
    heap->live_bytes -= size;
    // Make sure that nothing can still be read from here.
    memset(ptr, 0xcd, size);
    heap->system.free(heap->system.user, ptr, size, alignment);
}

// Get memory ops that use `heap`, without any virtual memory.
static alia_memory_ops
counted_heap_ops(counted_heap* heap)
{
    alia_memory_ops ops = alia_memory_ops_system();
    *heap = (counted_heap) {.system = ops.heap};
    ops.vm = NULL;
    ops.heap = (alia_heap_ops) {
        .user = heap, .alloc = counted_heap_alloc, .free = counted_heap_free};
    return ops;
}

static void
test_buffer_pool_grows(void)
{
    counted_heap heap;
    void* storage = NULL;
    alia_memory_system* memory
        = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_pool_id id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_BUFFER, 0);

    // Write numbers until the pool has had to move several times. Each one is
    // found by its offset.
    enum
    {
        COUNT = 10000
    };
    alia_growable_buffer buffer = alia_memory_open_buffer(memory, id);
    size_t const first_size = heap.live_bytes;
    TEST_CHECK(buffer.capacity == first_size);
    for (uint64_t i = 0; i != COUNT; ++i)
    {
        alia_offset const offset
            = alia_growable_buffer_alloc(&buffer, sizeof(i));
        TEST_CHECK_(offset == i * sizeof(i), "offset %zu", (size_t) offset);
        *(uint64_t*) alia_growable_buffer_ptr(&buffer, offset) = i;
        // Only the current block is kept.
        TEST_CHECK(heap.live_bytes == buffer.capacity);
    }
    TEST_CHECK(buffer.capacity >= COUNT * sizeof(uint64_t));
    TEST_CHECK(buffer.capacity < 2 * COUNT * sizeof(uint64_t));
    TEST_CHECK(buffer.capacity > 4 * first_size);
    int all_there = 1;
    for (uint64_t i = 0; i != COUNT; ++i)
    {
        if (((uint64_t const*) buffer.base)[i] != i)
            all_there = 0;
    }
    TEST_CHECK(all_there);
    alia_memory_commit_buffer(memory, id, &buffer);

    alia_memory_pool_stats const stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.reserved == buffer.capacity);
    TEST_CHECK(stats.committed == buffer.capacity);
    TEST_CHECK(stats.used == COUNT * sizeof(uint64_t));

    // The pool keeps its size, so doing that again doesn't allocate anything.
    size_t const capacity = buffer.capacity;
    uint8_t* const base = buffer.base;
    buffer = alia_memory_open_buffer(memory, id);
    TEST_CHECK(buffer.base == base);
    TEST_CHECK(buffer.capacity == capacity);

    // One allocation can need more than twice the size.
    size_t const big = 5 * capacity;
    alia_offset const offset = alia_growable_buffer_alloc(&buffer, big);
    TEST_CHECK(offset == 0);
    TEST_CHECK(buffer.capacity == 8 * capacity);
    alia_memory_commit_buffer(memory, id, &buffer);

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

enum
{
    NUMBER_COUNT = 10000
};

// Allocate `NUMBER_COUNT` numbers from `arena`, one at a time. If `check` is
// set, return whether they still have the values that they were given the last
// time. Otherwise, give them values.
static bool
visit_numbers(alia_arena_allocator* arena, bool check)
{
    bool all_there = true;
    for (uint64_t i = 0; i != NUMBER_COUNT; ++i)
    {
        uint64_t* const number
            = (uint64_t*) alia_arena_alloc(arena, sizeof(uint64_t));
        if (!check)
            *number = i;
        else if (*number != i)
            all_there = false;
    }
    return all_there;
}

static void
test_arena_pool_adds_chunks(void)
{
    counted_heap heap;
    void* storage = NULL;
    alia_memory_system* memory
        = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_pool_id const id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_ARENA, ALIA_MEMORY_PASS_LOCAL);

    alia_arena_allocator arena = alia_memory_open_arena(memory, id);
    size_t const first_size = heap.live_bytes;
    TEST_CHECK(arena.capacity == first_size);
    uint64_t* const first = (uint64_t*) alia_arena_alloc(&arena, 8);
    *first = 12345;
    visit_numbers(&arena, false);
    TEST_CHECK(arena.chunk->previous != NULL);
    alia_arena_marker const end = alia_arena_mark(&arena);

    // Nothing has moved, and going over the same allocations finds them again.
    TEST_CHECK(*first == 12345);
    alia_arena_reset(&arena);
    TEST_CHECK(alia_arena_alloc(&arena, 8) == first);
    TEST_CHECK(visit_numbers(&arena, true));
    TEST_CHECK(alia_arena_mark(&arena).chunk == end.chunk);
    TEST_CHECK(alia_arena_mark(&arena).offset == end.offset);

    // That's still true after something that doesn't fit in the later chunks
    // is allocated from the start.
    size_t const size_before = heap.live_bytes;
    alia_arena_reset(&arena);
    (void) alia_arena_alloc(&arena, 1024u * 1024u);
    TEST_CHECK(heap.live_bytes >= size_before + 1024u * 1024u);
    alia_arena_reset(&arena);
    (void) alia_arena_alloc(&arena, 8);
    TEST_CHECK(visit_numbers(&arena, true));
    TEST_CHECK(alia_arena_mark(&arena).chunk == end.chunk);

    // There's a marker for the start that doesn't need an open arena.
    alia_arena_jump(&arena, alia_memory_arena_start(memory, id));
    TEST_CHECK(alia_arena_alloc(&arena, 8) == first);
    TEST_CHECK(visit_numbers(&arena, true));

    alia_memory_commit_arena(memory, id, &arena);
    alia_memory_pool_stats const stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.reserved == heap.live_bytes);
    TEST_CHECK(stats.committed < stats.reserved);
    TEST_CHECK(stats.used >= NUMBER_COUNT * sizeof(uint64_t));
    TEST_CHECK(stats.used == alia_arena_marker_position(end));

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

static void
test_consolidation(void)
{
    counted_heap heap;
    void* storage = NULL;
    alia_memory_system* memory
        = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_pool_id const pass_local = alia_memory_register_pool(
        memory, "pass_local", ALIA_MEMORY_POOL_ARENA, ALIA_MEMORY_PASS_LOCAL);
    alia_memory_pool_id const retained = alia_memory_register_pool(
        memory, "retained", ALIA_MEMORY_POOL_ARENA, 0);

    alia_arena_allocator a = alia_memory_open_arena(memory, pass_local);
    alia_arena_allocator b = alia_memory_open_arena(memory, retained);
    visit_numbers(&a, false);
    visit_numbers(&b, false);

    // Pools that are open are left alone.
    size_t const chunked_size = heap.live_bytes;
    alia_memory_consolidate(memory);
    TEST_CHECK(heap.live_bytes == chunked_size);
    alia_arena_reset(&a);
    TEST_CHECK(visit_numbers(&a, true));

    // So are pools that aren't pass-local, even if they're closed.
    alia_memory_commit_arena(memory, pass_local, &a);
    alia_memory_commit_arena(memory, retained, &b);
    size_t const retained_size
        = alia_memory_pool_query(memory, retained).reserved;
    alia_memory_consolidate(memory);
    TEST_CHECK(
        alia_memory_pool_query(memory, retained).reserved == retained_size);
    // The other pool already has its new chunk, which is all that it has.
    alia_memory_pool_stats const stats
        = alia_memory_pool_query(memory, pass_local);
    TEST_CHECK(stats.committed == stats.reserved);
    TEST_CHECK(stats.committed >= NUMBER_COUNT * sizeof(uint64_t));
    TEST_CHECK(heap.last_size == stats.reserved);
    TEST_CHECK(heap.live_bytes == retained_size + stats.reserved);
    b = alia_memory_open_arena(memory, retained);
    TEST_CHECK(visit_numbers(&b, true));
    alia_memory_discard(memory, retained);

    // Those are consolidated when they're cleared.
    alia_memory_clear_pool(memory, retained);
    TEST_CHECK(heap.live_bytes == stats.reserved);
    TEST_CHECK(alia_memory_pool_query(memory, retained).used == 0);

    // After that, everything fits in the first chunk, so there's nothing left
    // to consolidate.
    for (int pass = 0; pass != 2; ++pass)
    {
        a = alia_memory_open_arena(memory, pass_local);
        visit_numbers(&a, false);
        TEST_CHECK(a.chunk->previous == NULL);
        alia_memory_commit_arena(memory, pass_local, &a);
        b = alia_memory_open_arena(memory, retained);
        visit_numbers(&b, false);
        TEST_CHECK(b.chunk->previous == NULL);
        alia_memory_commit_arena(memory, retained, &b);

        size_t const size = heap.live_bytes;
        alia_memory_consolidate(memory);
        alia_memory_clear_pool(memory, retained);
        TEST_CHECK(heap.live_bytes == size);
    }

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

static void
test_one_chunk_arena(void)
{
    counted_heap heap;
    void* storage = NULL;
    alia_memory_system* memory
        = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_pool_id const id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_ARENA, ALIA_MEMORY_ONE_CHUNK);
    alia_memory_set_cap(memory, id, 256u * 1024u);

    // It has everything that it can use from the start.
    alia_arena_allocator arena = alia_memory_open_arena(memory, id);
    TEST_CHECK(arena.capacity == 256u * 1024u);
    visit_numbers(&arena, false);
    TEST_CHECK(arena.chunk->previous == NULL);
    alia_memory_commit_arena(memory, id, &arena);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

static void
test_caller_storage_is_kept(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    ops.vm = NULL;

    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);

    void* buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, 4096);
    TEST_ASSERT(buffer != NULL);

    alia_memory_pool_id id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_ARENA, ALIA_MEMORY_PASS_LOCAL);
    alia_memory_set_storage(memory, id, buffer, 4096);

    alia_arena_allocator arena = alia_memory_open_arena(memory, id);
    TEST_CHECK(arena.base == buffer);
    TEST_CHECK(arena.capacity == 4096);
    alia_memory_commit_arena(memory, id, &arena);

    alia_memory_release_idle(memory);
    arena = alia_memory_open_arena(memory, id);
    TEST_CHECK(arena.base == buffer);
    alia_memory_commit_arena(memory, id, &arena);

    alia_memory_system_destroy(memory);
    aligned_free_portable(buffer);
    aligned_free_portable(storage);
}

static void
test_virtual_commit_follows_use(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    if (!ops.vm)
        return;

    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);

    alia_memory_pool_id id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_ARENA, ALIA_MEMORY_PASS_LOCAL);
    alia_memory_set_cap(memory, id, 1024u * 1024u);

    alia_arena_allocator arena = alia_memory_open_arena(memory, id);
    TEST_CHECK(arena.base != NULL);
    TEST_CHECK(arena.capacity == 0);

    alia_memory_pool_stats stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.reserved == 1024u * 1024u);
    TEST_CHECK(stats.committed == 0);

    (void) alia_arena_alloc(&arena, 128);

    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 64u * 1024u);
    TEST_CHECK(stats.reserved == 1024u * 1024u);
    TEST_CHECK(arena.capacity == 64u * 1024u);

    alia_memory_commit_arena(memory, id, &arena);
    alia_memory_trim(memory, id, ALIA_MEMORY_RETAIN_PEAK);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 64u * 1024u);

    alia_memory_release_idle(memory);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 0);
    TEST_CHECK(stats.reserved == 1024u * 1024u);
    arena = alia_memory_open_arena(memory, id);
    TEST_CHECK(arena.base != NULL);
    TEST_CHECK(arena.capacity == 0);
    alia_memory_commit_arena(memory, id, &arena);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

static void
test_stack_virtual_commit(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    if (!ops.vm)
        return;

    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);

    alia_memory_pool_id id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_STACK, ALIA_MEMORY_PASS_LOCAL);
    alia_memory_set_cap(memory, id, 1024u * 1024u);

    alia_stack stack = alia_memory_open_stack(memory, id);
    alia_memory_pool_stats stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.reserved == 1024u * 1024u);
    TEST_CHECK(stats.committed == 0);

    void* payload = alia_stack_push(&stack, 64, NULL);
    TEST_CHECK(payload != NULL);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 64u * 1024u);

    alia_memory_commit_stack(memory, id, &stack);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.used > 0);
    TEST_CHECK(stats.peak_used == stats.used);

    alia_memory_trim(memory, id, ALIA_MEMORY_RETAIN_PEAK);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 64u * 1024u);

    stack = alia_memory_open_stack(memory, id);
    alia_memory_commit_stack(memory, id, &stack);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.used == 0);
    TEST_CHECK(stats.peak_used > 0);

    alia_memory_trim(memory, id, ALIA_MEMORY_RETAIN_PEAK);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 64u * 1024u);

    size_t const lifetime_peak = stats.peak_used;
    alia_memory_release_idle(memory);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 0);
    TEST_CHECK(stats.used == 0);
    TEST_CHECK(stats.peak_used == lifetime_peak);
    TEST_CHECK(stats.reserved == 1024u * 1024u);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

static void
test_trim_retain(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    if (!ops.vm)
        return;

    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);

    alia_memory_pool_id id
        = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_ARENA, 0);
    alia_memory_set_cap(memory, id, 1024u * 1024u);

    alia_arena_allocator arena = alia_memory_open_arena(memory, id);
    // Just past one commit page; size must still be a multiple of
    // ALIA_MIN_ALIGN for alia_arena_alloc.
    (void) alia_arena_alloc(&arena, ALIA_MIN_ALIGNED_SIZE(64u * 1024u + 1u));
    alia_memory_commit_arena(memory, id, &arena);
    alia_memory_trim(memory, id, ALIA_MEMORY_RETAIN_PEAK);

    alia_memory_pool_stats stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 128u * 1024u);

    arena = alia_memory_open_arena(memory, id);
    (void) alia_arena_alloc(&arena, 128);
    alia_memory_commit_arena(memory, id, &arena);
    alia_memory_trim(memory, id, ALIA_MEMORY_RETAIN_PEAK);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 128u * 1024u);
    TEST_CHECK(stats.used < stats.peak_used);

    alia_memory_trim(memory, id, ALIA_MEMORY_RETAIN_USED);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 64u * 1024u);
    TEST_CHECK(stats.peak_used > stats.committed);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

static jmp_buf exhausted_jump;
static int exhausted_count;

// Count the exhaustion and jump out, since the handler must not return.
static void
catch_exhausted(void* user, alia_memory_pool_id pool, size_t needed)
{
    (void) user;
    (void) pool;
    (void) needed;
    ++exhausted_count;
    longjmp(exhausted_jump, 1);
}

static void
test_arena_near_cap(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    if (!ops.vm)
        return;

    // These are static so that the jump can't leave them indeterminate.
    static void* storage;
    static alia_memory_system* memory;
    static alia_memory_pool_id id;
    static alia_arena_allocator arena;
    memory = make_system(ops, &storage);
    alia_memory_set_exhausted_handler(memory, catch_exhausted, NULL);

    id = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_ARENA, 0);
    alia_memory_set_cap(memory, id, 192u * 1024u);

    // This commits 128K, which leaves the cap 64K away.
    arena = alia_memory_open_arena(memory, id);
    (void) alia_arena_alloc(&arena, 64u * 1024u);
    TEST_CHECK(arena.capacity == 128u * 1024u);

    // Growing to the cap still leaves too little, so the pool is exhausted
    // and nothing changes.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&arena, 200u * 1024u);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(arena.offset == 64u * 1024u);
    TEST_CHECK(arena.capacity == 128u * 1024u);

    // An allocation that fits exactly up to the cap succeeds.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&arena, 128u * 1024u);
    TEST_CHECK(exhausted_count == 0);
    TEST_CHECK(arena.offset == 192u * 1024u);
    TEST_CHECK(arena.capacity == 192u * 1024u);
    alia_memory_commit_arena(memory, id, &arena);
    alia_memory_unregister_pool(memory, id);

    // The same holds for aligned allocations, where the padding counts
    // toward what's needed. (The cap is a multiple of ALIA_MAX_ALIGN, so
    // padding alone can't push an allocation over it.)
    id = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_ARENA, 0);
    alia_memory_set_cap(memory, id, 192u * 1024u);
    arena = alia_memory_open_arena(memory, id);
    (void) alia_arena_alloc(&arena, ALIA_MIN_ALIGN);
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
    {
        (void) alia_arena_alloc_aligned(&arena, 192u * 1024u, ALIA_MAX_ALIGN);
    }
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(arena.offset == ALIA_MIN_ALIGN);
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
    {
        void* const ptr = alia_arena_alloc_aligned(
            &arena, 192u * 1024u - ALIA_MAX_ALIGN, ALIA_MAX_ALIGN);
        TEST_CHECK(ptr == arena.base + ALIA_MAX_ALIGN);
    }
    TEST_CHECK(exhausted_count == 0);
    TEST_CHECK(arena.offset == 192u * 1024u);
    TEST_CHECK(arena.capacity == 192u * 1024u);
    alia_memory_commit_arena(memory, id, &arena);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

static void
test_buffer_pool_near_cap(void)
{
    // These are static so that the jump can't leave them indeterminate.
    static counted_heap heap;
    static void* storage;
    static alia_memory_system* memory;
    static alia_memory_pool_id id;
    static alia_growable_buffer buffer;
    memory = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_set_exhausted_handler(memory, catch_exhausted, NULL);

    id = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_BUFFER, 0);
    alia_memory_set_cap(memory, id, 24u * 1024u);
    buffer = alia_memory_open_buffer(memory, id);
    (void) alia_growable_buffer_alloc(&buffer, 10u * 1024u);
    TEST_CHECK(buffer.capacity == 16u * 1024u);

    // Asking for more than the cap exhausts the pool and changes nothing.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_growable_buffer_alloc(&buffer, 15u * 1024u);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(buffer.size == 10u * 1024u);
    TEST_CHECK(buffer.capacity == 16u * 1024u);

    // The same goes for when the heap has nothing left.
    heap.max_size = 16u * 1024u;
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_growable_buffer_alloc(&buffer, 14u * 1024u);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(buffer.size == 10u * 1024u);
    TEST_CHECK(buffer.capacity == 16u * 1024u);
    heap.max_size = 0;

    // An allocation that fits exactly up to the cap succeeds.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_growable_buffer_alloc(&buffer, 14u * 1024u);
    TEST_CHECK(exhausted_count == 0);
    TEST_CHECK(buffer.size == 24u * 1024u);
    TEST_CHECK(buffer.capacity == 24u * 1024u);
    alia_memory_commit_buffer(memory, id, &buffer);

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

static void
test_chunked_arena_near_cap(void)
{
    // These are static so that the jump can't leave them indeterminate.
    static counted_heap heap;
    static void* storage;
    static alia_memory_system* memory;
    static alia_memory_pool_id id;
    static alia_arena_allocator arena;
    memory = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_set_exhausted_handler(memory, catch_exhausted, NULL);

    id = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_ARENA, 0);
    alia_memory_set_cap(memory, id, 24u * 1024u);
    arena = alia_memory_open_arena(memory, id);
    (void) alia_arena_alloc(&arena, 4u * 1024u);
    (void) alia_arena_alloc(&arena, 4u * 1024u);
    TEST_CHECK(heap.live_bytes == 12u * 1024u);

    // All of the chunks together can't be bigger than the cap. Asking for more
    // exhausts the pool and changes nothing.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&arena, 12u * 1024u);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(arena.offset == 4u * 1024u);
    TEST_CHECK(heap.live_bytes == 12u * 1024u);

    // There's still room for something smaller.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&arena, 11u * 1024u);
    TEST_CHECK(exhausted_count == 0);
    TEST_CHECK(heap.live_bytes == 24u * 1024u);
    alia_memory_commit_arena(memory, id, &arena);

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

static void
test_buffer_pool_with_fixed_storage(void)
{
    // Virtual memory grows in place, and caller storage doesn't grow at all.
    alia_memory_ops ops = alia_memory_ops_system();
    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);
    if (ops.vm)
    {
        alia_memory_pool_id const id = alia_memory_register_pool(
            memory, "test", ALIA_MEMORY_POOL_BUFFER, 0);
        alia_growable_buffer buffer = alia_memory_open_buffer(memory, id);
        uint8_t* const base = buffer.base;
        (void) alia_growable_buffer_alloc(&buffer, 1024u * 1024u);
        TEST_CHECK(buffer.base == base);
        alia_memory_commit_buffer(memory, id, &buffer);
    }
    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);

    // These are static so that the jump can't leave them indeterminate.
    static void* static_storage;
    static alia_memory_system* static_memory;
    static alia_growable_buffer buffer;
    static void* bytes;
    static_memory = make_system(ops, &static_storage);
    alia_memory_set_exhausted_handler(static_memory, catch_exhausted, NULL);
    bytes = aligned_alloc_portable(ALIA_MAX_ALIGN, 4096);
    TEST_ASSERT(bytes != NULL);
    alia_memory_pool_id const id = alia_memory_register_pool(
        static_memory, "test", ALIA_MEMORY_POOL_BUFFER, 0);
    alia_memory_set_storage(static_memory, id, bytes, 4096);
    buffer = alia_memory_open_buffer(static_memory, id);
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_growable_buffer_alloc(&buffer, 8192);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(buffer.base == bytes);
    alia_memory_commit_buffer(static_memory, id, &buffer);
    alia_memory_system_destroy(static_memory);
    aligned_free_portable(bytes);
    aligned_free_portable(static_storage);
}

static void
test_stack_near_cap(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    if (!ops.vm)
        return;

    // These are static so that the jump can't leave them indeterminate.
    static void* storage;
    static alia_memory_system* memory;
    static alia_memory_pool_id id;
    static alia_stack stack;
    memory = make_system(ops, &storage);
    alia_memory_set_exhausted_handler(memory, catch_exhausted, NULL);

    id = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_STACK, 0);
    alia_memory_set_cap(memory, id, 192u * 1024u);

    // Four 48K entries fill the pool exactly.
    uint16_t const payload_size
        = (uint16_t) (48u * 1024u
                      - ALIA_MIN_ALIGNED_SIZE(
                          sizeof(alia_stack_entry_header)));
    stack = alia_memory_open_stack(memory, id);
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
    {
        for (int i = 0; i < 4; ++i)
            (void) alia_stack_push(&stack, payload_size, NULL);
    }
    TEST_CHECK(exhausted_count == 0);
    TEST_CHECK(stack.top == 192u * 1024u);
    TEST_CHECK(stack.capacity == 192u * 1024u);

    // Anything more exhausts the pool and leaves the stack as it was.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_stack_push(&stack, ALIA_MIN_ALIGN, NULL);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(stack.top == 192u * 1024u);
    alia_memory_commit_stack(memory, id, &stack);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

// entry that's found again when it's popped
typedef struct test_entry
{
    void* payload;
    uint16_t size;
} test_entry;

// Push entries of various sizes and alignments, filling each one with a byte
// that depends on its index.
static void
push_entries(alia_stack* stack, test_entry* entries, int count)
{
    for (int i = 0; i != count; ++i)
    {
        uint16_t const size = (uint16_t) (8 * (1 + i % 40));
        uint16_t const align = (uint16_t) (8u << (i % 6));
        void* const payload
            = i % 3 == 0 ? alia_stack_push(stack, size, NULL)
                         : alia_stack_push_aligned(stack, size, align, NULL);
        if (i % 3 != 0)
            TEST_CHECK(((uintptr_t) payload & (align - 1u)) == 0);
        memset(payload, i % 251, size);
        entries[i] = (test_entry) {.payload = payload, .size = size};
    }
}

// Pop what `push_entries` pushed, and check that it's all still there.
static void
pop_entries(alia_stack* stack, test_entry const* entries, int count)
{
    for (int i = count - 1; i >= 0; --i)
    {
        TEST_ASSERT(alia_stack_peek_header(stack) != NULL);
        TEST_CHECK(
            alia_stack_peek_header(stack)->payload_size == entries[i].size);
        uint8_t const* const payload
            = (uint8_t const*) alia_stack_peek_payload(stack);
        TEST_CHECK(payload == entries[i].payload);
        bool intact = true;
        for (uint16_t j = 0; j != entries[i].size; ++j)
        {
            if (payload[j] != i % 251)
                intact = false;
        }
        TEST_CHECK_(intact, "entry %i", i);
        alia_stack_pop(stack);
    }
}

static void
test_stack_pool_adds_chunks(void)
{
    counted_heap heap;
    void* storage = NULL;
    alia_memory_system* memory
        = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_pool_id const id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_STACK, ALIA_MEMORY_PASS_LOCAL);

    enum
    {
        COUNT = 400
    };
    static test_entry entries[COUNT];

    alia_stack stack = alia_memory_open_stack(memory, id);
    alia_memory_chunk* const first_chunk = stack.chunk;
    push_entries(&stack, entries, COUNT);
    TEST_CHECK(stack.chunk != first_chunk);
    TEST_CHECK(stack.chunk->previous != first_chunk);
    size_t const peak = alia_stack_position(&stack);
    TEST_CHECK(alia_stack_peak(&stack) == peak);

    // Popping goes back through the chunks but keeps them, so doing it again
    // doesn't allocate anything.
    size_t const size = heap.live_bytes;
    for (int i = 0; i != 2; ++i)
    {
        pop_entries(&stack, entries, COUNT);
        TEST_CHECK(alia_stack_peek_header(&stack) == NULL);
        TEST_CHECK(stack.chunk == first_chunk);
        TEST_CHECK(alia_stack_position(&stack) == 0);
        TEST_CHECK(alia_stack_peak(&stack) == peak);
        push_entries(&stack, entries, COUNT);
        TEST_CHECK(heap.live_bytes == size);
    }

    // Resetting goes back to the first chunk too.
    alia_stack_reset(&stack);
    TEST_CHECK(stack.chunk == first_chunk);
    TEST_CHECK(alia_stack_peek_header(&stack) == NULL);
    TEST_CHECK(alia_stack_peak(&stack) == peak);

    alia_memory_commit_stack(memory, id, &stack);
    TEST_CHECK(alia_memory_pool_query(memory, id).used == 0);
    TEST_CHECK(alia_memory_pool_query(memory, id).peak_used == peak);

    // After consolidation, it all fits in one chunk.
    alia_memory_consolidate(memory);
    TEST_CHECK(heap.live_bytes == alia_memory_pool_query(memory, id).reserved);
    stack = alia_memory_open_stack(memory, id);
    push_entries(&stack, entries, COUNT);
    TEST_CHECK(stack.chunk == first_chunk);
    pop_entries(&stack, entries, COUNT);
    alia_memory_commit_stack(memory, id, &stack);

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

static void
test_stack_skips_small_chunks(void)
{
    counted_heap heap;
    void* storage = NULL;
    alia_memory_system* memory
        = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_pool_id const id
        = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_STACK, 0);

    // This doesn't fit in the first chunk, even though that's empty.
    alia_stack stack = alia_memory_open_stack(memory, id);
    alia_memory_chunk* const first = stack.chunk;
    (void) alia_stack_push(&stack, 4096, NULL);
    alia_memory_chunk* const second = stack.chunk;
    TEST_CHECK(second == first->next);
    alia_stack_pop(&stack);
    TEST_CHECK(stack.chunk == first);
    TEST_CHECK(alia_stack_peek_header(&stack) == NULL);

    // This doesn't fit in the second one either. Popping it goes back to
    // where the stack was, rather than to the chunk that it skipped.
    void* const small = alia_stack_push(&stack, 64, NULL);
    (void) alia_stack_push(&stack, 32768, NULL);
    TEST_CHECK(stack.chunk == second->next);
    size_t const peak = alia_stack_position(&stack);
    alia_stack_pop(&stack);
    TEST_CHECK(stack.chunk == first);
    TEST_CHECK(alia_stack_peek_payload(&stack) == small);

    // The peak is still the highest position, even though the second chunk is
    // used more now.
    (void) alia_stack_push(&stack, 4096, NULL);
    TEST_CHECK(stack.chunk == second);
    TEST_CHECK(alia_stack_position(&stack) < peak);
    TEST_CHECK(alia_stack_peak(&stack) == peak);

    // Committing a stack that isn't empty publishes its position.
    size_t const position = alia_stack_position(&stack);
    alia_memory_commit_stack(memory, id, &stack);
    TEST_CHECK(alia_memory_pool_query(memory, id).used == position);
    TEST_CHECK(alia_memory_pool_query(memory, id).peak_used == peak);

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

static void
test_stack_leaves_room_for_link(void)
{
    counted_heap heap;
    void* storage = NULL;
    alia_memory_system* memory
        = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_pool_id const id
        = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_STACK, 0);

    alia_stack stack = alia_memory_open_stack(memory, id);
    (void) alia_stack_push(&stack, 4096, NULL);
    alia_memory_chunk* const second = stack.chunk;
    alia_stack_pop(&stack);

    // This would fit in the second chunk if that didn't have to start with the
    // link to where the stack was.
    size_t const header_size
        = ALIA_MIN_ALIGNED_SIZE(sizeof(alia_stack_entry_header));
    (void) alia_stack_push(
        &stack,
        (uint16_t) (second->capacity - header_size - ALIA_MIN_ALIGN),
        NULL);
    TEST_CHECK(stack.chunk == second->next);
    TEST_CHECK(stack.top <= stack.capacity);
    alia_stack_pop(&stack);
    TEST_CHECK(alia_stack_position(&stack) == 0);
    alia_memory_commit_stack(memory, id, &stack);

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

static void
test_chunked_stack_near_cap(void)
{
    // These are static so that the jump can't leave them indeterminate.
    static counted_heap heap;
    static void* storage;
    static alia_memory_system* memory;
    static alia_memory_pool_id id;
    static alia_stack stack;
    static void* payload;
    memory = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_set_exhausted_handler(memory, catch_exhausted, NULL);

    id = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_STACK, 0);
    alia_memory_set_cap(memory, id, 12u * 1024u);
    stack = alia_memory_open_stack(memory, id);
    payload = alia_stack_push(&stack, 2048, NULL);

    // Asking for more than the cap allows exhausts the pool and leaves the
    // stack as it was.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_stack_push(&stack, 8u * 1024u, NULL);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(alia_stack_peek_payload(&stack) == payload);

    // Something smaller still works.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_stack_push(&stack, 7u * 1024u, NULL);
    TEST_CHECK(exhausted_count == 0);
    TEST_CHECK(heap.live_bytes == 12u * 1024u);
    alia_stack_pop(&stack);
    TEST_CHECK(alia_stack_peek_payload(&stack) == payload);
    alia_memory_commit_stack(memory, id, &stack);

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

#if defined(HAS_ADDRESS_SANITIZER)

// Check that sanitizers would catch uses of the memory in a pass-local pool
// while the pool is closed, but not while it's open or after it's released. If
// `buffer` isn't NULL, it's used as the pool's storage.
static void
check_pass_local_poisoning(alia_memory_ops ops, void* buffer, size_t size)
{
    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);

    alia_memory_pool_id const pass_local = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_ARENA, ALIA_MEMORY_PASS_LOCAL);
    if (buffer)
        alia_memory_set_storage(memory, pass_local, buffer, size);
    else
        alia_memory_set_cap(memory, pass_local, size);
    alia_memory_pool_id const retained
        = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_ARENA, 0);
    alia_memory_set_cap(memory, retained, size);

    for (int pass = 0; pass != 2; ++pass)
    {
        alia_arena_allocator arena
            = alia_memory_open_arena(memory, pass_local);
        char* const data = (char*) alia_arena_alloc(&arena, 128);
        TEST_CHECK(!__asan_region_is_poisoned(data, 128));
        memset(data, 1, 128);
        // Without virtual memory, this is in another chunk.
        char* const more = (char*) alia_arena_alloc(&arena, 4096);
        TEST_CHECK(!__asan_region_is_poisoned(more, 4096));
        memset(more, 1, 4096);

        // The memory is still in use while any cursor is open.
        alia_memory_open_arena(memory, pass_local);
        alia_memory_discard(memory, pass_local);
        TEST_CHECK(!__asan_region_is_poisoned(data, 128));

        alia_memory_commit_arena(memory, pass_local, &arena);
        TEST_CHECK(__asan_address_is_poisoned(data));
        TEST_CHECK(__asan_address_is_poisoned(data + 127));
        TEST_CHECK(__asan_address_is_poisoned(more));
        TEST_CHECK(__asan_address_is_poisoned(more + 4095));
    }

    // Contents of other pools can still be read after they're closed.
    alia_arena_allocator arena = alia_memory_open_arena(memory, retained);
    char* const data = (char*) alia_arena_alloc(&arena, 128);
    alia_memory_commit_arena(memory, retained, &arena);
    TEST_CHECK(!__asan_region_is_poisoned(data, 128));

    alia_memory_system_destroy(memory);
    // The caller gets its storage back in a usable state.
    if (buffer)
        TEST_CHECK(!__asan_region_is_poisoned(buffer, size));
    aligned_free_portable(storage);
}

static void
test_pass_local_poisoning(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    check_pass_local_poisoning(ops, NULL, 65536);
    ops.vm = NULL;
    check_pass_local_poisoning(ops, NULL, 65536);
    void* const buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, 65536);
    TEST_ASSERT(buffer != NULL);
    check_pass_local_poisoning(ops, buffer, 65536);
    aligned_free_portable(buffer);
}

#endif

static jmp_buf pool_panic_jump;
static char pool_panic_message[256];

// Keep the message of the panic and jump out.
static void
catch_pool_panic(void* user, alia_panic_info const* info)
{
    (void) user;
    TEST_CHECK(info->reason == ALIA_PANIC_OUT_OF_MEMORY);
    strncpy(pool_panic_message, info->msg, sizeof(pool_panic_message) - 1);
    longjmp(pool_panic_jump, 1);
}

static void*
fail_to_alloc(void* user, size_t size, size_t alignment)
{
    (void) user;
    (void) size;
    (void) alignment;
    return NULL;
}

static void
test_exhaustion_names_the_pool(void)
{
    // These are static so that the jump can't leave them indeterminate.
    static void* storage;
    static alia_memory_system* memory;
    static alia_memory_pool_id id;
    alia_memory_ops ops = alia_memory_ops_system();
    ops.heap.alloc = fail_to_alloc;
    memory = make_system(ops, &storage);
    id = alia_memory_register_pool(
        memory, "some/pool", ALIA_MEMORY_POOL_GENERAL, 0);
    TEST_CHECK(
        strcmp(alia_memory_pool_query(memory, id).name, "some/pool") == 0);

    // If the heap can't provide what's asked of it, the pool's allocator
    // doesn't return null (or anything else).
    alia_set_panic_handler(catch_pool_panic, NULL);
    pool_panic_message[0] = '\0';
    if (setjmp(pool_panic_jump) == 0)
    {
        alia_general_allocator const allocator
            = alia_memory_bind_general(memory, id);
        (void) allocator.alloc(allocator.user_data, 100, ALIA_MIN_ALIGN);
        TEST_CHECK(!"The allocation returned.");
    }
    alia_set_panic_handler(NULL, NULL);
    TEST_CHECK(strstr(pool_panic_message, "some/pool") != NULL);

    alia_memory_unregister_pool(memory, id);
    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

void
memory_tests(void)
{
    test_heap_arena_and_idle_release();
    test_publish_keeps_peak();
    test_buffer_pool_grows();
    test_arena_pool_adds_chunks();
    test_consolidation();
    test_one_chunk_arena();
    test_caller_storage_is_kept();
    test_virtual_commit_follows_use();
    test_stack_virtual_commit();
    test_trim_retain();
    test_arena_near_cap();
    test_buffer_pool_near_cap();
    test_chunked_arena_near_cap();
    test_buffer_pool_with_fixed_storage();
    test_stack_near_cap();
    test_stack_pool_adds_chunks();
    test_stack_skips_small_chunks();
    test_stack_leaves_room_for_link();
    test_chunked_stack_near_cap();
    test_exhaustion_names_the_pool();
#if defined(HAS_ADDRESS_SANITIZER)
    test_pass_local_poisoning();
#endif
}
