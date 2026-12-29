#include <alia/abi/base/growable_buffer.h>
#include <alia/abi/panic.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// storage for a buffer, and the bigger one that it moves to
typedef struct storage_pair
{
    uint64_t small[128];
    uint64_t big[256];
} storage_pair;

// Move the contents of `buffer` to the bigger block.
static void
move_to_big_block(
    void* user_data, alia_growable_buffer* buffer, size_t bytes_requested)
{
    storage_pair* const storage = (storage_pair*) user_data;
    TEST_CHECK(buffer->base == (uint8_t*) storage->small);
    TEST_CHECK(buffer->size + bytes_requested <= sizeof(storage->big));
    memcpy(storage->big, buffer->base, buffer->size);
    // Make sure that nothing can still be read from here.
    memset(storage->small, 0xcd, sizeof(storage->small));
    buffer->base = (uint8_t*) storage->big;
    buffer->capacity = sizeof(storage->big);
}

static void
test_growth_can_move(void)
{
    static storage_pair storage;
    alia_growable_buffer buffer
        = {.base = (uint8_t*) storage.small,
           .capacity = sizeof(storage.small),
           .size = 0,
           .grow = {.fn = move_to_big_block, .user_data = &storage}};

    alia_offset const a = alia_growable_buffer_alloc(&buffer, 1000);
    TEST_CHECK(a == 0);
    memset(alia_growable_buffer_ptr(&buffer, a), 1, 1000);

    // This still fits, so nothing moves.
    alia_offset const b = alia_growable_buffer_alloc(&buffer, 24);
    TEST_CHECK(b == 1000);
    TEST_CHECK(buffer.base == (uint8_t*) storage.small);
    memset(alia_growable_buffer_ptr(&buffer, b), 2, 24);

    // This doesn't, so everything moves, but the offsets are still good.
    alia_offset const c = alia_growable_buffer_alloc(&buffer, 64);
    TEST_CHECK(c == 1024);
    TEST_CHECK(buffer.base == (uint8_t*) storage.big);
    TEST_CHECK(buffer.size == 1088);
    uint8_t const* const contents
        = (uint8_t const*) alia_growable_buffer_ptr(&buffer, a);
    TEST_CHECK(contents[0] == 1);
    TEST_CHECK(contents[999] == 1);
    TEST_CHECK(*(uint8_t const*) alia_growable_buffer_ptr(&buffer, b) == 2);
}

static jmp_buf panic_jump;

static void
catch_panic(void* user, alia_panic_info const* info)
{
    (void) user;
    TEST_CHECK(info->reason == ALIA_PANIC_OUT_OF_MEMORY);
    longjmp(panic_jump, 1);
}

// Grow, but by less than what was requested.
static void
grow_too_little(
    void* user_data, alia_growable_buffer* buffer, size_t bytes_requested)
{
    (void) user_data;
    buffer->capacity = buffer->size + bytes_requested - ALIA_MIN_ALIGN;
}

// Check that a buffer with a capacity of 64 bytes panics (and is left as it
// was) if it's asked for more and it uses `grow`.
static void
check_overflow_panics(alia_growable_buffer_callback grow)
{
    // These are static so that the jump can't leave them indeterminate.
    static uint64_t block[32];
    static alia_growable_buffer buffer;
    static int panicked;
    buffer = (alia_growable_buffer) {
        .base = (uint8_t*) block, .capacity = 64, .size = 0, .grow = grow};
    (void) alia_growable_buffer_alloc(&buffer, 64);

    panicked = 0;
    alia_set_panic_handler(catch_panic, NULL);
    if (setjmp(panic_jump))
        panicked = 1;
    else
        (void) alia_growable_buffer_alloc(&buffer, 64);
    alia_set_panic_handler(NULL, NULL);
    TEST_CHECK(panicked);
    TEST_CHECK(buffer.size == 64);
}

static void
test_failure_to_grow_panics(void)
{
    // It has no way to grow.
    check_overflow_panics((alia_growable_buffer_callback) {.fn = NULL});
    // The callback breaks its contract.
    check_overflow_panics(
        (alia_growable_buffer_callback) {.fn = grow_too_little});
}

void
growable_buffer_tests(void)
{
    test_growth_can_move();
    test_failure_to_grow_panics();
}
