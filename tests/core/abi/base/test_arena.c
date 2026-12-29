#include <alia/abi/base/arena.h>
#include <alia/abi/panic.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

static size_t const max_arena_capacity = 16384;

static void*
aligned_alloc_portable(size_t align, size_t size)
{
#if defined(_MSC_VER)
    return _aligned_malloc(size, align);
#else
    // C11 aligned_alloc requires size to be a multiple of align.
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

typedef struct test_rig
{
    void* buffer;
    alia_arena_allocator alloc;
} test_rig;

static void
test_rig_init(test_rig* rig, size_t initial_capacity)
{
    rig->buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, max_arena_capacity);
    TEST_ASSERT(rig->buffer != NULL);

    alia_arena_bind(&rig->alloc, rig->buffer, initial_capacity);
}

static void
test_rig_destroy(test_rig* rig)
{
    aligned_free_portable(rig->buffer);
    rig->buffer = NULL;
}

static alia_arena_allocator*
test_rig_view(test_rig* rig)
{
    return &rig->alloc;
}

static void
test_construct_destruct(void)
{
    test_rig rig;
    test_rig_init(&rig, 1024);

    TEST_CHECK(rig.alloc.base == rig.buffer);
    TEST_CHECK(rig.alloc.capacity == 1024);
    TEST_CHECK(rig.alloc.offset == 0);

    test_rig_destroy(&rig);
}

static void
test_allocation_alignment(void)
{
    test_rig rig;
    test_rig_init(&rig, 4096);

    // Allocate a bunch with varying alignments and verify alignment.
    for (size_t i = 0; i < 4; ++i)
    {
        size_t size = 64u << i;
        size_t align = (size_t) ALIA_MIN_ALIGN << i;
        void* p = alia_arena_alloc_aligned(test_rig_view(&rig), size, align);
        TEST_CHECK(((uintptr_t) p % align) == 0);
        memset(p, 0, size); // Touch memory.
    }

    test_rig_destroy(&rig);
}

static void
test_mark_jump_reset(void)
{
    test_rig rig;
    test_rig_init(&rig, 1024);

    // Do a base allocation.
    void* a0 = alia_arena_alloc(test_rig_view(&rig), 64);
    (void) a0;

    // Set a mark and allocate more data.
    alia_arena_marker m1 = alia_arena_mark(test_rig_view(&rig));
    void* a1 = alia_arena_alloc(test_rig_view(&rig), 80);

    // Mark again and allocate even more.
    alia_arena_marker m2 = alia_arena_mark(test_rig_view(&rig));
    void* a2 = alia_arena_alloc(test_rig_view(&rig), 96);

    // Jump back to `m2`. The next allocation should reuse the address of `a2`.
    alia_arena_jump(test_rig_view(&rig), m2);
    void* b2 = alia_arena_alloc(test_rig_view(&rig), 96);
    TEST_CHECK(b2 == a2);

    // Jump back to `m1`. The next allocation should reuse the address of `a1`.
    // A jump does not publish usage.
    alia_arena_jump(test_rig_view(&rig), m1);
    void* b1 = alia_arena_alloc(test_rig_view(&rig), 80);
    TEST_CHECK(b1 == a1);

    // Reset clears the cursor and does not publish.
    alia_arena_reset(test_rig_view(&rig));
    TEST_CHECK(rig.alloc.offset == 0);

    test_rig_destroy(&rig);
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
test_overflow_of_bound_arena_panics(void)
{
    // These are static so that the jump can't leave them indeterminate.
    static int panicked;
    static test_rig rig;
    test_rig_init(&rig, 1024);

    // Filling the arena exactly is fine.
    alia_arena_alloc(test_rig_view(&rig), 1024);
    TEST_CHECK(rig.alloc.offset == 1024);

    // Anything more panics, and the arena is left as it was.
    panicked = 0;
    alia_set_panic_handler(catch_panic, NULL);
    if (setjmp(panic_jump))
        panicked = 1;
    else
        alia_arena_alloc(test_rig_view(&rig), ALIA_MIN_ALIGN);
    alia_set_panic_handler(NULL, NULL);
    TEST_CHECK(panicked);
    TEST_CHECK(rig.alloc.offset == 1024);
    TEST_CHECK(rig.alloc.capacity == 1024);

    test_rig_destroy(&rig);
}

// source of chunks that are set up in advance
typedef struct test_chunks
{
    uint64_t memory[4][64];
    alia_memory_chunk chunks[4];
    // number of chunks that have been provided
    int count;
    // whether to grow the first chunk in place (once) before adding others
    bool grow_first;
    // whether to provide chunks that are too small
    bool break_contract;
} test_chunks;

static alia_memory_chunk*
test_provide_chunk(
    void* user_data,
    alia_memory_chunk* chunk,
    size_t offset,
    size_t bytes_requested)
{
    (void) offset;
    test_chunks* const source = (test_chunks*) user_data;
    if (source->break_contract)
        return chunk;
    if (source->grow_first)
    {
        source->grow_first = false;
        chunk->capacity *= 2;
        return chunk;
    }
    for (alia_memory_chunk* later = chunk->next; later; later = later->next)
    {
        if (bytes_requested <= later->capacity)
            return later;
    }
    TEST_ASSERT(source->count < 4);
    alia_memory_chunk* const last = &source->chunks[source->count - 1];
    alia_memory_chunk* const added = &source->chunks[source->count];
    *added = (alia_memory_chunk) {
        .base = (uint8_t*) source->memory[source->count],
        .capacity = bytes_requested > 128 ? bytes_requested : 128,
        .preceding_capacity = last->preceding_capacity + last->capacity,
        .previous = last,
        .next = NULL};
    last->next = added;
    ++source->count;
    return added;
}

// Open an arena whose first chunk has a capacity of 128 bytes.
static alia_arena_allocator
open_test_chunks(test_chunks* source)
{
    memset(source, 0, sizeof(*source));
    source->chunks[0].base = (uint8_t*) source->memory[0];
    source->chunks[0].capacity = 128;
    source->count = 1;
    return (alia_arena_allocator) {
        .base = source->chunks[0].base,
        .capacity = source->chunks[0].capacity,
        .offset = 0,
        .chunk = &source->chunks[0],
        .grow = {.fn = test_provide_chunk, .user_data = source}};
}

static void
test_chunk_grows_in_place(void)
{
    static test_chunks source;
    alia_arena_allocator arena = open_test_chunks(&source);
    source.grow_first = true;

    void* const a = alia_arena_alloc(&arena, 96);
    void* const b = alia_arena_alloc(&arena, 64);
    TEST_CHECK(b == (uint8_t*) a + 96);
    TEST_CHECK(arena.capacity == 256);
    TEST_CHECK(source.count == 1);
}

static void
test_allocations_repeat_across_chunks(void)
{
    static test_chunks source;
    alia_arena_allocator arena = open_test_chunks(&source);

    void* const a = alia_arena_alloc(&arena, 96);
    alia_arena_marker const after_a = alia_arena_mark(&arena);
    TEST_CHECK(alia_arena_marker_position(after_a) == 96);
    // These don't fit in the first chunk.
    void* const b = alia_arena_alloc(&arena, 64);
    void* const c = alia_arena_alloc(&arena, 32);
    TEST_CHECK(b == source.memory[1]);
    TEST_CHECK(c == (uint8_t*) b + 64);
    alia_arena_marker const after_c = alia_arena_mark(&arena);
    TEST_CHECK(alia_arena_marker_position(after_c) == 128 + 96);

    // Something that's too big for the second chunk goes to a new one, even if
    // it's allocated from further back.
    alia_arena_jump(&arena, after_a);
    TEST_CHECK(arena.base == (uint8_t*) source.memory[0]);
    void* const big = alia_arena_alloc(&arena, 256);
    TEST_CHECK(big == source.memory[2]);

    // Making the original allocations again still leads to the same places.
    alia_arena_reset(&arena);
    TEST_CHECK(alia_arena_alloc(&arena, 96) == a);
    TEST_CHECK(alia_arena_alloc(&arena, 64) == b);
    TEST_CHECK(alia_arena_alloc(&arena, 32) == c);
    TEST_CHECK(alia_arena_mark(&arena).chunk == after_c.chunk);
    TEST_CHECK(alia_arena_mark(&arena).offset == after_c.offset);

    // So does making only the last one.
    alia_arena_jump(&arena, after_a);
    TEST_CHECK(alia_arena_alloc(&arena, 256) == big);
    TEST_CHECK(source.count == 3);

    // It's possible to jump forward too.
    alia_arena_reset(&arena);
    alia_arena_jump(&arena, after_c);
    TEST_CHECK(alia_arena_alloc(&arena, 8) == (uint8_t*) c + 32);
}

static void
test_aligned_allocation_in_new_chunk(void)
{
    static test_chunks source;
    alia_arena_allocator arena = open_test_chunks(&source);
    (void) alia_arena_alloc(&arena, 120);
    // The padding was only needed in the first chunk.
    void* const p = alia_arena_alloc_aligned(&arena, 32, 32);
    TEST_CHECK(p == source.memory[1]);
    TEST_CHECK(arena.offset == 32);
}

static void
test_bad_grow_callback_panics(void)
{
    // These are static so that the jump can't leave them indeterminate.
    static test_chunks source;
    static alia_arena_allocator arena;
    static int panicked;
    arena = open_test_chunks(&source);
    source.break_contract = true;
    panicked = 0;
    alia_set_panic_handler(catch_panic, NULL);
    if (setjmp(panic_jump))
        panicked = 1;
    else
        (void) alia_arena_alloc(&arena, 256);
    alia_set_panic_handler(NULL, NULL);
    TEST_CHECK(panicked);
}

void
arena_tests(void)
{
    test_construct_destruct();
    test_allocation_alignment();
    test_mark_jump_reset();
    test_overflow_of_bound_arena_panics();
    test_chunk_grows_in_place();
    test_allocations_repeat_across_chunks();
    test_aligned_allocation_in_new_chunk();
    test_bad_grow_callback_panics();
}
