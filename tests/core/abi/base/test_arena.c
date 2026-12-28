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

static void
test_grow_fn(void* user, alia_bump_allocator* alloc, size_t bytes_requested)
{
    (void) user;
    (void) bytes_requested;

    TEST_ASSERT(alloc->capacity * 2 <= max_arena_capacity);
    alloc->capacity *= 2;
}

typedef struct test_rig
{
    void* buffer;
    alia_bump_allocator alloc;
} test_rig;

static void
test_rig_init(test_rig* rig, size_t initial_capacity)
{
    rig->buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, max_arena_capacity);
    TEST_ASSERT(rig->buffer != NULL);

    alia_bump_allocator_bind(
        &rig->alloc,
        rig->buffer,
        initial_capacity,
        (alia_grow_callback) {.fn = test_grow_fn, .user_data = NULL});
}

static void
test_rig_destroy(test_rig* rig)
{
    aligned_free_portable(rig->buffer);
    rig->buffer = NULL;
}

static alia_bump_allocator*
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
        alia_offset p
            = alia_arena_alloc_aligned(test_rig_view(&rig), size, align);
        TEST_CHECK((p % align) == 0);
        memset(
            alia_arena_ptr(test_rig_view(&rig), p), 0, size); // Touch memory.
    }

    test_rig_destroy(&rig);
}

static void
test_allocation_growth(void)
{
    test_rig rig;
    test_rig_init(&rig, 1024);

    alia_offset p = alia_arena_alloc(test_rig_view(&rig), 1600);
    TEST_CHECK(p == 0);
    TEST_CHECK(rig.alloc.capacity == 2048);

    test_rig_destroy(&rig);
}

// Move the contents of `alloc` to `user`, which has twice the capacity.
static void
move_to_user_buffer(
    void* user, alia_bump_allocator* alloc, size_t bytes_requested)
{
    (void) bytes_requested;
    memcpy(user, alloc->base, alloc->offset);
    memset(alloc->base, 0xcd, alloc->capacity);
    alloc->base = (uint8_t*) user;
    alloc->capacity *= 2;
}

static void
test_growth_can_move(void)
{
    test_rig rig;
    test_rig_init(&rig, 1024);
    void* const bigger = aligned_alloc_portable(ALIA_MAX_ALIGN, 2048);
    TEST_ASSERT(bigger != NULL);
    rig.alloc.grow = (alia_grow_callback) {
        .fn = move_to_user_buffer, .user_data = bigger};

    alia_offset const a = alia_arena_alloc(test_rig_view(&rig), 1000);
    memset(alia_arena_ptr(test_rig_view(&rig), a), 1, 1000);
    alia_arena_marker const mark = alia_arena_mark(test_rig_view(&rig));

    // This doesn't fit, so everything moves, but offsets and markers are still
    // good.
    alia_offset const b = alia_arena_alloc(test_rig_view(&rig), 64);
    TEST_CHECK(rig.alloc.base == bigger);
    TEST_CHECK(b == 1000);
    TEST_CHECK(rig.alloc.offset == 1064);
    uint8_t const* const contents
        = (uint8_t const*) alia_arena_ptr(test_rig_view(&rig), a);
    TEST_CHECK(contents[0] == 1);
    TEST_CHECK(contents[999] == 1);
    alia_arena_jump(test_rig_view(&rig), mark);
    TEST_CHECK(alia_arena_alloc(test_rig_view(&rig), 64) == b);

    aligned_free_portable(bigger);
    test_rig_destroy(&rig);
}

static void
test_mark_jump_reset(void)
{
    test_rig rig;
    test_rig_init(&rig, 1024);

    // Do a base allocation.
    alia_offset a0 = alia_arena_alloc(test_rig_view(&rig), 64);
    (void) a0;

    // Set a mark and allocate more data.
    alia_arena_marker m1 = alia_arena_mark(test_rig_view(&rig));
    alia_offset a1 = alia_arena_alloc(test_rig_view(&rig), 80);

    // Mark again and allocate even more.
    alia_arena_marker m2 = alia_arena_mark(test_rig_view(&rig));
    alia_offset a2 = alia_arena_alloc(test_rig_view(&rig), 96);

    // Jump back to `m2`. The next allocation should reuse the address of `a2`.
    alia_arena_jump(test_rig_view(&rig), m2);
    alia_offset b2 = alia_arena_alloc(test_rig_view(&rig), 96);
    TEST_CHECK(b2 == a2);

    // Jump back to `m1`. The next allocation should reuse the address of `a1`.
    // A jump does not publish usage.
    alia_arena_jump(test_rig_view(&rig), m1);
    alia_offset b1 = alia_arena_alloc(test_rig_view(&rig), 80);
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
test_overflow_without_grow_panics(void)
{
    // These are static so that the jump can't leave them indeterminate.
    static int panicked;
    static test_rig rig;
    test_rig_init(&rig, 1024);
    rig.alloc.grow = alia_grow_callback_none();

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

void
arena_tests(void)
{
    test_construct_destruct();
    test_allocation_alignment();
    test_allocation_growth();
    test_growth_can_move();
    test_mark_jump_reset();
    test_overflow_without_grow_panics();
}
