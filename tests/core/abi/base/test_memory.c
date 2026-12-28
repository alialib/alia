#include <alia/abi/base/memory.h>
#include <alia/abi/base/stack.h>
#include <alia/abi/panic.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <setjmp.h>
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
test_heap_bump_and_idle_release(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    ops.vm = NULL;

    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);

    alia_memory_pool_id id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_BUMP, ALIA_MEMORY_RELEASE_ON_IDLE);
    alia_memory_set_cap(memory, id, 4096);

    alia_bump_allocator bump = alia_memory_open_bump(memory, id);
    TEST_CHECK(bump.base != NULL);
    TEST_CHECK(bump.capacity == 4096);

    (void) alia_arena_alloc(&bump, 128);
    alia_memory_commit_bump(memory, id, &bump);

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

    bump = alia_memory_open_bump(memory, id);
    TEST_CHECK(bump.base != NULL);
    TEST_CHECK(bump.capacity == 4096);
    alia_memory_commit_bump(memory, id, &bump);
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
        = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_BUMP, 0);
    alia_memory_set_cap(memory, id, 4096);

    alia_bump_allocator bump = alia_memory_open_bump(memory, id);
    (void) alia_arena_alloc(&bump, 64);
    (void) alia_arena_alloc(&bump, 80);
    (void) alia_arena_alloc(&bump, 96);
    alia_memory_commit_bump(memory, id, &bump);

    alia_memory_pool_stats stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.peak_used == 240);
    TEST_CHECK(stats.used == 240);

    bump = alia_memory_open_bump(memory, id);
    (void) alia_arena_alloc(&bump, 64);
    (void) alia_arena_alloc(&bump, 80);
    alia_memory_commit_bump(memory, id, &bump);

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
test_movable_pool_grows(void)
{
    counted_heap heap;
    void* storage = NULL;
    alia_memory_system* memory
        = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_pool_id id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_BUMP, ALIA_MEMORY_MOVABLE);

    // Write numbers until the pool has had to move several times. Each one is
    // found by its offset.
    enum
    {
        COUNT = 10000
    };
    alia_bump_allocator bump = alia_memory_open_bump(memory, id);
    size_t const first_size = heap.live_bytes;
    TEST_CHECK(bump.capacity == first_size);
    for (uint64_t i = 0; i != COUNT; ++i)
    {
        alia_offset const offset = alia_arena_alloc(&bump, sizeof(i));
        TEST_CHECK_(offset == i * sizeof(i), "offset %zu", (size_t) offset);
        *(uint64_t*) alia_arena_ptr(&bump, offset) = i;
        // Only the current block is kept.
        TEST_CHECK(heap.live_bytes == bump.capacity);
    }
    TEST_CHECK(bump.capacity >= COUNT * sizeof(uint64_t));
    TEST_CHECK(bump.capacity < 2 * COUNT * sizeof(uint64_t));
    TEST_CHECK(bump.capacity > 4 * first_size);
    int all_there = 1;
    for (uint64_t i = 0; i != COUNT; ++i)
    {
        if (((uint64_t const*) bump.base)[i] != i)
            all_there = 0;
    }
    TEST_CHECK(all_there);
    alia_memory_commit_bump(memory, id, &bump);

    alia_memory_pool_stats const stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.reserved == bump.capacity);
    TEST_CHECK(stats.committed == bump.capacity);
    TEST_CHECK(stats.used == COUNT * sizeof(uint64_t));

    // The pool keeps its size, so doing that again doesn't allocate anything.
    size_t const capacity = bump.capacity;
    uint8_t* const base = bump.base;
    bump = alia_memory_open_bump(memory, id);
    TEST_CHECK(bump.base == base);
    TEST_CHECK(bump.capacity == capacity);

    // One allocation can need more than twice the size.
    size_t const big = 5 * capacity;
    alia_offset const offset
        = alia_arena_alloc_aligned(&bump, big, ALIA_MAX_ALIGN);
    TEST_CHECK(offset == 0);
    TEST_CHECK(bump.capacity == 8 * capacity);
    alia_memory_commit_bump(memory, id, &bump);

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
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
        memory, "test", ALIA_MEMORY_POOL_BUMP, ALIA_MEMORY_RELEASE_ON_IDLE);
    alia_memory_set_storage(memory, id, buffer, 4096);

    alia_bump_allocator bump = alia_memory_open_bump(memory, id);
    TEST_CHECK(bump.base == buffer);
    TEST_CHECK(bump.capacity == 4096);
    alia_memory_commit_bump(memory, id, &bump);

    alia_memory_release_idle(memory);
    bump = alia_memory_open_bump(memory, id);
    TEST_CHECK(bump.base == buffer);
    alia_memory_commit_bump(memory, id, &bump);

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
        memory, "test", ALIA_MEMORY_POOL_BUMP, ALIA_MEMORY_RELEASE_ON_IDLE);
    alia_memory_set_cap(memory, id, 1024u * 1024u);

    alia_bump_allocator bump = alia_memory_open_bump(memory, id);
    TEST_CHECK(bump.base != NULL);
    TEST_CHECK(bump.capacity == 0);

    alia_memory_pool_stats stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.reserved == 1024u * 1024u);
    TEST_CHECK(stats.committed == 0);

    (void) alia_arena_alloc(&bump, 128);

    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 64u * 1024u);
    TEST_CHECK(stats.reserved == 1024u * 1024u);
    TEST_CHECK(bump.capacity == 64u * 1024u);

    alia_memory_commit_bump(memory, id, &bump);
    alia_memory_trim(memory, id, ALIA_MEMORY_RETAIN_PEAK);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 64u * 1024u);

    alia_memory_release_idle(memory);
    stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 0);
    TEST_CHECK(stats.reserved == 1024u * 1024u);
    bump = alia_memory_open_bump(memory, id);
    TEST_CHECK(bump.base != NULL);
    TEST_CHECK(bump.capacity == 0);
    alia_memory_commit_bump(memory, id, &bump);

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
        memory, "test", ALIA_MEMORY_POOL_STACK, ALIA_MEMORY_RELEASE_ON_IDLE);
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
        = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_BUMP, 0);
    alia_memory_set_cap(memory, id, 1024u * 1024u);

    alia_bump_allocator bump = alia_memory_open_bump(memory, id);
    // Just past one commit page; size must still be a multiple of
    // ALIA_MIN_ALIGN for alia_arena_alloc.
    (void) alia_arena_alloc(&bump, ALIA_MIN_ALIGNED_SIZE(64u * 1024u + 1u));
    alia_memory_commit_bump(memory, id, &bump);
    alia_memory_trim(memory, id, ALIA_MEMORY_RETAIN_PEAK);

    alia_memory_pool_stats stats = alia_memory_pool_query(memory, id);
    TEST_CHECK(stats.committed == 128u * 1024u);

    bump = alia_memory_open_bump(memory, id);
    (void) alia_arena_alloc(&bump, 128);
    alia_memory_commit_bump(memory, id, &bump);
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
test_bump_near_cap(void)
{
    alia_memory_ops ops = alia_memory_ops_system();
    if (!ops.vm)
        return;

    // These are static so that the jump can't leave them indeterminate.
    static void* storage;
    static alia_memory_system* memory;
    static alia_memory_pool_id id;
    static alia_bump_allocator bump;
    memory = make_system(ops, &storage);
    alia_memory_set_exhausted_handler(memory, catch_exhausted, NULL);

    id = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_BUMP, 0);
    alia_memory_set_cap(memory, id, 192u * 1024u);

    // This commits 128K, which leaves the cap 64K away.
    bump = alia_memory_open_bump(memory, id);
    (void) alia_arena_alloc(&bump, 64u * 1024u);
    TEST_CHECK(bump.capacity == 128u * 1024u);

    // Growing to the cap still leaves too little, so the pool is exhausted
    // and nothing changes.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&bump, 200u * 1024u);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(bump.offset == 64u * 1024u);
    TEST_CHECK(bump.capacity == 128u * 1024u);

    // An allocation that fits exactly up to the cap succeeds.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&bump, 128u * 1024u);
    TEST_CHECK(exhausted_count == 0);
    TEST_CHECK(bump.offset == 192u * 1024u);
    TEST_CHECK(bump.capacity == 192u * 1024u);
    alia_memory_commit_bump(memory, id, &bump);
    alia_memory_unregister_pool(memory, id);

    // The same holds for aligned allocations, where the padding counts
    // toward what's needed. (The cap is a multiple of ALIA_MAX_ALIGN, so
    // padding alone can't push an allocation over it.)
    id = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_BUMP, 0);
    alia_memory_set_cap(memory, id, 192u * 1024u);
    bump = alia_memory_open_bump(memory, id);
    (void) alia_arena_alloc(&bump, ALIA_MIN_ALIGN);
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
    {
        (void) alia_arena_alloc_aligned(&bump, 192u * 1024u, ALIA_MAX_ALIGN);
    }
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(bump.offset == ALIA_MIN_ALIGN);
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
    {
        alia_offset const offset = alia_arena_alloc_aligned(
            &bump, 192u * 1024u - ALIA_MAX_ALIGN, ALIA_MAX_ALIGN);
        TEST_CHECK(offset == ALIA_MAX_ALIGN);
    }
    TEST_CHECK(exhausted_count == 0);
    TEST_CHECK(bump.offset == 192u * 1024u);
    TEST_CHECK(bump.capacity == 192u * 1024u);
    alia_memory_commit_bump(memory, id, &bump);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

static void
test_movable_pool_near_cap(void)
{
    // These are static so that the jump can't leave them indeterminate.
    static counted_heap heap;
    static void* storage;
    static alia_memory_system* memory;
    static alia_memory_pool_id id;
    static alia_bump_allocator bump;
    memory = make_system(counted_heap_ops(&heap), &storage);
    alia_memory_set_exhausted_handler(memory, catch_exhausted, NULL);

    id = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_BUMP, ALIA_MEMORY_MOVABLE);
    alia_memory_set_cap(memory, id, 24u * 1024u);
    bump = alia_memory_open_bump(memory, id);
    (void) alia_arena_alloc(&bump, 10u * 1024u);
    TEST_CHECK(bump.capacity == 16u * 1024u);

    // Asking for more than the cap exhausts the pool and changes nothing.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&bump, 15u * 1024u);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(bump.offset == 10u * 1024u);
    TEST_CHECK(bump.capacity == 16u * 1024u);

    // The same goes for when the heap has nothing left.
    heap.max_size = 16u * 1024u;
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&bump, 14u * 1024u);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(bump.offset == 10u * 1024u);
    TEST_CHECK(bump.capacity == 16u * 1024u);
    heap.max_size = 0;

    // An allocation that fits exactly up to the cap succeeds.
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&bump, 14u * 1024u);
    TEST_CHECK(exhausted_count == 0);
    TEST_CHECK(bump.offset == 24u * 1024u);
    TEST_CHECK(bump.capacity == 24u * 1024u);
    alia_memory_commit_bump(memory, id, &bump);

    alia_memory_system_destroy(memory);
    TEST_CHECK(heap.live_bytes == 0);
    aligned_free_portable(storage);
}

static void
test_movable_pool_with_fixed_storage(void)
{
    // Virtual memory grows in place, and caller storage doesn't grow at all.
    alia_memory_ops ops = alia_memory_ops_system();
    void* storage = NULL;
    alia_memory_system* memory = make_system(ops, &storage);
    if (ops.vm)
    {
        alia_memory_pool_id const id = alia_memory_register_pool(
            memory, "test", ALIA_MEMORY_POOL_BUMP, ALIA_MEMORY_MOVABLE);
        alia_bump_allocator bump = alia_memory_open_bump(memory, id);
        uint8_t* const base = bump.base;
        (void) alia_arena_alloc(&bump, 1024u * 1024u);
        TEST_CHECK(bump.base == base);
        alia_memory_commit_bump(memory, id, &bump);
    }
    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);

    // These are static so that the jump can't leave them indeterminate.
    static void* static_storage;
    static alia_memory_system* static_memory;
    static alia_bump_allocator bump;
    static void* buffer;
    static_memory = make_system(ops, &static_storage);
    alia_memory_set_exhausted_handler(static_memory, catch_exhausted, NULL);
    buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, 4096);
    TEST_ASSERT(buffer != NULL);
    alia_memory_pool_id const id = alia_memory_register_pool(
        static_memory, "test", ALIA_MEMORY_POOL_BUMP, ALIA_MEMORY_MOVABLE);
    alia_memory_set_storage(static_memory, id, buffer, 4096);
    bump = alia_memory_open_bump(static_memory, id);
    exhausted_count = 0;
    if (setjmp(exhausted_jump) == 0)
        (void) alia_arena_alloc(&bump, 8192);
    TEST_CHECK(exhausted_count == 1);
    TEST_CHECK(bump.base == buffer);
    alia_memory_commit_bump(static_memory, id, &bump);
    alia_memory_system_destroy(static_memory);
    aligned_free_portable(buffer);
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

// amount by which `short_grow` falls short of what was requested
static size_t grow_shortfall;

// Grow by exactly `bytes_requested`, minus `grow_shortfall`.
static void
short_grow(void* user, alia_bump_allocator* bump, size_t bytes_requested)
{
    (void) user;
    bump->capacity = bump->offset + bytes_requested - grow_shortfall;
}

// Do the same for a stack.
static size_t
short_grow_stack(
    void* user, void* base, size_t existing_capacity, size_t bytes_requested)
{
    (void) user;
    (void) base;
    return existing_capacity + bytes_requested - grow_shortfall;
}

static jmp_buf panic_jump;

static void
catch_panic(void* user, alia_panic_info const* info)
{
    (void) user;
    TEST_CHECK(info->reason == ALIA_PANIC_OUT_OF_MEMORY);
    longjmp(panic_jump, 1);
}

static void
test_grow_request_is_exact(void)
{
    void* buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, 4096);
    TEST_ASSERT(buffer != NULL);
    alia_grow_callback const grow = {.fn = short_grow, .user_data = NULL};
    alia_stack_grow_callback const grow_stack
        = {.fn = short_grow_stack, .user_data = NULL};
    grow_shortfall = 0;

    // A grow callback that gives exactly what it's asked for is enough for
    // an arena.
    alia_bump_allocator bump;
    alia_bump_allocator_bind(&bump, buffer, 64, grow);
    (void) alia_arena_alloc(&bump, 40);
    (void) alia_arena_alloc(&bump, 64);
    TEST_CHECK(bump.offset == 104);
    TEST_CHECK_(bump.capacity == 104, "capacity is %zu", bump.capacity);

    // That includes the padding of an aligned allocation.
    alia_offset const offset = alia_arena_alloc_aligned(&bump, 128, 128);
    TEST_CHECK(offset == 128);
    TEST_CHECK(bump.offset == 256);
    TEST_CHECK_(bump.capacity == 256, "capacity is %zu", bump.capacity);

    // The same goes for a stack.
    alia_stack stack;
    alia_stack_bind(&stack, buffer, 40, grow_stack);
    (void) alia_stack_push(&stack, 64, NULL);
    TEST_CHECK(stack.top == 80);
    TEST_CHECK_(stack.capacity == 80, "capacity is %zu", stack.capacity);
    (void) alia_stack_push(&stack, 64, NULL);
    TEST_CHECK(stack.top == 160);
    TEST_CHECK_(stack.capacity == 160, "capacity is %zu", stack.capacity);

    aligned_free_portable(buffer);
}

static void
test_short_grow_panics(void)
{
    // These are static so that the jump can't leave them indeterminate.
    static void* buffer;
    static int panicked;
    static alia_bump_allocator bump;
    static alia_stack stack;
    buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, 4096);
    TEST_ASSERT(buffer != NULL);
    alia_grow_callback const grow = {.fn = short_grow, .user_data = NULL};
    alia_stack_grow_callback const grow_stack
        = {.fn = short_grow_stack, .user_data = NULL};
    grow_shortfall = ALIA_MIN_ALIGN;

    // A grow callback that grows the arena, but not enough, is caught in
    // every build.
    alia_bump_allocator_bind(&bump, buffer, 64, grow);
    panicked = 0;
    alia_set_panic_handler(catch_panic, NULL);
    if (setjmp(panic_jump))
        panicked = 1;
    else
        (void) alia_arena_alloc(&bump, 128);
    alia_set_panic_handler(NULL, NULL);
    TEST_CHECK(panicked);
    TEST_CHECK(bump.offset == 0);

    // The same goes for a stack.
    alia_stack_bind(&stack, buffer, 64, grow_stack);
    panicked = 0;
    alia_set_panic_handler(catch_panic, NULL);
    if (setjmp(panic_jump))
        panicked = 1;
    else
        (void) alia_stack_push(&stack, 128, NULL);
    alia_set_panic_handler(NULL, NULL);
    TEST_CHECK(panicked);
    TEST_CHECK(stack.top == 0);

    aligned_free_portable(buffer);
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
        memory, "test", ALIA_MEMORY_POOL_BUMP, ALIA_MEMORY_RELEASE_ON_IDLE);
    if (buffer)
        alia_memory_set_storage(memory, pass_local, buffer, size);
    else
        alia_memory_set_cap(memory, pass_local, size);
    alia_memory_pool_id const retained
        = alia_memory_register_pool(memory, "test", ALIA_MEMORY_POOL_BUMP, 0);
    alia_memory_set_cap(memory, retained, size);

    for (int pass = 0; pass != 2; ++pass)
    {
        alia_bump_allocator bump = alia_memory_open_bump(memory, pass_local);
        char* const data
            = (char*) alia_arena_ptr(&bump, alia_arena_alloc(&bump, 128));
        TEST_CHECK(!__asan_region_is_poisoned(data, 128));
        memset(data, 1, 128);

        // The memory is still in use while any cursor is open.
        alia_memory_open_bump(memory, pass_local);
        alia_memory_discard_bump(memory, pass_local);
        TEST_CHECK(!__asan_region_is_poisoned(data, 128));

        alia_memory_commit_bump(memory, pass_local, &bump);
        TEST_CHECK(__asan_address_is_poisoned(data));
        TEST_CHECK(__asan_address_is_poisoned(data + 127));
    }

    // Contents of other pools can still be read after they're closed.
    alia_bump_allocator bump = alia_memory_open_bump(memory, retained);
    char* const data
        = (char*) alia_arena_ptr(&bump, alia_arena_alloc(&bump, 128));
    alia_memory_commit_bump(memory, retained, &bump);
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
    check_pass_local_poisoning(ops, NULL, 4096);
    void* const buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, 4096);
    TEST_ASSERT(buffer != NULL);
    check_pass_local_poisoning(ops, buffer, 4096);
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
    test_heap_bump_and_idle_release();
    test_publish_keeps_peak();
    test_movable_pool_grows();
    test_caller_storage_is_kept();
    test_virtual_commit_follows_use();
    test_stack_virtual_commit();
    test_trim_retain();
    test_bump_near_cap();
    test_movable_pool_near_cap();
    test_movable_pool_with_fixed_storage();
    test_stack_near_cap();
    test_grow_request_is_exact();
    test_short_grow_panics();
    test_exhaustion_names_the_pool();
#if defined(HAS_ADDRESS_SANITIZER)
    test_pass_local_poisoning();
#endif
}
