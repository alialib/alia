#include <alia/test/kernel/substrate_fixture.h>

#include <alia/abi/base/ids.h>
#include <alia/abi/base/stack.h>
#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/panic.h>
#include <alia/abi/ui/context.h>

#include <setjmp.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Acutest main is provided by `tests/core/abi/runner.c`.
#define TEST_NO_MAIN
#include "acutest.h"

// --------- aligned allocation helpers ---------

static int
is_pow2_u32(uint32_t x)
{
    return x && ((x & (x - 1u)) == 0u);
}

static int
is_aligned_ptr(void const* p, uint32_t align)
{
    return is_pow2_u32(align)
        && ((((uintptr_t) p) & (uintptr_t) (align - 1u)) == 0u);
}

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

// --------- substrate allocator (honors alignment for block storage) ---------

// number of allocations that the substrate's allocator has made and not freed
static int live_allocations = 0;

static void*
test_block_alloc(void* user_data, size_t size, size_t alignment)
{
    (void) user_data;
    ++live_allocations;
    if (alignment <= sizeof(void*))
        return malloc(size);
    return aligned_alloc_portable(alignment, size);
}

static void
test_block_free(void* user_data, void* ptr, size_t size, size_t alignment)
{
    (void) user_data;
    (void) size;
    --live_allocations;
    if (alignment <= sizeof(void*))
        free(ptr);
    else
        aligned_free_portable(ptr);
}

// --------- destructor ordering test support ---------

typedef struct test_state
{
    int ids[6];
    int count;
    int clear_cache_ids[6];
    int clear_cache_count;
    // bits of the most recent cleanup short of destruction
    alia_substrate_field_flags_t last_bits;
} test_state;

typedef struct test_object
{
    test_state* state;
    int id;
    int cached_value;
} test_object;

static bool
test_object_cleanup(
    alia_substrate_system* system, void* p, alia_substrate_field_flags_t bits)
{
    (void) system;
    test_object* obj = (test_object*) p;
    if (bits & ALIA_SUBSTRATE_LIFETIME_BITS)
    {
        obj->state->ids[obj->state->count++] = obj->id;
    }
    else
    {
        obj->state->last_bits = bits;
        obj->state->clear_cache_ids[obj->state->clear_cache_count++] = obj->id;
        obj->cached_value = 0;
    }
    return false;
}

// --------- field and block types ---------

// The tests use empty sites, which match anything, since each pass through a
// block is written out separately.
#define NO_SITE ((alia_substrate_site) {0})

// The test's field types have the block lifetime, and they opt into
// discovery, so the flags of their uses tell new fields apart from fields that
// the pass discards. (They have no role, so their bytes don't make them
// modified state.) These are the flags of their uses.
#define TEST_FLAGS (ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_DISCOVERY)
#define SUBSEQUENT_USE 0u
#define INITIAL_USE ALIA_SUBSTRATE_LIFETIME_BLOCK
#define DISCOVERY_USE                                                         \
    (ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_DISCOVERY)

// field type for a test object, with its cleanup
static alia_substrate_field_type const test_object_type = {
    .alignment = _Alignof(test_object),
    .size = sizeof(test_object),
    .cleanup = test_object_cleanup,
    .name = "test_object",
    .describe = NULL,
    .flags
    = TEST_FLAGS | ALIA_SUBSTRATE_CACHE_CLEARED | ALIA_SUBSTRATE_DEACTIVATED};

// field type for raw memory that holds a test object
static alia_substrate_field_type const test_object_memory_type
    = ALIA_FIELD_TYPE(test_object, NULL, "test_object memory", TEST_FLAGS);

// a copy of `test_object_memory_type`, as a static in an inline function can
// be duplicated across DLLs
static alia_substrate_field_type const test_object_memory_type_copy
    = ALIA_FIELD_TYPE(test_object, NULL, "test_object memory", TEST_FLAGS);

// field type that only differs from `test_object_type` in its lifetime and
// role (like the types that C++'s `use_object` and `use_cache` use for one
// `T`)
static alia_substrate_field_type const test_object_cache_type = {
    .alignment = _Alignof(test_object),
    .size = sizeof(test_object),
    .cleanup = test_object_cleanup,
    .name = "test_object",
    .describe = NULL,
    .flags = ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_ROLE_CACHE
           | ALIA_SUBSTRATE_DISCOVERY | ALIA_SUBSTRATE_CACHE_CLEARED
           | ALIA_SUBSTRATE_DEACTIVATED};

// field type for raw bytes whose size is given by each use
static alia_substrate_field_type const bytes_type
    = {.alignment = 16,
       .size = ALIA_SUBSTRATE_VARIABLE_SIZE,
       .cleanup = NULL,
       .name = "bytes",
       .describe = NULL,
       .flags = TEST_FLAGS};

// field type that has a cleanup function but leaves out its flags (and so its
// lifetime), by mistake
static alia_substrate_field_type const leaky_type
    = {.alignment = _Alignof(test_object),
       .size = sizeof(test_object),
       .cleanup = test_object_cleanup,
       .name = "leaky",
       .describe = NULL};

// field type for state that leaves out its lifetime, by mistake
static alia_substrate_field_type const unbounded_state_type
    = {.alignment = _Alignof(int),
       .size = sizeof(int),
       .cleanup = NULL,
       .name = "unbounded state",
       .describe = NULL,
       .flags = ALIA_SUBSTRATE_ROLE_STATE};

// field type that leaves out its size, by mistake
static alia_substrate_field_type const sizeless_type
    = {.alignment = 4, .cleanup = NULL, .name = "sizeless", .describe = NULL};

// field type for data that uses its ID but leaves out its size
static alia_substrate_field_type const sizeless_data_type
    = {.alignment = 4,
       .cleanup = NULL,
       .name = "sizeless data",
       .describe = NULL,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_USES_ID};

// Use `size` raw bytes from the current block.
static alia_substrate_field_use
use_bytes(alia_kernel_context* ctx, size_t size)
{
    return alia_substrate_use_sized(ctx, &bytes_type, size, NO_SITE);
}

// the most fields that the tests' layout-only types can record, unless a test
// says otherwise
#define LAYOUT_MAX_FIELDS 256u

// Make a slot for a new block type that has only a layout. (Its fields are
// recorded by the first traversal that initializes a block of it, and there
// can be at most `max_fields` of them.)
static alia_substrate_block_type_slot
layout_slot_with_fields(size_t size, size_t align, uint32_t max_fields)
{
    alia_substrate_block_type_slot slot
        = {.type_bits
           = alia_test_substrate_create_block_type(size, align, max_fields)};
    return slot;
}

// Make a slot for a new block type that has only a layout, with room for
// `LAYOUT_MAX_FIELDS` fields.
static alia_substrate_block_type_slot
layout_slot(size_t size, size_t align)
{
    return layout_slot_with_fields(size, align, LAYOUT_MAX_FIELDS);
}

// Make `*slot` refer to a new layout-only type if it doesn't already refer to
// a type.
static void
ensure_layout_slot(
    alia_substrate_block_type_slot* slot,
    size_t size,
    size_t align,
    uint32_t max_fields)
{
    if (slot->type_bits == 0)
        *slot = layout_slot_with_fields(size, align, max_fields);
}

// --------- helpers to build a minimal C substrate fixture ---------

typedef struct substrate_fixture
{
    alia_test_substrate_fixture* fixture;
    alia_stack stack;
    void* stack_buffer;
    alia_ui_context ctx;
    // event and event traversal for input passes
    alia_event input_event;
    alia_event_traversal input_traversal;
} substrate_fixture;

static void
substrate_fixture_init(substrate_fixture* t)
{
    memset(t, 0, sizeof(*t));

    alia_general_allocator allocator = {
        .alloc = test_block_alloc, .free = test_block_free, .user_data = NULL};
    t->fixture = alia_test_substrate_fixture_create(allocator);
    TEST_ASSERT(t->fixture != NULL);

    t->stack_buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, 64u * 1024u);
    TEST_ASSERT(t->stack_buffer != NULL);
    alia_stack_bind(
        &t->stack, t->stack_buffer, 64u * 1024u, alia_grow_callback_none());

    t->ctx = (alia_ui_context) {0};
    t->ctx.kernel.substrate
        = alia_test_substrate_fixture_traversal(t->fixture);
    t->ctx.kernel.stack = &t->stack;

    t->input_event.category = ALIA_CATEGORY_INPUT;
    t->input_traversal.event = &t->input_event;

    // Passes are refresh passes unless a test says otherwise, since only
    // refresh passes may create blocks.
    alia_test_substrate_fixture_prepare_refresh_event(t->fixture, &t->ctx);
}

// Begin a traversal of `t`'s substrate, for a refresh pass or (if `refresh`
// is false) an input pass. The context follows.
static void
begin_traversal(substrate_fixture* t, bool refresh)
{
    if (refresh)
    {
        alia_test_substrate_fixture_prepare_refresh_event(t->fixture, &t->ctx);
    }
    else
    {
        t->ctx.kernel.events = &t->input_traversal;
        t->ctx.kernel.refresh = false;
    }
    alia_test_substrate_fixture_reset_traversal(t->fixture, refresh);
    alia_stack_reset(&t->stack);
}

static void
substrate_fixture_destroy(substrate_fixture* t)
{
    if (!t)
        return;

    if (t->stack_buffer)
        aligned_free_portable(t->stack_buffer);

    if (t->fixture)
        alia_test_substrate_fixture_destroy(t->fixture);

    memset(t, 0, sizeof(*t));
}

// --------- tests ---------

static void
test_basic_block(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_field_use use1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use1.ptr != NULL);
    TEST_CHECK(use1.flags == INITIAL_USE);

    alia_substrate_field_use use2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use2.ptr != NULL);
    TEST_CHECK(((uint8_t*) use2.ptr - (uint8_t*) use1.ptr) == 256);
    TEST_CHECK(use2.flags == INITIAL_USE);

    alia_substrate_field_use use3 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use3.ptr != NULL);
    TEST_CHECK(((uint8_t*) use3.ptr - (uint8_t*) use2.ptr) == 256);
    TEST_CHECK(use3.flags == INITIAL_USE);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// Allocate memory for blocks, filled with a nonzero pattern, so that tests
// can check that the substrate zeroes it.
static void*
dirty_block_alloc(void* user_data, size_t size, size_t alignment)
{
    void* p = test_block_alloc(user_data, size, alignment);
    if (p)
        memset(p, 0xa5, size);
    return p;
}

// Check that none of the `size` bytes at `p` is nonzero.
static int
is_zeroed(void const* p, size_t size)
{
    uint8_t const* bytes = (uint8_t const*) p;
    for (size_t i = 0; i != size; ++i)
    {
        if (bytes[i] != 0)
            return 0;
    }
    return 1;
}

static void
test_new_fields_are_zeroed(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    // Replace the fixture with one whose allocator hands out dirty memory.
    alia_test_substrate_fixture_destroy(t.fixture);
    alia_general_allocator allocator
        = {.alloc = dirty_block_alloc,
           .free = test_block_free,
           .user_data = NULL};
    t.fixture = alia_test_substrate_fixture_create(allocator);
    TEST_ASSERT(t.fixture != NULL);
    t.ctx.kernel.substrate = alia_test_substrate_fixture_traversal(t.fixture);
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot = {0};

    // Discover the block twice, dirtying its fields each time, so that the
    // second discovery gets scratch memory that the first one used.
    for (int pass = 0; pass != 2; ++pass)
    {
        alia_test_substrate_fixture_reset_traversal(t.fixture, true);
        alia_stack_reset(&t.stack);
        alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
        alia_substrate_block_type_slot discovery_slot = {0};
        alia_substrate_begin_block(
            alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);
        alia_substrate_field_use a = use_bytes(alia_ctx_kernel(&t.ctx), 48u);
        alia_substrate_field_use b = use_bytes(alia_ctx_kernel(&t.ctx), 16u);
        TEST_ASSERT(a.flags == DISCOVERY_USE);
        TEST_CHECK(is_zeroed(a.ptr, 48u));
        TEST_CHECK(is_zeroed(b.ptr, 16u));
        memset(a.ptr, 0xff, 48u);
        memset(b.ptr, 0xff, 16u);
        alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
        slot = discovery_slot;
    }

    // A block of the discovered type comes from the dirty allocator.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_field_use a = use_bytes(alia_ctx_kernel(&t.ctx), 48u);
    alia_substrate_field_use b = use_bytes(alia_ctx_kernel(&t.ctx), 16u);
    TEST_ASSERT(a.flags == INITIAL_USE);
    TEST_CHECK(is_zeroed(a.ptr, 48u));
    TEST_CHECK(is_zeroed(b.ptr, 16u));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_basic_block_discovery(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    // Enter discovery mode by passing an empty slot.
    alia_substrate_block_type_slot discovery_slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);

    alia_substrate_field_use use1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use1.ptr != NULL);
    TEST_CHECK(use1.flags == DISCOVERY_USE);

    alia_substrate_field_use use2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use2.ptr != NULL);
    // In discovery, each field gets its own scratch memory, so fields aren't
    // laid out as they are in a block.
    TEST_CHECK(use2.ptr != use1.ptr);
    TEST_CHECK(use2.flags == DISCOVERY_USE);

    alia_substrate_field_use use3 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use3.ptr != NULL);
    TEST_CHECK(use3.ptr != use2.ptr);
    TEST_CHECK(use3.flags == DISCOVERY_USE);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    // Discovery recorded the block's type in its slot. The block header is
    // 16 bytes.
    TEST_ASSERT(!alia_substrate_block_needs_discovery(&discovery_slot));
    TEST_CHECK(
        alia_test_substrate_block_type_size(discovery_slot.type_bits)
        == 768u + 16u);
    TEST_CHECK(
        alia_test_substrate_block_type_align(discovery_slot.type_bits) == 16u);

    // Now initialize a block of the discovered type.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);

    alia_substrate_field_use init1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(init1.ptr != NULL);
    TEST_CHECK(init1.flags == INITIAL_USE);

    alia_substrate_field_use init2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(init2.ptr != NULL);
    TEST_CHECK(((uint8_t*) init2.ptr - (uint8_t*) init1.ptr) == 256);
    TEST_CHECK(init2.flags == INITIAL_USE);

    alia_substrate_field_use init3 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(init3.ptr != NULL);
    TEST_CHECK(((uint8_t*) init3.ptr - (uint8_t*) init2.ptr) == 256);
    TEST_CHECK(init3.flags == INITIAL_USE);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_use_mount_point(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_mount_point* child
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);

    // Allocate inside the child.
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);
    alia_substrate_field_use use1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use1.ptr != NULL);
    TEST_CHECK(use1.flags == INITIAL_USE);

    alia_substrate_field_use use2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use2.ptr != NULL);
    TEST_CHECK(((uint8_t*) use2.ptr - (uint8_t*) use1.ptr) == 256);
    TEST_CHECK(use2.flags == INITIAL_USE);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_destructors(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u);

    test_state state;
    memset(&state, 0, sizeof(state));
    state.count = 0;

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    // Root objects 1 and 2.
    alia_substrate_field_use r1 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(r1.ptr != NULL);
    TEST_CHECK(r1.flags == INITIAL_USE);
    ((test_object*) r1.ptr)->state = &state;
    ((test_object*) r1.ptr)->id = 1;

    alia_substrate_field_use r2 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(r2.ptr != NULL);
    TEST_CHECK(r2.flags == INITIAL_USE);
    ((test_object*) r2.ptr)->state = &state;
    ((test_object*) r2.ptr)->id = 2;

    // Child block.
    alia_substrate_mount_point* child
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    alia_substrate_field_use c1 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(c1.ptr != NULL);
    TEST_CHECK(c1.flags == INITIAL_USE);
    ((test_object*) c1.ptr)->state = &state;
    ((test_object*) c1.ptr)->id = 3;

    alia_substrate_field_use c2 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(c2.ptr != NULL);
    TEST_CHECK(c2.flags == INITIAL_USE);
    ((test_object*) c2.ptr)->state = &state;
    ((test_object*) c2.ptr)->id = 4;

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    // Back to root: objects 5 and 6.
    alia_substrate_field_use r3 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(r3.ptr != NULL);
    TEST_CHECK(r3.flags == INITIAL_USE);
    ((test_object*) r3.ptr)->state = &state;
    ((test_object*) r3.ptr)->id = 5;

    alia_substrate_field_use r4 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(r4.ptr != NULL);
    TEST_CHECK(r4.flags == INITIAL_USE);
    ((test_object*) r4.ptr)->state = &state;
    ((test_object*) r4.ptr)->id = 6;

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    // Destructors should not run until we cleanup the block.
    TEST_CHECK(state.count == 0);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);

    TEST_CHECK(state.count == 6);
    TEST_CHECK(state.ids[0] == 6);
    TEST_CHECK(state.ids[1] == 5);
    TEST_CHECK(state.ids[2] == 4);
    TEST_CHECK(state.ids[3] == 3);
    TEST_CHECK(state.ids[4] == 2);
    TEST_CHECK(state.ids[5] == 1);

    substrate_fixture_destroy(&t);
}

static void
test_substrate_deactivate_mount_point(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u);

    test_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_mount_point* child;
    void* child_obj_ptr;

    // First traversal: create a child block with cached data.
    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    child = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    alia_substrate_field_use c1 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(c1.ptr != NULL);
    TEST_CHECK(c1.flags == INITIAL_USE);
    child_obj_ptr = c1.ptr;
    ((test_object*) c1.ptr)->state = &state;
    ((test_object*) c1.ptr)->id = 1;
    ((test_object*) c1.ptr)->cached_value = 42;

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(state.clear_cache_count == 0);
    TEST_CHECK(state.count == 0);

    // Deactivate the child block: cached data should be cleared, but the block
    // is retained for possible reactivation.
    alia_substrate_deactivate_mount_point(
        alia_test_substrate_fixture_system(t.fixture), child);
    TEST_CHECK(state.clear_cache_count == 1);
    TEST_CHECK(state.clear_cache_ids[0] == 1);
    TEST_CHECK(state.count == 0);
    TEST_CHECK(((test_object*) child_obj_ptr)->cached_value == 0);

    // Second traversal: the block is reused, so its fields aren't new, but
    // their uses report that deactivating it cleared its caches.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_mount_point* child2
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child2 == child);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    alia_substrate_field_use c2 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(c2.ptr != NULL);
    TEST_CHECK(c2.ptr == child_obj_ptr);
    TEST_CHECK(c2.flags == ALIA_SUBSTRATE_CACHE_CLEARED);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    // Full cleanup should still run destroy callbacks.
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.count == 1);
    TEST_CHECK(state.ids[0] == 1);

    substrate_fixture_destroy(&t);
}

static uint64_t
test_u64_from_id(alia_id_view id)
{
    TEST_ASSERT(id.type_id == ALIA_ID_TYPE_U64);
    uint64_t value;
    memcpy(&value, id.payload.inline_data, sizeof(value));
    return value;
}

// Capture the path to `object` (in the current block) in `*path`, releasing
// whatever it held.
static void
capture_path(alia_kernel_context* ctx, void* object, alia_captured_id* path)
{
    alia_general_allocator const allocator = {
        .alloc = test_block_alloc, .free = test_block_free, .user_data = NULL};
    alia_captured_id_release(path, &allocator);
    alia_captured_id_capture(
        path, alia_substrate_path_for_object(ctx, object), &allocator);
}

// Release a path that `capture_path` captured.
static void
release_path(alia_captured_id* path)
{
    alia_general_allocator const allocator = {
        .alloc = test_block_alloc, .free = test_block_free, .user_data = NULL};
    alia_captured_id_release(path, &allocator);
}

static void
test_substrate_path_for_object_flat(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_field_use use1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    alia_substrate_field_use use2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use1.ptr != NULL);
    TEST_ASSERT(use2.ptr != NULL);

    alia_id_view path1a
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use1.ptr);
    alia_id_view path1b
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use1.ptr);
    alia_id_view path2
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use2.ptr);

    TEST_CHECK(!alia_id_is_null(path1a));
    TEST_CHECK(path1a.type_id == ALIA_ID_TYPE_U64);
    TEST_CHECK(alia_id_equal(path1a, path1b));
    TEST_CHECK(alia_id_hash(path1a) == alia_id_hash(path1b));
    TEST_CHECK(!alia_id_equal(path1a, path2));
    TEST_CHECK(test_u64_from_id(path1a) == 16u);
    TEST_CHECK(test_u64_from_id(path2) == 272u);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_path_for_object_nested(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_mount_point* child
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);
    alia_substrate_field_use use = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use.ptr != NULL);

    alia_id_view path
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use.ptr);
    TEST_CHECK(path.type_id == ALIA_ID_TYPE_PAIR);
    TEST_CHECK(
        test_u64_from_id(alia_id_pair_right(path))
        == (uint64_t) ((uint8_t*) use.ptr - (uint8_t*) child->block));
    TEST_CHECK(alia_id_pair_left(path).type_id == ALIA_ID_TYPE_U64);
    TEST_CHECK(
        test_u64_from_id(alia_id_pair_left(path))
        != test_u64_from_id(alia_id_pair_right(path)));

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_path_for_object_stable_normal_pass(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_field_use init_use
        = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(init_use.ptr != NULL);
    TEST_CHECK(init_use.flags == INITIAL_USE);
    alia_id_view init_path = alia_substrate_path_for_object(
        alia_ctx_kernel(&t.ctx), init_use.ptr);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_field_use normal_use
        = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(normal_use.ptr != NULL);
    TEST_CHECK(normal_use.flags == SUBSEQUENT_USE);
    alia_id_view normal_path = alia_substrate_path_for_object(
        alia_ctx_kernel(&t.ctx), normal_use.ptr);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(alia_id_equal(init_path, normal_path));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_path_for_object_discovery(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_block_type_slot discovery_slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);

    alia_substrate_field_use use = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use.ptr != NULL);
    TEST_CHECK(alia_id_is_null(
        alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use.ptr)));

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_path_for_object_under_discovery(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    // A block whose type is known is created for real inside a block that's
    // being discovered, but it's discarded with it, so it has no path either.
    alia_substrate_block_type_slot discovery_slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);
    alia_substrate_mount_point* child
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    alia_substrate_field_use use = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use.ptr != NULL);
    TEST_CHECK(alia_id_is_null(
        alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use.ptr)));

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_path_capture_smoke(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_mount_point* child
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);
    alia_substrate_field_use use = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use.ptr != NULL);

    alia_id_view path
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use.ptr);
    TEST_ASSERT(alia_id_storage_size(path) > 0);
    alia_general_allocator const allocator = {
        .alloc = test_block_alloc, .free = test_block_free, .user_data = NULL};
    int const allocations = live_allocations;
    alia_captured_id captured = alia_captured_id_null();
    alia_captured_id_capture(&captured, path, &allocator);
    TEST_CHECK(live_allocations == allocations + 1);
    TEST_CHECK(alia_id_equal(captured.view, path));
    alia_captured_id_release(&captured, &allocator);
    TEST_CHECK(alia_captured_id_is_null(&captured));
    TEST_CHECK(live_allocations == allocations);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_generations(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot
        = layout_slot_with_fields(1024u, 16u, 2);

    alia_instance_id previous_id = ALIA_INSTANCE_ID_NONE;
    for (int i = 0; i < 2; ++i)
    {
        alia_test_substrate_fixture_reset_traversal(t.fixture, true);
        alia_stack_reset(&t.stack);

        alia_substrate_begin_block(
            alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
        alia_substrate_field_use use
            = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
        alia_instance_id const id
            = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);

        TEST_ASSERT(use.ptr != NULL);
        TEST_CHECK(use.flags == INITIAL_USE);
        TEST_CHECK(alia_instance_id_is_valid(id));
        TEST_CHECK(!alia_instance_id_equal(id, previous_id));
        previous_id = id;

        alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    substrate_fixture_destroy(&t);
}

static void
test_substrate_use_consecutive_ids(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot
        = layout_slot_with_fields(1024u, 16u, 5);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_instance_id const single
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_CHECK(alia_instance_id_is_valid(single));

    // IDs within a block are handed out consecutively.
    for (uint32_t i = 1; i != 5; ++i)
    {
        TEST_CHECK(alia_instance_id_equal(
            alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE),
            alia_instance_id_at(single, i)));
    }

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_id_pool_commit(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_instance_id_pool* pool
        = alia_test_substrate_fixture_instance_ids(t.fixture);
    alia_instance_id const pool_before = pool->next;

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot
        = layout_slot_with_fields(1024u, 16u, 3);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    // The pool is carved from the type's ID count when the block is created.
    TEST_CHECK(alia_instance_id_equal(
        pool->next, alia_instance_id_at(pool_before, 3)));

    alia_instance_id const first
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_instance_id const second
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    (void) alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_CHECK(alia_instance_id_equal(first, pool_before));
    TEST_CHECK(alia_instance_id_equal(second, alia_instance_id_at(first, 1)));

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(alia_instance_id_equal(
        pool->next, alia_instance_id_at(pool_before, 3)));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_id_ranges_unique_across_blocks(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_instance_id_pool* pool
        = alia_test_substrate_fixture_instance_ids(t.fixture);
    alia_instance_id const pool_start = pool->next;

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot root_slot
        = layout_slot_with_fields(2048u, 16u, 2);
    alia_substrate_block_type_slot child_a_slot
        = layout_slot_with_fields(512u, 16u, 2);
    alia_substrate_block_type_slot child_b_slot
        = layout_slot_with_fields(512u, 16u, 1);

    // First pass: create the root block (whose two mount points take the first
    // two IDs) so the next pass can create sibling children under an existing
    // root. (Every pass through the root uses the same mount points.)
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_slot, NO_SITE);
    alia_substrate_mount_point* child_a
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_mount_point* child_b
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    TEST_CHECK(alia_instance_id_equal(
        pool->next, alia_instance_id_at(pool_start, 2)));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE)
        == child_a);
    TEST_CHECK(
        alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE)
        == child_b);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child_a, &child_a_slot, NO_SITE);
    alia_instance_id const child_a_base
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    (void) alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child_b, &child_b_slot, NO_SITE);
    alia_instance_id const child_b_id
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(alia_instance_id_equal(
        child_a_base, alia_instance_id_at(pool_start, 2)));
    TEST_CHECK(alia_instance_id_equal(
        child_b_id, alia_instance_id_at(child_a_base, 2)));
    TEST_CHECK(alia_instance_id_equal(
        pool->next, alia_instance_id_at(pool_start, 5)));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_ids_stable_on_normal_pass(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_instance_id_pool* pool
        = alia_test_substrate_fixture_instance_ids(t.fixture);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot slot
        = layout_slot_with_fields(1024u, 16u, 3);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_instance_id const init_a
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_instance_id const init_b
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    (void) alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_instance_id const pool_after_init = pool->next;

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_instance_id const normal_a
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_instance_id const normal_b
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    (void) alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(alia_instance_id_equal(normal_a, init_a));
    TEST_CHECK(alia_instance_id_equal(normal_b, init_b));
    TEST_CHECK(alia_instance_id_equal(pool->next, pool_after_init));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_ids_discovery_does_not_carve_pool(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_instance_id_pool* pool
        = alia_test_substrate_fixture_instance_ids(t.fixture);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot seed_slot
        = layout_slot_with_fields(256u, 16u, 1);

    // Advance the real pool so that the new blocks' IDs are visibly distinct
    // from the start of the pool.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &seed_slot, NO_SITE);
    (void) alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);

    alia_instance_id const pool_before = pool->next;
    TEST_CHECK(pool_before.value > 1);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_block_type_slot discovery_slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);

    alia_instance_id const disc_a
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_instance_id const disc_b
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    (void) alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_CHECK(alia_instance_id_is_valid(disc_a));
    TEST_CHECK(alia_instance_id_equal(disc_b, alia_instance_id_at(disc_a, 1)));

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    TEST_CHECK(
        alia_test_substrate_block_type_id_count(discovery_slot.type_bits)
        == 3);
    TEST_CHECK(alia_instance_id_equal(pool->next, pool_before));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);
    alia_instance_id const init_a
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_instance_id const init_b
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    (void) alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(alia_instance_id_equal(init_a, pool_before));
    TEST_CHECK(alia_instance_id_equal(init_b, alia_instance_id_at(init_a, 1)));
    TEST_CHECK(alia_instance_id_equal(
        pool->next, alia_instance_id_at(pool_before, 3)));
    TEST_CHECK(!alia_instance_id_equal(disc_a, init_a));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// --------- key scope tests ---------

// slot for the keyed blocks that `keyed_visit_object` visits
static alia_substrate_block_type_slot keyed_block_slot = {0};

typedef struct keyed_visit_state
{
    test_state destroy_state;
    // the objects that were initialized, in order
    void* ptrs[8];
    int ptr_count;
    // the object that the most recent visit to each key (below 16) returned
    void* visited[16];
    // whether to capture the paths to the visited objects
    bool track_paths;
    // the path to the object that the most recent visit to each key (below
    // 16) returned, if `track_paths` is set
    alia_captured_id paths[16];
} keyed_visit_state;

static void*
keyed_visit_object(
    substrate_fixture* t,
    alia_substrate_key_scope* scope,
    uint64_t key,
    keyed_visit_state* state,
    int object_id)
{
    ensure_layout_slot(&keyed_block_slot, 512u, 16u, LAYOUT_MAX_FIELDS);
    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(&t->ctx),
        scope,
        alia_id_make_u64(key),
        &keyed_block_slot,
        NO_SITE);
    alia_substrate_field_use use = alia_substrate_use(
        alia_ctx_kernel(&t->ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(use.ptr != NULL);
    test_object* obj = (test_object*) use.ptr;
    if (alia_substrate_field_is_new(use))
    {
        obj->state = &state->destroy_state;
        obj->id = object_id;
        obj->cached_value = 0;
        if (state->ptr_count < 8)
            state->ptrs[state->ptr_count++] = use.ptr;
    }
    if (key < 16)
    {
        state->visited[key] = use.ptr;
        if (state->track_paths)
        {
            capture_path(
                alia_ctx_kernel(&t->ctx), use.ptr, &state->paths[key]);
        }
    }
    return use.ptr;
}

static void
keyed_visit_end(substrate_fixture* t)
{
    alia_substrate_end_keyed_block(alia_ctx_kernel(&t->ctx));
}

static uint32_t
find_named_field(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    char const* name);

// Check that the key scope in `block` (which must have only one) lists exactly
// `keys`, in that order. This must be called between passes.
static void
check_scope_keys(
    substrate_fixture* t,
    alia_substrate_block const* block,
    uint64_t const* keys,
    uint32_t count)
{
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t->fixture);
    TEST_ASSERT(block != NULL);
    uint32_t const index
        = find_named_field(system, block, "substrate_key_scope");
    alia_substrate_child_info children[8];
    uint32_t const listed
        = alia_substrate_list_children(system, block, index, 0, children, 8);
    TEST_CHECK(listed == count);
    TEST_MSG("listed %u keys, expected %u", listed, count);
    for (uint32_t i = 0; i != listed && i != count; ++i)
    {
        TEST_CHECK(test_u64_from_id(children[i].key) == keys[i]);
        TEST_MSG(
            "key %u is %u, expected %u",
            i,
            (unsigned) test_u64_from_id(children[i].key),
            (unsigned) keys[i]);
    }
}

// Finish the current traversal (which must be a refresh) and sweep the keys
// that it didn't visit, as the UI system does.
static void
finish_refresh(substrate_fixture* t)
{
    alia_test_substrate_fixture_finish_traversal(t->fixture);
    alia_substrate_sweep_system(
        alia_test_substrate_fixture_system(t->fixture));
}

// Visit `keys` in a key scope of `space` that has `policy`.
static void
run_keyed_pass_with(
    substrate_fixture* t,
    alia_instance_id space,
    alia_substrate_retention_policy policy,
    keyed_visit_state* state,
    uint64_t const* keys,
    size_t key_count)
{
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        alia_ctx_kernel(&t->ctx), space, policy, NO_SITE);
    for (size_t i = 0; i < key_count; ++i)
    {
        keyed_visit_object(t, scope, keys[i], state, (int) keys[i]);
        keyed_visit_end(t);
    }
    alia_substrate_end_key_scope(alia_ctx_kernel(&t->ctx), scope);
}

// Visit `keys` in a key scope of `space` that retains none of its blocks.
static void
run_keyed_pass(
    substrate_fixture* t,
    alia_instance_id space,
    keyed_visit_state* state,
    uint64_t const* keys,
    size_t key_count)
{
    run_keyed_pass_with(
        t, space, ALIA_SUBSTRATE_RETAIN_NONE, state, keys, key_count);
}

static void
test_keyed_block_basic(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot root_block_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_instance_id const space
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);

    uint64_t keys[] = {1u, 2u};
    run_keyed_pass(&t, space, &state, keys, 2);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(alia_instance_id_equal(
        alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE), space));
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        alia_ctx_kernel(&t.ctx), space, ALIA_SUBSTRATE_RETAIN_NONE, NO_SITE);
    void* p1 = keyed_visit_object(&t, scope, 1u, &state, 1);
    keyed_visit_end(&t);
    void* p2 = keyed_visit_object(&t, scope, 2u, &state, 2);
    keyed_visit_end(&t);
    alia_substrate_end_key_scope(alia_ctx_kernel(&t.ctx), scope);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(p1 == state.ptrs[0]);
    TEST_CHECK(p2 == state.ptrs[1]);
    TEST_CHECK(state.destroy_state.count == 0);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_reorder(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot root_block_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_instance_id const space
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    uint64_t pass1[] = {2u, 1u};
    run_keyed_pass(&t, space, &state, pass1, 2);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(alia_instance_id_equal(
        alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE), space));
    uint64_t pass2[] = {1u, 2u};
    run_keyed_pass(&t, space, &state, pass2, 2);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(state.ptr_count == 2);
    TEST_CHECK(state.destroy_state.count == 0);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_sweep_stale(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot root_block_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_instance_id const space
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    uint64_t pass1[] = {1u, 2u, 3u};
    run_keyed_pass(&t, space, &state, pass1, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(alia_instance_id_equal(
        alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE), space));
    uint64_t pass2[] = {1u, 2u};
    run_keyed_pass(&t, space, &state, pass2, 2);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    finish_refresh(&t);

    TEST_CHECK(state.destroy_state.count == 1);
    TEST_CHECK(state.destroy_state.ids[0] == 3);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// Run a refresh pass in which the root block holds a key space and a scope
// of it that retains all of its blocks and visits `keys`. If `marked` isn't
// zero, delete that key while the scope is open. Then finish the traversal
// and sweep, as the UI system does.
static void
run_retain_all_pass(
    substrate_fixture* t,
    alia_substrate_block_type_slot* root_slot,
    keyed_visit_state* state,
    uint64_t const* keys,
    size_t key_count,
    uint64_t marked)
{
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);

    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        root_slot,
        NO_SITE);
    alia_instance_id const space = alia_substrate_use_id(kernel, NO_SITE);
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        kernel, space, ALIA_SUBSTRATE_RETAIN_ALL, NO_SITE);
    for (size_t i = 0; i < key_count; ++i)
    {
        keyed_visit_object(t, scope, keys[i], state, (int) keys[i]);
        keyed_visit_end(t);
    }
    if (marked != 0)
        alia_substrate_delete_key(kernel, space, alia_id_make_u64(marked));
    alia_substrate_end_key_scope(kernel, scope);
    alia_substrate_end_block(kernel);

    finish_refresh(t);
}

// Get the key space of the scope that `run_retain_all_pass` uses.
static alia_instance_id
retain_all_space(substrate_fixture* t)
{
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t->fixture);
    alia_substrate_block const* root = alia_substrate_root_block(system);
    TEST_ASSERT(root != NULL);
    alia_substrate_field_info field;
    alia_substrate_get_field_info(
        system, root, find_named_field(system, root, "instance_id"), &field);
    return field.id;
}

static void
test_keyed_scope_retains_all(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot root_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    uint64_t const all[] = {1u, 2u, 3u};
    uint64_t const some[] = {1u, 2u};

    // A key that the scope stops visiting is retained, and it comes back with
    // its block. The scope lists it after the keys that it visited.
    run_retain_all_pass(&t, &root_slot, &state, all, 3, 0);
    void* const block3 = state.visited[3];
    run_retain_all_pass(&t, &root_slot, &state, some, 2, 0);
    TEST_CHECK(state.destroy_state.count == 0);
    check_scope_keys(
        &t,
        alia_substrate_root_block(
            alia_test_substrate_fixture_system(t.fixture)),
        all,
        3);
    // The walk reports the scope's key space, and that it retains one block.
    {
        alia_substrate_system* system
            = alia_test_substrate_fixture_system(t.fixture);
        alia_substrate_block const* root = alia_substrate_root_block(system);
        alia_substrate_field_info field;
        alia_substrate_get_field_info(
            system,
            root,
            find_named_field(system, root, "substrate_key_scope"),
            &field);
        TEST_CHECK(field.kind == ALIA_SUBSTRATE_FIELD_KEY_SCOPE);
        TEST_CHECK(alia_instance_id_equal(field.space, retain_all_space(&t)));
        TEST_CHECK(field.retained_count == 1);
    }
    run_retain_all_pass(&t, &root_slot, &state, all, 3, 0);
    TEST_CHECK(state.destroy_state.count == 0);
    TEST_CHECK(state.visited[3] == block3);
    TEST_CHECK(state.ptr_count == 3);

    // Deleting a key that the scope retains destroys its block right away.
    run_retain_all_pass(&t, &root_slot, &state, some, 2, 0);
    TEST_CHECK(state.destroy_state.count == 0);
    alia_substrate_delete_key(
        alia_ctx_kernel(&t.ctx), retain_all_space(&t), alia_id_make_u64(3u));
    TEST_CHECK(state.destroy_state.count == 1);
    TEST_CHECK(state.destroy_state.ids[0] == 3);
    run_retain_all_pass(&t, &root_slot, &state, some, 2, 0);
    TEST_CHECK(state.destroy_state.count == 1);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.destroy_state.count == 3);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_marked_while_visited_is_collected_once_stale(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot root_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    uint64_t const both[] = {5u, 6u};

    // Key 5 is marked in a pass that visits it. Marking it doesn't make it
    // collectible while it's still visited, in that pass or the next.
    run_retain_all_pass(&t, &root_slot, &state, both, 2, 5u);
    TEST_CHECK(state.destroy_state.count == 0);
    void* const block5 = state.visited[5];
    run_retain_all_pass(&t, &root_slot, &state, both, 2, 0);
    TEST_CHECK(state.destroy_state.count == 0);
    TEST_CHECK(state.visited[5] == block5);
    TEST_CHECK(state.ptr_count == 2);

    // Once neither key is visited, the first sweep collects key 5, but not
    // key 6, which isn't marked.
    run_retain_all_pass(&t, &root_slot, &state, NULL, 0, 0);
    TEST_CHECK(state.destroy_state.count == 1);
    TEST_CHECK(state.destroy_state.ids[0] == 5);
    run_retain_all_pass(&t, &root_slot, &state, NULL, 0, 0);
    TEST_CHECK(state.destroy_state.count == 1);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.destroy_state.count == 2);
    TEST_CHECK(state.destroy_state.ids[1] == 6);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_nested_scopes(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot root_block_slot = layout_slot(4096u, 16u);
    alia_substrate_block_type_slot outer_keyed_slot = layout_slot(512u, 16u);
    keyed_visit_state outer_state;
    keyed_visit_state inner_state;
    memset(&outer_state, 0, sizeof(outer_state));
    memset(&inner_state, 0, sizeof(inner_state));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_instance_id const outer_space
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_key_scope* outer = alia_substrate_begin_key_scope(
        alia_ctx_kernel(&t.ctx),
        outer_space,
        ALIA_SUBSTRATE_RETAIN_NONE,
        NO_SITE);
    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(&t.ctx),
        outer,
        alia_id_make_u64(1u),
        &outer_keyed_slot,
        NO_SITE);
    alia_instance_id const inner_space
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_key_scope* inner = alia_substrate_begin_key_scope(
        alia_ctx_kernel(&t.ctx),
        inner_space,
        ALIA_SUBSTRATE_RETAIN_NONE,
        NO_SITE);
    void* inner_ptr = keyed_visit_object(&t, inner, 1u, &inner_state, 101);
    keyed_visit_end(&t);
    alia_substrate_end_key_scope(alia_ctx_kernel(&t.ctx), inner);
    alia_substrate_field_use outer_use = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_memory_type, NO_SITE);
    TEST_ASSERT(outer_use.ptr != NULL);
    void* outer_ptr = outer_use.ptr;
    test_object* outer_obj = (test_object*) outer_use.ptr;
    if (alia_substrate_field_is_new(outer_use))
    {
        outer_obj->state = &outer_state.destroy_state;
        outer_obj->id = 1;
        outer_state.ptrs[outer_state.ptr_count++] = outer_use.ptr;
    }
    alia_substrate_end_keyed_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_key_scope(alia_ctx_kernel(&t.ctx), outer);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(outer_ptr != inner_ptr);
    TEST_CHECK(outer_state.ptr_count == 1);
    TEST_CHECK(inner_state.ptr_count == 1);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// Run a refresh pass in which two scopes that share a key space visit
// `a_keys` and then `b_keys`, and then sweep.
static void
run_two_scope_pass(
    substrate_fixture* t,
    alia_substrate_block_type_slot* root_slot,
    keyed_visit_state* state,
    uint64_t const* a_keys,
    size_t a_count,
    uint64_t const* b_keys,
    size_t b_count)
{
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);

    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        root_slot,
        NO_SITE);
    alia_instance_id const space = alia_substrate_use_id(kernel, NO_SITE);
    run_keyed_pass(t, space, state, a_keys, a_count);
    run_keyed_pass(t, space, state, b_keys, b_count);
    alia_substrate_end_block(kernel);
    finish_refresh(t);
}

static void
test_keyed_block_moves_between_scopes(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot root_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    uint64_t const a_both[] = {1u, 2u};
    uint64_t const a_one[] = {1u};
    uint64_t const b_three[] = {3u};
    uint64_t const b_both[] = {2u, 3u};

    run_two_scope_pass(&t, &root_slot, &state, a_both, 2, b_three, 1);
    TEST_CHECK(state.ptr_count == 3);
    void* const block2 = state.visited[2];
    TEST_CHECK(block2 == state.ptrs[1]);

    // Key 2 moves to the second scope, which comes later in the pass. Its
    // first scope doesn't visit it, but the refresh does, so the sweep leaves
    // it alone. The visit finds the same object.
    state.visited[2] = NULL;
    run_two_scope_pass(&t, &root_slot, &state, a_one, 1, b_both, 2);
    TEST_CHECK(state.ptr_count == 3);
    TEST_CHECK(state.destroy_state.count == 0);
    TEST_CHECK(state.visited[2] == block2);

    // It moves back to the first scope.
    state.visited[2] = NULL;
    run_two_scope_pass(&t, &root_slot, &state, a_both, 2, b_three, 1);
    TEST_CHECK(state.ptr_count == 3);
    TEST_CHECK(state.destroy_state.count == 0);
    TEST_CHECK(state.visited[2] == block2);

    // Once neither scope visits it, it's swept.
    run_two_scope_pass(&t, &root_slot, &state, a_one, 1, b_three, 1);
    TEST_CHECK(state.destroy_state.count == 1);
    TEST_CHECK(state.destroy_state.ids[0] == 2);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.destroy_state.count == 3);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_paths(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot root_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));
    state.track_paths = true;

    uint64_t const a_both[] = {1u, 2u};
    uint64_t const a_one[] = {1u};
    uint64_t const b_three[] = {3u};
    uint64_t const b_both[] = {2u, 3u};

    // Keyed blocks in the same scope, or in another scope of the same space,
    // have paths of their own.
    run_two_scope_pass(&t, &root_slot, &state, a_both, 2, b_three, 1);
    TEST_CHECK(!alia_id_is_null(state.paths[1].view));
    TEST_CHECK(!alia_id_equal(state.paths[1].view, state.paths[2].view));
    TEST_CHECK(!alia_id_equal(state.paths[2].view, state.paths[3].view));
    TEST_CHECK(!alia_id_equal(state.paths[1].view, state.paths[3].view));

    // A path goes through the key space rather than the scope, so a key that
    // moves to the other scope keeps its path.
    alia_captured_id before = alia_captured_id_null();
    alia_general_allocator const allocator = {
        .alloc = test_block_alloc, .free = test_block_free, .user_data = NULL};
    alia_captured_id_capture(&before, state.paths[2].view, &allocator);
    release_path(&state.paths[2]);
    run_two_scope_pass(&t, &root_slot, &state, a_one, 1, b_both, 2);
    TEST_CHECK(alia_id_equal(state.paths[2].view, before.view));
    alia_captured_id_release(&before, &allocator);

    for (int i = 0; i != 16; ++i)
        release_path(&state.paths[i]);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// Run a refresh pass with a key space in the root block and a scope of it
// that visits `keys` in a child block, which is only entered if `enter` is
// true. Then sweep.
static alia_substrate_mount_point*
run_child_scope_pass(
    substrate_fixture* t,
    alia_substrate_block_type_slot* root_slot,
    alia_substrate_block_type_slot* child_slot,
    keyed_visit_state* state,
    bool enter,
    uint64_t const* keys,
    size_t key_count)
{
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);

    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        root_slot,
        NO_SITE);
    alia_instance_id const space = alia_substrate_use_id(kernel, NO_SITE);
    alia_substrate_mount_point* child
        = alia_substrate_use_mount_point(kernel, NO_SITE);
    if (enter)
    {
        alia_substrate_begin_block(kernel, child, child_slot, NO_SITE);
        run_keyed_pass(t, space, state, keys, key_count);
        alia_substrate_end_block(kernel);
    }
    alia_substrate_end_block(kernel);
    finish_refresh(t);
    return child;
}

static void
test_keyed_scope_lifetime_follows_its_block(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    alia_substrate_block_type_slot root_slot = layout_slot(4096u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));
    uint64_t const keys[] = {1u, 2u};

    alia_substrate_mount_point* child = run_child_scope_pass(
        &t, &root_slot, &child_slot, &state, true, keys, 2);
    TEST_CHECK(state.ptr_count == 2);

    // Deactivating the scope's block deactivates the blocks that it owns,
    // even though their key space is declared outside it.
    alia_substrate_deactivate_mount_point(system, child);
    TEST_CHECK(state.destroy_state.clear_cache_count == 2);
    TEST_CHECK(state.destroy_state.count == 0);

    // While the scope doesn't run, the sweep leaves its keys alone.
    run_child_scope_pass(&t, &root_slot, &child_slot, &state, false, keys, 0);
    TEST_CHECK(state.destroy_state.count == 0);

    // When it runs again, it finds the same blocks.
    run_child_scope_pass(&t, &root_slot, &child_slot, &state, true, keys, 2);
    TEST_CHECK(state.ptr_count == 2);
    TEST_CHECK(state.destroy_state.count == 0);

    // Destroying the scope's block destroys them, and their keys can be
    // visited again.
    alia_substrate_reset_mount_point(system, child);
    TEST_CHECK(state.destroy_state.count == 2);
    run_child_scope_pass(&t, &root_slot, &child_slot, &state, true, keys, 2);
    TEST_CHECK(state.ptr_count == 4);
    TEST_CHECK(state.destroy_state.count == 2);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.destroy_state.count == 4);
    substrate_fixture_destroy(&t);
}

// slot for the outer keyed blocks of `run_nested_scope_pass`
static alia_substrate_block_type_slot outer_scope_block_slot = {0};

// Run a refresh pass with a key space and a scope of it in the root block. If
// `outer` is true, the scope visits key 1, whose block opens another scope of
// the same space that visits `inner_keys`. Then finish the traversal and, if
// `sweep` is true, sweep.
static void
run_nested_scope_pass(
    substrate_fixture* t,
    alia_substrate_block_type_slot* root_slot,
    keyed_visit_state* state,
    bool outer,
    uint64_t const* inner_keys,
    size_t inner_count,
    bool sweep)
{
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);

    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        root_slot,
        NO_SITE);
    alia_instance_id const space = alia_substrate_use_id(kernel, NO_SITE);
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        kernel, space, ALIA_SUBSTRATE_RETAIN_NONE, NO_SITE);
    if (outer)
    {
        ensure_layout_slot(
            &outer_scope_block_slot, 512u, 16u, LAYOUT_MAX_FIELDS);
        alia_substrate_begin_keyed_block(
            kernel,
            scope,
            alia_id_make_u64(1u),
            &outer_scope_block_slot,
            NO_SITE);
        run_keyed_pass(t, space, state, inner_keys, inner_count);
        alia_substrate_end_keyed_block(kernel);
    }
    alia_substrate_end_key_scope(kernel, scope);
    alia_substrate_end_block(kernel);

    alia_test_substrate_fixture_finish_traversal(t->fixture);
    if (sweep)
    {
        alia_substrate_sweep_system(
            alia_test_substrate_fixture_system(t->fixture));
    }
}

static void
test_keyed_scope_nested_in_its_own_space(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot root_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));
    uint64_t const inner_keys[] = {10u, 11u};

    run_nested_scope_pass(&t, &root_slot, &state, true, inner_keys, 2, true);
    run_nested_scope_pass(&t, &root_slot, &state, true, inner_keys, 2, true);
    TEST_CHECK(state.ptr_count == 2);
    TEST_CHECK(state.destroy_state.count == 0);

    // Sweeping key 1 destroys its block, and with it the scope that owns
    // keys 10 and 11 (which the sweep doesn't look at, since the refresh
    // didn't traverse their scope).
    run_nested_scope_pass(&t, &root_slot, &state, false, NULL, 0, true);
    TEST_CHECK(state.destroy_state.count == 2);

    // Key 1 is visited again, and its scope visits keys 10 and 11 again.
    run_nested_scope_pass(&t, &root_slot, &state, true, inner_keys, 2, true);
    TEST_CHECK(state.ptr_count == 4);
    TEST_CHECK(state.destroy_state.count == 2);

    // A refresh that isn't swept stops visiting keys 10 and 11, and the next
    // one stops visiting key 1. Only the most recent refresh is swept, but
    // destroying key 1's block destroys the scope that owns keys 10 and 11,
    // so each is destroyed exactly once.
    run_nested_scope_pass(&t, &root_slot, &state, true, NULL, 0, false);
    TEST_CHECK(state.destroy_state.count == 2);
    run_nested_scope_pass(&t, &root_slot, &state, false, NULL, 0, true);
    TEST_CHECK(state.destroy_state.count == 4);
    TEST_CHECK(
        (state.destroy_state.ids[2] == 10 && state.destroy_state.ids[3] == 11)
        || (state.destroy_state.ids[2] == 11
            && state.destroy_state.ids[3] == 10));

    // Destroying the root block destroys the outer scope, then key 1's block
    // and the scope in it, so each entry is freed once.
    run_nested_scope_pass(&t, &root_slot, &state, true, inner_keys, 2, true);
    TEST_CHECK(state.ptr_count == 6);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.destroy_state.count == 6);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_input_pass(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot root_block_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    begin_traversal(&t, true);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_instance_id const space
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    uint64_t pass1[] = {1u, 2u, 3u};
    run_keyed_pass(&t, space, &state, pass1, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    begin_traversal(&t, false);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(alia_instance_id_equal(
        alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE), space));
    uint64_t subset[] = {1u, 2u};
    run_keyed_pass(&t, space, &state, subset, 2);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    // A pass that isn't a refresh has nothing to sweep.
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    alia_substrate_sweep_system(alia_test_substrate_fixture_system(t.fixture));
    TEST_CHECK(state.destroy_state.count == 0);

    begin_traversal(&t, true);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(alia_instance_id_equal(
        alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE), space));
    run_keyed_pass(&t, space, &state, subset, 2);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    finish_refresh(&t);
    TEST_CHECK(state.destroy_state.count == 1);
    TEST_CHECK(state.destroy_state.ids[0] == 3);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_input_pass_preserves_order(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_type_slot root_block_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    begin_traversal(&t, true);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_instance_id const space
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    uint64_t pass1[] = {1u, 2u, 3u};
    run_keyed_pass(&t, space, &state, pass1, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    check_scope_keys(&t, root->block, pass1, 3);

    // An input pass visits the keys in another order, but it doesn't change
    // the scope's order.
    begin_traversal(&t, false);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(alia_instance_id_equal(
        alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE), space));
    uint64_t scrambled[] = {3u, 1u, 2u};
    run_keyed_pass(&t, space, &state, scrambled, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    check_scope_keys(&t, root->block, pass1, 3);

    begin_traversal(&t, true);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(alia_instance_id_equal(
        alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE), space));
    run_keyed_pass(&t, space, &state, pass1, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    begin_traversal(&t, true);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(alia_instance_id_equal(
        alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE), space));
    uint64_t reordered[] = {3u, 1u, 2u};
    run_keyed_pass(&t, space, &state, reordered, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    // A refresh pass does reorder the scope.
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    check_scope_keys(&t, root->block, reordered, 3);

    TEST_CHECK(state.ptr_count == 3);
    TEST_CHECK(state.destroy_state.count == 0);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_key_scope_cache_clear_on_deactivate(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    alia_substrate_block_type_slot root_block_slot = layout_slot(4096u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_substrate_mount_point* child = NULL;
    void* keyed_ptrs[2];

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    child = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        alia_ctx_kernel(&t.ctx),
        ALIA_INSTANCE_ID_NONE,
        ALIA_SUBSTRATE_RETAIN_NONE,
        NO_SITE);

    keyed_ptrs[0] = keyed_visit_object(&t, scope, 1u, &state, 1);
    ((test_object*) keyed_ptrs[0])->cached_value = 42;
    keyed_visit_end(&t);

    keyed_ptrs[1] = keyed_visit_object(&t, scope, 2u, &state, 2);
    ((test_object*) keyed_ptrs[1])->cached_value = 99;
    keyed_visit_end(&t);

    alia_substrate_end_key_scope(alia_ctx_kernel(&t.ctx), scope);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(state.destroy_state.clear_cache_count == 0);
    TEST_CHECK(state.destroy_state.count == 0);

    alia_substrate_deactivate_mount_point(system, child);

    TEST_CHECK(state.destroy_state.clear_cache_count == 2);
    TEST_CHECK(
        (state.destroy_state.clear_cache_ids[0] == 1
         && state.destroy_state.clear_cache_ids[1] == 2)
        || (state.destroy_state.clear_cache_ids[0] == 2
            && state.destroy_state.clear_cache_ids[1] == 1));
    TEST_CHECK(state.destroy_state.count == 0);
    TEST_CHECK(((test_object*) keyed_ptrs[0])->cached_value == 0);
    TEST_CHECK(((test_object*) keyed_ptrs[1])->cached_value == 0);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE)
        == child);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    scope = alia_substrate_begin_key_scope(
        alia_ctx_kernel(&t.ctx),
        ALIA_INSTANCE_ID_NONE,
        ALIA_SUBSTRATE_RETAIN_NONE,
        NO_SITE);

    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(&t.ctx),
        scope,
        alia_id_make_u64(1u),
        &keyed_block_slot,
        NO_SITE);
    alia_substrate_field_use reuse1 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(reuse1.ptr != NULL);
    TEST_CHECK(reuse1.flags == ALIA_SUBSTRATE_CACHE_CLEARED);
    TEST_CHECK(reuse1.ptr == keyed_ptrs[0]);
    alia_substrate_end_keyed_block(alia_ctx_kernel(&t.ctx));

    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(&t.ctx),
        scope,
        alia_id_make_u64(2u),
        &keyed_block_slot,
        NO_SITE);
    alia_substrate_field_use reuse2 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(reuse2.ptr != NULL);
    TEST_CHECK(reuse2.flags == ALIA_SUBSTRATE_CACHE_CLEARED);
    TEST_CHECK(reuse2.ptr == keyed_ptrs[1]);
    alia_substrate_end_keyed_block(alia_ctx_kernel(&t.ctx));

    alia_substrate_end_key_scope(alia_ctx_kernel(&t.ctx), scope);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(state.destroy_state.clear_cache_count == 2);
    TEST_CHECK(state.destroy_state.count == 0);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_key_scope_cache_clear_preserves_sibling_block(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    alia_substrate_block_type_slot root_block_slot = layout_slot(4096u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(4096u, 16u);
    alia_substrate_block_type_slot sibling_slot = layout_slot(1024u, 16u);

    test_state sibling_state;
    memset(&sibling_state, 0, sizeof(sibling_state));
    keyed_visit_state keyed_state;
    memset(&keyed_state, 0, sizeof(keyed_state));

    alia_substrate_mount_point* keyed_child = NULL;
    alia_substrate_mount_point* sibling_child = NULL;
    void* sibling_obj_ptr = NULL;
    void* keyed_ptr = NULL;

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);

    keyed_child
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(keyed_child != NULL);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), keyed_child, &child_slot, NO_SITE);
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        alia_ctx_kernel(&t.ctx),
        ALIA_INSTANCE_ID_NONE,
        ALIA_SUBSTRATE_RETAIN_NONE,
        NO_SITE);
    keyed_ptr = keyed_visit_object(&t, scope, 1u, &keyed_state, 1);
    ((test_object*) keyed_ptr)->cached_value = 42;
    keyed_visit_end(&t);
    alia_substrate_end_key_scope(alia_ctx_kernel(&t.ctx), scope);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    sibling_child
        = alia_substrate_use_mount_point(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(sibling_child != NULL);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), sibling_child, &sibling_slot, NO_SITE);
    alia_substrate_field_use sibling_use = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(sibling_use.ptr != NULL);
    sibling_obj_ptr = sibling_use.ptr;
    ((test_object*) sibling_use.ptr)->state = &sibling_state;
    ((test_object*) sibling_use.ptr)->id = 10;
    ((test_object*) sibling_use.ptr)->cached_value = 77;
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_substrate_deactivate_mount_point(system, keyed_child);

    TEST_CHECK(keyed_state.destroy_state.clear_cache_count == 1);
    TEST_CHECK(keyed_state.destroy_state.clear_cache_ids[0] == 1);
    TEST_CHECK(keyed_state.destroy_state.count == 0);
    TEST_CHECK(((test_object*) keyed_ptr)->cached_value == 0);

    TEST_CHECK(sibling_state.clear_cache_count == 0);
    TEST_CHECK(sibling_state.count == 0);
    TEST_CHECK(((test_object*) sibling_obj_ptr)->cached_value == 77);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// Traverse a root block holding a child block (with two ID fields, an object
// and a mount point) that holds a nested block (with one ID field). Return the
// child's mount point.
static alia_substrate_mount_point*
traverse_logged_blocks(
    substrate_fixture* t,
    test_state* state,
    alia_instance_id* child_ids,
    alia_instance_id* nested_id)
{
    static alia_substrate_block_type_slot root_slot = {0};
    ensure_layout_slot(&root_slot, 256u, 16u, 1);
    static alia_substrate_block_type_slot child_slot = {0};
    ensure_layout_slot(&child_slot, 256u, 16u, 4);
    static alia_substrate_block_type_slot nested_slot = {0};
    ensure_layout_slot(&nested_slot, 256u, 16u, 1);

    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);

    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        &root_slot,
        NO_SITE);
    alia_substrate_mount_point* child
        = alia_substrate_use_mount_point(kernel, NO_SITE);
    alia_substrate_begin_block(kernel, child, &child_slot, NO_SITE);
    *child_ids = alia_substrate_use_id(kernel, NO_SITE);
    (void) alia_substrate_use_id(kernel, NO_SITE);
    alia_substrate_field_use obj
        = alia_substrate_use(kernel, &test_object_type, NO_SITE);
    if (alia_substrate_field_is_new(obj))
    {
        ((test_object*) obj.ptr)->state = state;
        ((test_object*) obj.ptr)->id = 1;
    }
    alia_substrate_mount_point* nested
        = alia_substrate_use_mount_point(kernel, NO_SITE);
    alia_substrate_begin_block(kernel, nested, &nested_slot, NO_SITE);
    *nested_id = alia_substrate_use_id(kernel, NO_SITE);
    alia_substrate_end_block(kernel);
    alia_substrate_end_block(kernel);
    alia_substrate_end_block(kernel);
    return child;
}

// Count the entries in the log of `system` from `cursor` onward that haven't
// been retracted.
static uint32_t
count_live_entries(alia_substrate_system* system, uint32_t cursor)
{
    uint32_t count = 0;
    alia_instance_id_range const* log
        = alia_substrate_read_deactivations(system, cursor, &count);
    uint32_t live = 0;
    for (uint32_t i = 0; i != count; ++i)
    {
        if (log[i].count != 0)
            ++live;
    }
    return live;
}

// Check that the log of `system` from `cursor` onward has `live` live
// entries, including the child and nested ranges.
static void
check_logged_blocks(
    alia_substrate_system* system,
    uint32_t cursor,
    alia_instance_id child_ids,
    alia_instance_id nested_id,
    uint32_t live)
{
    TEST_CHECK(count_live_entries(system, cursor) == live);
    uint32_t count = 0;
    alia_instance_id_range const* log
        = alia_substrate_read_deactivations(system, cursor, &count);
    int saw_child = 0;
    int saw_nested = 0;
    for (uint32_t i = 0; i != count; ++i)
    {
        if (log[i].base.value == child_ids.value && log[i].count == 4)
            saw_child = 1;
        if (log[i].base.value == nested_id.value && log[i].count == 1)
            saw_nested = 1;
    }
    TEST_CHECK(saw_child);
    TEST_CHECK(saw_nested);
}

static void
test_substrate_clear_caches(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    test_state state;
    memset(&state, 0, sizeof(state));
    alia_instance_id child_ids;
    alia_instance_id nested_id;

    uint32_t cursor = alia_substrate_deactivation_log_end(system);
    alia_substrate_mount_point* child
        = traverse_logged_blocks(&t, &state, &child_ids, &nested_id);

    // Clearing caches reaches the object in the child block, but it doesn't
    // deactivate anything, so nothing is logged.
    alia_substrate_clear_caches(system);
    TEST_CHECK(state.clear_cache_count == 1);
    TEST_CHECK(state.last_bits == ALIA_SUBSTRATE_CACHE_CLEARED);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == cursor);

    // The blocks are still active, so deactivating the child still works. It
    // clears the caches too.
    alia_substrate_deactivate_mount_point(system, child);
    TEST_CHECK(state.clear_cache_count == 2);
    TEST_CHECK(
        state.last_bits
        == (ALIA_SUBSTRATE_CACHE_CLEARED | ALIA_SUBSTRATE_DEACTIVATED));
    check_logged_blocks(system, cursor, child_ids, nested_id, 2);

    // Inactive blocks are skipped.
    alia_substrate_clear_caches(system);
    TEST_CHECK(state.clear_cache_count == 2);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_deactivation_log(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    test_state state;
    memset(&state, 0, sizeof(state));
    alia_instance_id child_ids;
    alia_instance_id nested_id;
    uint32_t count = 0;

    uint32_t cursor = alia_substrate_deactivation_log_end(system);
    alia_substrate_mount_point* child
        = traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    TEST_CHECK(count_live_entries(system, cursor) == 0);

    // Deactivating the child logs it along with the block nested inside it.
    alia_substrate_deactivate_mount_point(system, child);
    check_logged_blocks(system, cursor, child_ids, nested_id, 2);
    TEST_CHECK(state.clear_cache_count == 1);

    // Deactivating it again does nothing, not even clearing caches.
    alia_substrate_deactivate_mount_point(system, child);
    (void) alia_substrate_read_deactivations(system, cursor, &count);
    TEST_CHECK(count == 2);
    TEST_CHECK(state.clear_cache_count == 1);

    // Traversing the blocks reactivates them, which retracts their entries.
    (void) traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    (void) alia_substrate_read_deactivations(system, cursor, &count);
    TEST_CHECK(count == 2);
    TEST_CHECK(count_live_entries(system, cursor) == 0);

    // They're logged again when they're next deactivated.
    cursor = alia_substrate_deactivation_log_end(system);
    alia_substrate_deactivate_mount_point(system, child);
    check_logged_blocks(system, cursor, child_ids, nested_id, 2);
    TEST_CHECK(state.clear_cache_count == 2);

    // Trimming discards entries before the cursor. A reader whose cursor is
    // behind the start of the log reads what remains.
    alia_substrate_trim_deactivation_log(system, cursor);
    check_logged_blocks(system, 0, child_ids, nested_id, 2);

    // Reactivating a block whose entry has been trimmed is harmless.
    cursor = alia_substrate_deactivation_log_end(system);
    alia_substrate_trim_deactivation_log(system, cursor);
    (void) traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == cursor);

    // Destroying blocks that are already inactive doesn't log them again.
    // (Only the root, which was still active, is logged.)
    alia_substrate_deactivate_mount_point(system, child);
    cursor = alia_substrate_deactivation_log_end(system);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == cursor + 1);
    TEST_CHECK(state.count == 1);

    // Destroying active blocks logs them.
    cursor = alia_substrate_deactivation_log_end(system);
    (void) traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    check_logged_blocks(system, cursor, child_ids, nested_id, 3);

    substrate_fixture_destroy(&t);
}

static void
test_substrate_deactivation_log_capacity(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    test_state state;
    memset(&state, 0, sizeof(state));
    alia_instance_id child_ids;
    alia_instance_id nested_id;
    uint32_t count = 0;

    // Each cycle logs two entries (for the child and nested blocks), so three
    // cycles overflow a log with room for four.
    alia_substrate_set_deactivation_log_capacity(system, 4);
    uint32_t const start = alia_substrate_deactivation_log_end(system);
    for (int i = 0; i != 3; ++i)
    {
        alia_substrate_mount_point* child
            = traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
        alia_substrate_deactivate_mount_point(system, child);
    }
    uint32_t const end = alia_substrate_deactivation_log_end(system);
    TEST_CHECK(end - start == 6);
    // The oldest entries were evicted, so reading from the start yields what
    // remains.
    (void) alia_substrate_read_deactivations(system, start, &count);
    TEST_CHECK(count == 4);
    check_logged_blocks(system, end - 2, child_ids, nested_id, 2);

    // Shrinking the log keeps the newest entries without changing sequence
    // numbers.
    alia_substrate_set_deactivation_log_capacity(system, 1);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == end);
    (void) alia_substrate_read_deactivations(system, start, &count);
    TEST_CHECK(count == 1);

    // A capacity of 0 disables the log.
    alia_substrate_set_deactivation_log_capacity(system, 0);
    alia_substrate_mount_point* child
        = traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    alia_substrate_deactivate_mount_point(system, child);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == end);
    (void) alia_substrate_read_deactivations(system, start, &count);
    TEST_CHECK(count == 0);

    // Logging resumes once the log has room again.
    alia_substrate_set_deactivation_log_capacity(system, 8);
    (void) traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    alia_substrate_deactivate_mount_point(system, child);
    check_logged_blocks(system, end, child_ids, nested_id, 2);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_discovery_cleanup_is_deferred(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    test_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_block_type_slot slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_field_use use = alia_substrate_use(
        alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
    TEST_ASSERT(use.flags == DISCOVERY_USE);
    ((test_object*) use.ptr)->state = &state;
    ((test_object*) use.ptr)->id = 7;
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    // Other code may refer to a discovered field until the end of the pass, so
    // it isn't cleaned up when its block ends.
    TEST_CHECK(state.count == 0);

    // Finishing the traversal cleans it up.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    TEST_CHECK(state.count == 1);
    TEST_CHECK(state.ids[0] == 7);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// Use a test object with the given ID in the current block, which must be
// under discovery.
static void
use_discovered_object(alia_kernel_context* ctx, test_state* state, int id)
{
    alia_substrate_field_use use
        = alia_substrate_use(ctx, &test_object_type, NO_SITE);
    TEST_ASSERT(use.flags == DISCOVERY_USE);
    ((test_object*) use.ptr)->state = state;
    ((test_object*) use.ptr)->id = id;
}

static void
test_substrate_discovery_shadows_known_blocks(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    alia_instance_id_pool* pool
        = alia_test_substrate_fixture_instance_ids(t.fixture);
    alia_kernel_context* ctx = alia_ctx_kernel(&t.ctx);
    test_state state;
    memset(&state, 0, sizeof(state));

    // These blocks' types are already known, but they're all nested in a
    // block that's being discovered.
    alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot grandchild_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot branch_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot case_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot keyed_slot = layout_slot(256u, 16u);
    // a case key that's too long to be inline, so capturing it needs storage
    char const long_key[] = "a key that doesn't fit inline";

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);
    int const allocations = live_allocations;
    alia_instance_id const pool_before = pool->next;
    uint64_t const log_before = alia_substrate_deactivation_log_end(system);

    alia_substrate_block_type_slot slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(ctx, root, &slot, NO_SITE);

    // a plain child, with a child of its own
    alia_substrate_mount_point* child
        = alia_substrate_use_mount_point(ctx, NO_SITE);
    alia_substrate_begin_block(ctx, child, &child_slot, NO_SITE);
    alia_instance_id const child_id = alia_substrate_use_id(ctx, NO_SITE);
    use_discovered_object(ctx, &state, 1);
    alia_substrate_mount_point* grandchild
        = alia_substrate_use_mount_point(ctx, NO_SITE);
    alia_substrate_begin_block(ctx, grandchild, &grandchild_slot, NO_SITE);
    use_discovered_object(ctx, &state, 2);
    alia_substrate_end_block(ctx);
    alia_substrate_end_block(ctx);

    // a conditional's branch
    alia_substrate_conditional cond;
    alia_substrate_begin_conditional(
        ctx, &cond, ALIA_SUBSTRATE_RETAIN_ALL, NO_SITE);
    alia_substrate_take_branch(ctx, &cond, 0, &branch_slot, NO_SITE);
    use_discovered_object(ctx, &state, 3);
    alia_substrate_end_conditional(ctx, &cond);

    // a switch's case, with a key that needs storage
    alia_substrate_switch sw;
    alia_substrate_begin_switch(ctx, &sw, ALIA_SUBSTRATE_RETAIN_ALL, NO_SITE);
    alia_substrate_enter_case(
        ctx,
        &sw,
        alia_id_make_bytes(long_key, (uint32_t) strlen(long_key)),
        &case_slot,
        NO_SITE);
    use_discovered_object(ctx, &state, 4);
    alia_substrate_end_switch(ctx, &sw);

    // a keyed block
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        ctx, ALIA_INSTANCE_ID_NONE, ALIA_SUBSTRATE_RETAIN_ALL, NO_SITE);
    alia_substrate_begin_keyed_block(
        ctx, scope, alia_id_make_i32(7), &keyed_slot, NO_SITE);
    use_discovered_object(ctx, &state, 5);
    alia_substrate_end_keyed_block(ctx);
    alia_substrate_end_key_scope(ctx, scope);

    alia_substrate_end_block(ctx);

    // The known blocks are shadow blocks, so they're traversed in discovery
    // mode, and none of them came from the substrate's allocator or took
    // instance IDs from the pool. Their IDs come from the discovery range
    // instead. (The switch didn't capture its key, which would have needed
    // storage.)
    TEST_CHECK(live_allocations == allocations);
    TEST_MSG("allocations: %d, before: %d", live_allocations, allocations);
    TEST_CHECK(alia_instance_id_equal(pool->next, pool_before));
    TEST_CHECK(child_id.value >= ((uint64_t) 1 << 63));
    TEST_CHECK(state.count == 0);

    // Finishing the traversal cleans each of their fields up once, and
    // nothing is logged as deactivated, since nothing saw their IDs.
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    TEST_CHECK(state.count == 5);
    TEST_MSG("cleanups: %d", state.count);
    TEST_CHECK(live_allocations == allocations);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == log_before);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_discovery_ids_are_reserved(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_block_type_slot slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_instance_id const id
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    // Discovery IDs come from a range that the pool never reaches, so they
    // can't alias the IDs of real blocks.
    TEST_CHECK(alia_instance_id_is_valid(id));
    TEST_CHECK(id.value >= ((uint64_t) 1 << 63));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_standalone_block(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    test_state state;
    memset(&state, 0, sizeof(state));
    alia_substrate_block_type* type = NULL;
    void* object = NULL;

    // The first pass discovers the block's type, which goes to the owner
    // rather than to a slot.
    alia_substrate_field_flags_t const expected_flags[]
        = {DISCOVERY_USE, INITIAL_USE, SUBSEQUENT_USE};
    for (int i = 0; i != 3; ++i)
    {
        alia_test_substrate_fixture_reset_traversal(t.fixture, true);
        alia_stack_reset(&t.stack);
        alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
        alia_substrate_begin_standalone_block(
            alia_ctx_kernel(&t.ctx), root, &type, NO_SITE);
        alia_substrate_field_use use = alia_substrate_use(
            alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
        TEST_CHECK(use.flags == expected_flags[i]);
        if (alia_substrate_field_is_new(use))
        {
            ((test_object*) use.ptr)->state = &state;
            ((test_object*) use.ptr)->id = i;
        }
        if (i == 1)
            object = use.ptr;
        if (i == 2)
            TEST_CHECK(use.ptr == object);
        alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
        TEST_CHECK(type != NULL);
    }

    // The discovered object was cleaned up when its traversal finished.
    TEST_CHECK(state.count == 1);
    TEST_CHECK(state.ids[0] == 0);

    // Destroying the block uses the type's cleanups, and then the owner
    // releases the type.
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.count == 2);
    TEST_CHECK(state.ids[1] == 1);
    alia_substrate_release_block_type(system, type);

    substrate_fixture_destroy(&t);
}

static void
test_substrate_dynamic_slot(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    test_state state;
    memset(&state, 0, sizeof(state));
    alia_substrate_block_type_slot slot;
    alia_substrate_init_dynamic_slot(&slot);
    TEST_CHECK(alia_substrate_block_needs_discovery(&slot));
    void* object = NULL;

    // The first pass discovers the block's type.
    alia_substrate_field_flags_t const expected_flags[]
        = {DISCOVERY_USE, INITIAL_USE, SUBSEQUENT_USE};
    for (int i = 0; i != 3; ++i)
    {
        alia_test_substrate_fixture_reset_traversal(t.fixture, true);
        alia_stack_reset(&t.stack);
        alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
        alia_substrate_begin_block(
            alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
        alia_substrate_field_use use = alia_substrate_use(
            alia_ctx_kernel(&t.ctx), &test_object_type, NO_SITE);
        TEST_CHECK(use.flags == expected_flags[i]);
        if (alia_substrate_field_is_new(use))
        {
            ((test_object*) use.ptr)->state = &state;
            ((test_object*) use.ptr)->id = i;
        }
        if (i == 1)
            object = use.ptr;
        if (i == 2)
            TEST_CHECK(use.ptr == object);
        alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
        TEST_CHECK(!alia_substrate_block_needs_discovery(&slot));
    }

    // The discovered object was cleaned up when its traversal finished.
    TEST_CHECK(state.count == 1);
    TEST_CHECK(state.ids[0] == 0);

    // The slot can be destroyed before the block, whose destruction still
    // needs the type (for its cleanups).
    alia_substrate_destroy_dynamic_slot(&slot);
    TEST_CHECK(state.count == 1);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.count == 2);
    TEST_CHECK(state.ids[1] == 1);

    substrate_fixture_destroy(&t);
}

// --------- walking ---------

// slot for the child block in `run_walk_pass`
static alia_substrate_block_type_slot walk_child_slot = {0};

// Run a refresh over the root block (of the type in `slot`) that uses a test
// object, an instance ID, a mount point with a child block and a key scope
// (with a key space of its own) that visits `keys` and retains all of its
// blocks. Then sweep.
static alia_substrate_mount_point*
run_walk_pass(
    substrate_fixture* t,
    alia_substrate_block_type_slot* slot,
    keyed_visit_state* state,
    uint64_t const* keys,
    size_t key_count)
{
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);

    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        slot,
        NO_SITE);
    alia_substrate_field_use object
        = alia_substrate_use(kernel, &test_object_type, NO_SITE);
    if (alia_substrate_field_is_new(object))
    {
        test_object* obj = (test_object*) object.ptr;
        obj->state = &state->destroy_state;
        obj->id = 100;
        obj->cached_value = 0;
    }
    (void) alia_substrate_use_id(kernel, NO_SITE);
    alia_substrate_mount_point* mount
        = alia_substrate_use_mount_point(kernel, NO_SITE);
    ensure_layout_slot(&walk_child_slot, 64u, 16u, LAYOUT_MAX_FIELDS);
    alia_substrate_begin_block(kernel, mount, &walk_child_slot, NO_SITE);
    use_bytes(kernel, 32u);
    alia_substrate_end_block(kernel);
    run_keyed_pass_with(
        t,
        ALIA_INSTANCE_ID_NONE,
        ALIA_SUBSTRATE_RETAIN_ALL,
        state,
        keys,
        key_count);
    alia_substrate_end_block(kernel);

    finish_refresh(t);
    return mount;
}

// Find the field of type `type` in `block` and return its index.
static uint32_t
find_field(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    alia_substrate_field_type const* type)
{
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, block, &info);
    for (uint32_t i = 0; i != info.field_count; ++i)
    {
        alia_substrate_field_info field;
        alia_substrate_get_field_info(system, block, i, &field);
        if (field.type == type)
            return i;
    }
    TEST_CHECK(0);
    return UINT32_MAX;
}

// Find the field whose type is named `name` in `block` and return its index.
static uint32_t
find_named_field(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    char const* name)
{
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, block, &info);
    for (uint32_t i = 0; i != info.field_count; ++i)
    {
        alia_substrate_field_info field;
        alia_substrate_get_field_info(system, block, i, &field);
        if (field.type->name && strcmp(field.type->name, name) == 0)
            return i;
    }
    TEST_CHECK(0);
    TEST_MSG("no field named %s", name);
    return UINT32_MAX;
}

static void
test_substrate_walk(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    alia_test_substrate_fixture_finish_traversal(t.fixture);
    TEST_CHECK(alia_substrate_root_block(system) == NULL);

    alia_substrate_block_type_slot slot
        = layout_slot_with_fields(4096u, 16u, 4);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));
    uint64_t const pass1[] = {1u, 2u, 3u};
    run_walk_pass(&t, &slot, &state, pass1, 3);
    // The second pass skips key 2, which the scope retains.
    uint64_t const pass2[] = {3u, 1u};
    alia_substrate_mount_point* mount
        = run_walk_pass(&t, &slot, &state, pass2, 2);

    alia_substrate_block const* root = alia_substrate_root_block(system);
    TEST_ASSERT(root != NULL);
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, root, &info);
    TEST_CHECK(info.active);
    TEST_CHECK(info.size == 4096u);
    TEST_CHECK(info.ids.count == 4u);
    TEST_CHECK(info.field_count == 4u);

    // The test object - Each field's instance ID is the one at its index in
    // the block's range.
    alia_substrate_field_info field;
    uint32_t const object_index = find_field(system, root, &test_object_type);
    alia_substrate_get_field_info(system, root, object_index, &field);
    TEST_CHECK(((test_object const*) field.value)->id == 100);
    TEST_CHECK(field.child_count == 0);
    TEST_CHECK(field.size == sizeof(test_object));
    TEST_CHECK(alia_instance_id_equal(
        field.id, alia_instance_id_at(info.ids.base, object_index)));

    // The field that only holds an instance ID
    uint32_t const id_index = find_named_field(system, root, "instance_id");
    alia_substrate_get_field_info(system, root, id_index, &field);
    TEST_CHECK(field.kind == ALIA_SUBSTRATE_FIELD_INSTANCE_ID);
    TEST_CHECK(field.type->flags == ALIA_SUBSTRATE_USES_ID);
    TEST_CHECK(alia_instance_id_equal(
        field.id, alia_instance_id_at(info.ids.base, id_index)));
    TEST_CHECK(field.size == 0);

    // The mount point and its child
    uint32_t const mount_index
        = find_named_field(system, root, "substrate_mount_point");
    alia_substrate_get_field_info(system, root, mount_index, &field);
    TEST_CHECK(field.kind == ALIA_SUBSTRATE_FIELD_MOUNT_POINT);
    TEST_CHECK(
        alia_substrate_role_of(field.type->flags)
        == ALIA_SUBSTRATE_ROLE_STRUCTURE);
    TEST_CHECK(field.value == mount);
    TEST_CHECK(field.child_count == 1);
    TEST_CHECK(field.retained_count == 0);
    TEST_CHECK(field.header_size == 0);
    alia_substrate_child_info children[4];
    TEST_CHECK(
        alia_substrate_list_children(system, root, mount_index, 0, children, 4)
        == 1);
    TEST_CHECK(children[0].block == mount->block);
    TEST_CHECK(alia_id_is_null(children[0].key));
    TEST_CHECK(!children[0].retained);
    TEST_CHECK(children[0].entry_size == 0);
    alia_substrate_block_info child;
    alia_substrate_get_block_info(system, children[0].block, &child);
    TEST_CHECK(child.active);
    TEST_CHECK(child.size == 64u);
    TEST_CHECK(child.field_count == 1u);

    // The key scope lists the keys of the last pass in order, and then the
    // key that it retains.
    uint32_t const scope_index
        = find_named_field(system, root, "substrate_key_scope");
    alia_substrate_get_field_info(system, root, scope_index, &field);
    TEST_CHECK(field.kind == ALIA_SUBSTRATE_FIELD_KEY_SCOPE);
    TEST_CHECK(
        alia_substrate_role_of(field.type->flags)
        == ALIA_SUBSTRATE_ROLE_STRUCTURE);
    TEST_CHECK(field.child_count == 3);
    TEST_CHECK(field.retained_count == 1);
    TEST_CHECK(field.modified_count == 0);
    TEST_CHECK(field.header_size != 0);
    // A scope that wasn't given a space uses its own ID as its space.
    TEST_CHECK(alia_instance_id_equal(field.space, field.id));
    TEST_CHECK(
        alia_substrate_list_children(system, root, scope_index, 0, children, 4)
        == 3);
    TEST_CHECK(test_u64_from_id(children[0].key) == 3u);
    TEST_CHECK(test_u64_from_id(children[1].key) == 1u);
    TEST_CHECK(test_u64_from_id(children[2].key) == 2u);
    // Every keyed block has an entry, which is at least 64 bytes, and only
    // the last one is retained.
    for (int i = 0; i != 3; ++i)
    {
        TEST_CHECK(children[i].retained == (i == 2));
        TEST_CHECK(children[i].entry_size >= 64u);
        TEST_CHECK(children[i].block != NULL);
        alia_substrate_block_info keyed;
        alia_substrate_get_block_info(system, children[i].block, &keyed);
        TEST_CHECK(keyed.active == (i != 2));
    }

    // Children can be read a page at a time.
    TEST_CHECK(
        alia_substrate_list_children(system, root, scope_index, 1, children, 1)
        == 1);
    TEST_CHECK(test_u64_from_id(children[0].key) == 1u);
    TEST_CHECK(
        alia_substrate_list_children(system, root, scope_index, 3, children, 4)
        == 0);

    // Deactivated blocks are still reached.
    alia_substrate_deactivate_mount_point(system, mount);
    alia_substrate_list_children(system, root, mount_index, 0, children, 4);
    alia_substrate_get_block_info(system, children[0].block, &child);
    TEST_CHECK(!child.active);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// --------- keys under discovery ---------

// blocks and state for `run_discovery_key_pass`
typedef struct discovery_keys
{
    alia_substrate_block_type_slot root_slot;
    // slot for the block that holds the outer scope
    alia_substrate_block_type_slot outer_slot;
    // slot for the inner block - This starts out empty, so the first pass that
    // enters the inner block discovers it.
    alia_substrate_block_type_slot inner_slot;
    // whether the inner scope is in a block of a known type that the inner
    // block holds (rather than in the inner block itself)
    bool nested_known;
    alia_substrate_block_type_slot known_slot;
    keyed_visit_state state;
    // the key space of the scopes
    alia_instance_id space;
    // the mount point of the block that holds the outer scope
    alia_substrate_mount_point* outer_mount;
    // the mount point of the block that holds the inner scope - This is only
    // valid after the pass if the inner block wasn't being discovered.
    alia_substrate_mount_point* inner_scope_mount;
} discovery_keys;

static void
init_discovery_keys(discovery_keys* d, bool nested_known)
{
    memset(d, 0, sizeof(*d));
    d->root_slot = layout_slot(4096u, 16u);
    d->outer_slot = layout_slot(256u, 16u);
    d->nested_known = nested_known;
    d->known_slot = layout_slot(256u, 16u);
}

// Run a refresh pass over a root block that holds a key space and two child
// blocks. If `enter_outer` is true, the first child is entered, and a scope in
// it visits `outer_keys`. If `enter_inner` is true, the second (the inner
// block) is entered, and a scope in it (or in the block of known type that it
// holds) visits `inner_keys`. Then finish the traversal.
static void
run_discovery_key_pass(
    substrate_fixture* t,
    discovery_keys* d,
    bool enter_outer,
    uint64_t const* outer_keys,
    size_t outer_count,
    bool enter_inner,
    uint64_t const* inner_keys,
    size_t inner_count)
{
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);

    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        &d->root_slot,
        NO_SITE);
    d->space = alia_substrate_use_id(kernel, NO_SITE);

    d->outer_mount = alia_substrate_use_mount_point(kernel, NO_SITE);
    if (enter_outer)
    {
        alia_substrate_begin_block(
            kernel, d->outer_mount, &d->outer_slot, NO_SITE);
        run_keyed_pass(t, d->space, &d->state, outer_keys, outer_count);
        alia_substrate_end_block(kernel);
    }

    d->inner_scope_mount = alia_substrate_use_mount_point(kernel, NO_SITE);
    if (enter_inner)
    {
        alia_substrate_begin_block(
            kernel, d->inner_scope_mount, &d->inner_slot, NO_SITE);
        if (d->nested_known)
        {
            d->inner_scope_mount
                = alia_substrate_use_mount_point(kernel, NO_SITE);
            alia_substrate_begin_block(
                kernel, d->inner_scope_mount, &d->known_slot, NO_SITE);
            run_keyed_pass(t, d->space, &d->state, inner_keys, inner_count);
            alia_substrate_end_block(kernel);
        }
        else
        {
            run_keyed_pass(t, d->space, &d->state, inner_keys, inner_count);
        }
        alia_substrate_end_block(kernel);
    }

    alia_substrate_end_block(kernel);
    alia_test_substrate_fixture_finish_traversal(t->fixture);
}

// Check that a key that moves from the outer scope into the inner scope while
// the inner block is being discovered keeps its block. If `nested_known` is
// true, the inner scope is in a block of a known type inside the inner block.
static void
check_key_moving_into_discovery(bool nested_known)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    discovery_keys d;
    init_discovery_keys(&d, nested_known);
    uint64_t const key[] = {1u};

    // Key 1 starts out in the outer scope.
    run_discovery_key_pass(&t, &d, true, key, 1, false, NULL, 0);
    alia_substrate_sweep_system(system);
    TEST_CHECK(d.state.ptr_count == 1);
    void* const block1 = d.state.visited[1];
    TEST_CHECK(block1 != NULL);

    // It moves into the inner scope in the pass that discovers the inner
    // block. That scope is under discovery, so it doesn't touch the key's
    // entry. Its visit gets a block of its own, which is destroyed when the
    // pass finishes. The refresh is incomplete, so it isn't swept, and the
    // outer scope still owns the entry.
    TEST_CHECK(alia_substrate_block_needs_discovery(&d.inner_slot));
    d.state.visited[1] = NULL;
    run_discovery_key_pass(&t, &d, true, NULL, 0, true, key, 1);
    TEST_CHECK(!alia_substrate_block_needs_discovery(&d.inner_slot));
    TEST_CHECK(d.state.visited[1] != NULL && d.state.visited[1] != block1);
    TEST_CHECK(d.state.ptr_count == 2);
    TEST_CHECK(d.state.destroy_state.count == 1);
    check_scope_keys(&t, d.outer_mount->block, key, 1);

    // On the next pass, the inner scope is real, and it takes the entry.
    d.state.visited[1] = NULL;
    run_discovery_key_pass(&t, &d, true, NULL, 0, true, key, 1);
    alia_substrate_sweep_system(system);
    TEST_CHECK(d.state.visited[1] == block1);
    TEST_CHECK(d.state.ptr_count == 2);
    TEST_CHECK(d.state.destroy_state.count == 1);
    check_scope_keys(&t, d.outer_mount->block, NULL, 0);
    check_scope_keys(&t, d.inner_scope_mount->block, key, 1);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(d.state.destroy_state.count == 2);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_moves_into_discovering_block(void)
{
    check_key_moving_into_discovery(false);
}

static void
test_keyed_block_moves_into_block_nested_in_discovery(void)
{
    check_key_moving_into_discovery(true);
}

static void
test_keyed_block_under_discovery_with_its_owner_skipped(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    discovery_keys d;
    init_discovery_keys(&d, false);
    uint64_t const key[] = {1u};

    run_discovery_key_pass(&t, &d, true, key, 1, false, NULL, 0);
    alia_substrate_sweep_system(system);
    void* const block1 = d.state.visited[1];
    TEST_CHECK(block1 != NULL);

    // The outer block isn't traversed at all in the pass in which the inner
    // block is discovered. The entry stays with its owner.
    run_discovery_key_pass(&t, &d, false, NULL, 0, true, key, 1);
    TEST_CHECK(d.state.visited[1] != block1);
    TEST_CHECK(d.state.destroy_state.count == 1);
    check_scope_keys(&t, d.outer_mount->block, key, 1);

    // The inner scope takes it on the next pass, even though its owner isn't
    // traversed.
    d.state.visited[1] = NULL;
    run_discovery_key_pass(&t, &d, false, NULL, 0, true, key, 1);
    TEST_CHECK(d.state.visited[1] == block1);
    alia_substrate_sweep_system(system);
    TEST_CHECK(d.state.destroy_state.count == 1);
    TEST_CHECK(d.state.ptr_count == 2);
    check_scope_keys(&t, d.outer_mount->block, NULL, 0);
    check_scope_keys(&t, d.inner_scope_mount->block, key, 1);

    // Once the inner scope stops visiting it, the sweep destroys it.
    run_discovery_key_pass(&t, &d, true, NULL, 0, true, NULL, 0);
    alia_substrate_sweep_system(system);
    TEST_CHECK(d.state.destroy_state.count == 2);
    TEST_CHECK(d.state.destroy_state.ids[1] == 1);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(d.state.destroy_state.count == 2);
    substrate_fixture_destroy(&t);
}

// A new key whose first visit is from a scope under discovery gets a block
// that's destroyed when the pass finishes, and it's created again on the
// next pass.
static void
test_new_key_under_discovery_is_created_again(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    discovery_keys d;
    init_discovery_keys(&d, false);
    uint64_t const key[] = {7u};

    run_discovery_key_pass(&t, &d, false, NULL, 0, true, key, 1);
    TEST_CHECK(d.state.ptr_count == 1);
    TEST_CHECK(d.state.destroy_state.count == 1);
    TEST_CHECK(d.state.destroy_state.ids[0] == 7);

    run_discovery_key_pass(&t, &d, false, NULL, 0, true, key, 1);
    TEST_CHECK(d.state.ptr_count == 2);
    TEST_CHECK(d.state.visited[7] == d.state.ptrs[1]);
    alia_substrate_sweep_system(system);
    TEST_CHECK(d.state.destroy_state.count == 1);
    check_scope_keys(&t, d.inner_scope_mount->block, key, 1);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(d.state.destroy_state.count == 2);
    substrate_fixture_destroy(&t);
}

#if ALIA_DEVELOPMENT || ALIA_HARDENED

// state for catching panics
static jmp_buf panic_jump;
static char panic_message[1536];

static void
catch_panic(void* user, alia_panic_info const* info)
{
    (void) user;
    strncpy(panic_message, info->msg, sizeof(panic_message) - 1);
    panic_message[sizeof(panic_message) - 1] = '\0';
    longjmp(panic_jump, 1);
}

// a pass for `panics` to run, which gets the fixture and the data that was
// passed to `panics`
typedef void (*test_pass_fn)(substrate_fixture* t, void const* data);

// Run `pass` in a new traversal, and return whether it panicked. (The panic
// message is left in `panic_message`.)
static int
panics(substrate_fixture* t, test_pass_fn pass, void const* data)
{
    alia_test_substrate_fixture_reset_traversal(
        t->fixture, t->ctx.kernel.refresh);
    alia_stack_reset(&t->stack);
    panic_message[0] = '\0';
    alia_set_panic_handler(catch_panic, NULL);
    if (setjmp(panic_jump))
    {
        alia_set_panic_handler(NULL, NULL);
        return 1;
    }
    pass(t, data);
    alia_set_panic_handler(NULL, NULL);
    return 0;
}

// a pass over the root block that uses byte fields of the given sizes
typedef struct sized_pass
{
    alia_substrate_block_type_slot* slot;
    size_t const* sizes;
    size_t count;
} sized_pass;

static void
run_sized_pass(substrate_fixture* t, void const* data)
{
    sized_pass const* pass = (sized_pass const*) data;
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        pass->slot,
        NO_SITE);
    for (size_t i = 0; i != pass->count; ++i)
        use_bytes(kernel, pass->sizes[i]);
    alia_substrate_end_block(kernel);
}

static void
test_substrate_incomplete_traversal_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
    size_t const sizes[] = {32u, 32u};
    sized_pass const full = {&slot, sizes, 2};
    sized_pass const partial = {&slot, sizes, 1};

    // The first pass records two fields, and a later one stops short of
    // them.
    TEST_CHECK(!panics(&t, run_sized_pass, &full));
    TEST_CHECK(panics(&t, run_sized_pass, &partial));
    TEST_CHECK(
        strstr(panic_message, "didn't reach all of its fields") != NULL);
    // The message says what to do about it.
    TEST_CHECK(
        strstr(panic_message, "needs a block type slot of its own") != NULL);
    TEST_MSG("message: %s", panic_message);

    // So does one that follows a cache clear, when the field that it doesn't
    // reach could be one that the clear reset.
    alia_substrate_clear_caches(alia_test_substrate_fixture_system(t.fixture));
    TEST_CHECK(panics(&t, run_sized_pass, &partial));
    TEST_CHECK(
        strstr(panic_message, "didn't reach all of its fields") != NULL);
    TEST_MSG("message: %s", panic_message);

    // So does one that initializes a new block.
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(panics(&t, run_sized_pass, &partial));
    TEST_CHECK(
        strstr(panic_message, "didn't reach all of its fields") != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

#endif

#if ALIA_HARDENED

static void
run_keyed_slot_pass(substrate_fixture* t, void const* data)
{
    alia_substrate_block_type_slot* const* slots
        = (alia_substrate_block_type_slot* const*) data;
    alia_kernel_context* ctx = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(t->fixture),
        slots[0],
        NO_SITE);
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        ctx, ALIA_INSTANCE_ID_NONE, ALIA_SUBSTRATE_RETAIN_NONE, NO_SITE);
    alia_substrate_begin_keyed_block(
        ctx, scope, alia_id_make_i32(1), slots[1], NO_SITE);
    use_bytes(ctx, 8);
    alia_substrate_end_keyed_block(ctx);
    alia_substrate_end_key_scope(ctx, scope);
    alia_substrate_end_block(ctx);
}

static void
test_substrate_slot_change_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot root_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot slots[2];
    alia_substrate_init_dynamic_slot(&slots[0]);
    alia_substrate_init_dynamic_slot(&slots[1]);

    // The first pass discovers the block's type and the second creates the
    // block.
    alia_substrate_block_type_slot* const first[] = {&root_slot, &slots[0]};
    TEST_CHECK(!panics(&t, run_keyed_slot_pass, first));
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    TEST_CHECK(!panics(&t, run_keyed_slot_pass, first));
    finish_refresh(&t);

    // The key can't switch to another slot, even if that slot hasn't been
    // discovered. The message says what to do instead.
    alia_substrate_block_type_slot* const second[] = {&root_slot, &slots[1]};
    TEST_CHECK(panics(&t, run_keyed_slot_pass, second));
    TEST_CHECK(
        strstr(panic_message, "holds a block of a different type") != NULL);
    TEST_CHECK(strstr(panic_message, "the key has to change with it") != NULL);
    TEST_MSG("message: %s", panic_message);

    // A slot that was destroyed can't be used again.
    alia_substrate_destroy_dynamic_slot(&slots[0]);
    TEST_CHECK(panics(&t, run_keyed_slot_pass, first));
    TEST_CHECK(strstr(panic_message, "destroyed slot") != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_substrate_destroy_dynamic_slot(&slots[1]);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_overflow_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    // The type has room for 64 bytes of fields after the block header. Its
    // fields haven't been recorded, so validation doesn't catch this first.
    alia_substrate_block_type_slot slot = layout_slot(80u, 16u);
    size_t const sizes[] = {32u, 64u};
    sized_pass const pass = {&slot, sizes, 2};
    TEST_CHECK(panics(&t, run_sized_pass, &pass));
    TEST_CHECK(
        strstr(panic_message, "more memory than its type declares") != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// a field for `run_typed_pass` to use
typedef struct typed_field
{
    alia_substrate_field_type const* type;
    size_t size;
} typed_field;

// a pass over the root block that uses the given fields - The test objects
// that it initializes refer to `state`. If `inline_uses` is set, the pass uses
// the inline versions (the fixed-size one for types that fix their size).
typedef struct typed_pass
{
    alia_substrate_block_type_slot* slot;
    typed_field const* fields;
    size_t count;
    test_state* state;
    int inline_uses;
} typed_pass;

static void
run_typed_pass(substrate_fixture* t, void const* data)
{
    typed_pass const* pass = (typed_pass const*) data;
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        pass->slot,
        NO_SITE);
    for (size_t i = 0; i != pass->count; ++i)
    {
        alia_substrate_field_type const* type = pass->fields[i].type;
        size_t const size = pass->fields[i].size;
        alia_substrate_field_use use;
        if (!pass->inline_uses)
            use = alia_substrate_use_sized(kernel, type, size, NO_SITE);
        else if (type->size != ALIA_SUBSTRATE_VARIABLE_SIZE)
            use = alia_substrate_use_inline(kernel, type, NO_SITE);
        else
            use = alia_substrate_use_sized_inline(kernel, type, size, NO_SITE);
        if (pass->fields[i].type == &test_object_type
            && alia_substrate_field_is_new(use))
        {
            ((test_object*) use.ptr)->state = pass->state;
            ((test_object*) use.ptr)->id = (int) i;
        }
    }
    alia_substrate_end_block(kernel);
}

// a pass over the root block that uses one field of type `type` with
// `alia_substrate_use` (which takes the size from the type)
typedef struct plain_pass
{
    alia_substrate_block_type_slot* slot;
    alia_substrate_field_type const* type;
} plain_pass;

static void
run_plain_pass(substrate_fixture* t, void const* data)
{
    plain_pass const* pass = (plain_pass const*) data;
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        pass->slot,
        NO_SITE);
    alia_substrate_use(kernel, pass->type, NO_SITE);
    alia_substrate_end_block(kernel);
}

// The sizes that uses pass have to agree with their field types, which is
// checked when the fields are recorded.
static void
test_substrate_field_size_mismatch_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    test_state state;
    memset(&state, 0, sizeof(state));

    // A use of a type that fixes its size has to pass that size. (Otherwise,
    // an inline use of the field, which only compares types, could reach
    // memory of another size.)
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_field const fields[]
            = {{&test_object_memory_type, sizeof(test_object) + 8u}};
        typed_pass const pass = {&slot, fields, 1, &state, 0};
        TEST_CHECK(panics(&t, run_typed_pass, &pass));
        TEST_CHECK(
            strstr(
                panic_message,
                "A use passed a size that its field type doesn't have")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    // A type whose size is variable has to be used with a size.
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        plain_pass const pass = {&slot, &bytes_type};
        TEST_CHECK(panics(&t, run_plain_pass, &pass));
        TEST_CHECK(
            strstr(
                panic_message,
                "A field type with a variable size was used without one")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    // A type that leaves out its size makes empty fields, which only
    // instance IDs have. (Using their IDs doesn't make up for it if they have
    // a lifetime.)
    alia_substrate_field_type const* const sizeless_types[]
        = {&sizeless_type, &sizeless_data_type};
    for (int i = 0; i != 2; ++i)
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        plain_pass const pass = {&slot, sizeless_types[i]};
        TEST_CHECK(panics(&t, run_plain_pass, &pass));
        TEST_CHECK(
            strstr(
                panic_message,
                "A field type that isn't for instance IDs has no size")
            != NULL);
        TEST_MSG(
            "type: %s, message: %s", sizeless_types[i]->name, panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    substrate_fixture_destroy(&t);
}

// A type that's state or has a cleanup function has to have a lifetime, since
// its fields would never be reported as new or cleaned up on destruction
// otherwise.
static void
test_substrate_missing_lifetime_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_field_type const* const types[]
        = {&leaky_type, &unbounded_state_type};
    for (int i = 0; i != 2; ++i)
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        plain_pass const pass = {&slot, types[i]};
        TEST_CHECK(panics(&t, run_plain_pass, &pass));
        TEST_CHECK(
            strstr(
                panic_message,
                "A field type that's state or has a cleanup function has no "
                "lifetime")
            != NULL);
        TEST_MSG("type: %s, message: %s", types[i]->name, panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    substrate_fixture_destroy(&t);
}

#if ALIA_DEVELOPMENT

// the arguments of `run_two_scope_pass`, for `panics`
typedef struct two_scope_keys
{
    alia_substrate_block_type_slot* slot;
    keyed_visit_state* state;
    uint64_t const* a_keys;
    size_t a_count;
    uint64_t const* b_keys;
    size_t b_count;
} two_scope_keys;

static void
run_two_scope_keys(substrate_fixture* t, void const* data)
{
    two_scope_keys const* keys = (two_scope_keys const*) data;
    run_two_scope_pass(
        t,
        keys->slot,
        keys->state,
        keys->a_keys,
        keys->a_count,
        keys->b_keys,
        keys->b_count);
}

static void
test_key_visited_twice_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot slot = layout_slot(4096u, 16u);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    uint64_t const once[] = {1u};
    uint64_t const twice[] = {1u, 1u};

    // The first pass records the root block's fields.
    two_scope_keys const first = {&slot, &state, once, 1, NULL, 0};
    TEST_CHECK(!panics(&t, run_two_scope_keys, &first));

    // One scope visits the key twice.
    two_scope_keys const same_scope = {&slot, &state, twice, 2, NULL, 0};
    TEST_CHECK(panics(&t, run_two_scope_keys, &same_scope));
    TEST_CHECK(strstr(panic_message, "A key was visited twice") != NULL);
    TEST_MSG("message: %s", panic_message);

    // Each of two scopes of the key space visits it once.
    two_scope_keys const two_scopes = {&slot, &state, once, 1, once, 1};
    TEST_CHECK(panics(&t, run_two_scope_keys, &two_scopes));
    TEST_CHECK(strstr(panic_message, "A key was visited twice") != NULL);
    TEST_MSG("message: %s", panic_message);

    // The key's block was only ever created once.
    TEST_CHECK(state.ptr_count == 1);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.destroy_state.count == 1);
    substrate_fixture_destroy(&t);
}

// Run a refresh over a root block of the type in `data` (an
// `alia_substrate_block_type_slot`), which discovers the type if the slot is
// empty, and then sweep.
static void
run_refresh_and_sweep(substrate_fixture* t, void const* data)
{
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        (alia_substrate_block_type_slot*) data,
        NO_SITE);
    alia_substrate_end_block(kernel);
    alia_test_substrate_fixture_finish_traversal(t->fixture);
    alia_substrate_sweep_system(
        alia_test_substrate_fixture_system(t->fixture));
}

static void
test_incomplete_refresh_sweep_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot slot = {0};

    // Only a complete refresh can be swept.
    TEST_CHECK(panics(&t, run_refresh_and_sweep, &slot));
    TEST_CHECK(
        strstr(panic_message, "The substrate was swept after a refresh")
        != NULL);
    TEST_MSG("message: %s", panic_message);
    TEST_CHECK(!panics(&t, run_refresh_and_sweep, &slot));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

#endif

static void
test_mount_point_of_another_type_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    // The root mount point gets a block of the first type, and then a pass
    // begins a block of the second type there.
    alia_substrate_block_type_slot first_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot second_slot = layout_slot(256u, 16u);
    sized_pass const first = {&first_slot, NULL, 0};
    sized_pass const second = {&second_slot, NULL, 0};
    TEST_CHECK(!panics(&t, run_sized_pass, &first));
    TEST_CHECK(panics(&t, run_sized_pass, &second));
    TEST_CHECK(
        strstr(
            panic_message, "A mount point holds a block of a different type")
        != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

#endif

#if !ALIA_DEVELOPMENT && ALIA_HARDENED

// Without development checks, every use is still checked against the type
// and size of its field (but not against its site). In each case below, the
// first pass records the type's fields, and the second differs from them in
// one way.
static void
test_substrate_hardened_field_checks(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    test_state state;
    memset(&state, 0, sizeof(state));
    size_t const size = sizeof(test_object);

    typed_field const plain[] = {{&test_object_memory_type, size}};
    typed_field const cleaned[] = {{&test_object_type, size}};

    // A field with a cleanup function where the type has a plain field of
    // the same size
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_pass const recorded = {&slot, plain, 1, &state};
        typed_pass const changed = {&slot, cleaned, 1, &state};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block's fields don't match its type")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
        TEST_CHECK(state.count == 0);
    }

    // A plain field where the type has one with a cleanup function
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_pass const recorded = {&slot, cleaned, 1, &state};
        typed_pass const changed = {&slot, plain, 1, &state};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block's fields don't match its type")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        // The object that the first pass initialized is still there to be
        // cleaned up.
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
        TEST_CHECK(state.count == 1);
    }

    // A plain field of another type, with the same size - Neither has a
    // cleanup function, but its value would be read as the wrong type.
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_field const recorded_fields[] = {{&bytes_type, size}};
        typed_pass const recorded = {&slot, recorded_fields, 1, &state};
        typed_pass const changed = {&slot, plain, 1, &state};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block's fields don't match its type")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    // A field of the same type with another size
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_field const recorded_fields[] = {{&bytes_type, 32u}};
        typed_field const changed_fields[] = {{&bytes_type, 48u}};
        typed_pass const recorded = {&slot, recorded_fields, 1, &state};
        typed_pass const changed = {&slot, changed_fields, 1, &state};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block's fields don't match its type")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    // The right number of fields, but with an empty one where the type has
    // its last field with a cleanup function
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_field const recorded_fields[]
            = {{&bytes_type, 32u}, {&test_object_type, size}};
        typed_field const changed_fields[]
            = {{&bytes_type, 32u}, {&bytes_type, 0u}};
        typed_pass const recorded = {&slot, recorded_fields, 2, &state};
        typed_pass const changed = {&slot, changed_fields, 2, &state};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block's fields don't match its type")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
        TEST_CHECK(state.count == 2);
    }

    // More fields than the type has
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_field const recorded_fields[] = {{&bytes_type, 32u}};
        typed_field const changed_fields[]
            = {{&bytes_type, 32u}, {&bytes_type, 32u}};
        typed_pass const recorded = {&slot, recorded_fields, 1, &state};
        typed_pass const changed = {&slot, changed_fields, 2, &state};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block used more fields than its type has")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    substrate_fixture_destroy(&t);
}

// Inline uses make the same checks. A use that fails them goes to the
// exported function, which reports it.
static void
test_substrate_hardened_inline_checks(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    test_state state;
    memset(&state, 0, sizeof(state));
    size_t const size = sizeof(test_object);

    typed_field const plain[] = {{&test_object_memory_type, size}};
    typed_field const cleaned[] = {{&test_object_type, size}};

    // A field of a type with a fixed size where the type has one of another
    // type (which only compares the types)
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_pass const recorded = {&slot, cleaned, 1, &state, 1};
        typed_pass const changed = {&slot, plain, 1, &state, 1};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block's fields don't match its type")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
        TEST_CHECK(state.count == 1);
    }

    // A field whose type only differs in its flags, so its uses would report
    // different resets than the ones that happen to it
    for (int inline_uses = 0; inline_uses != 2; ++inline_uses)
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_field const cached[] = {{&test_object_cache_type, size}};
        typed_pass const recorded = {&slot, cleaned, 1, &state, inline_uses};
        typed_pass const changed = {&slot, cached, 1, &state, inline_uses};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block's fields don't match its type")
            != NULL);
        TEST_CHECK(strstr(panic_message, "(flags 0x") != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    // A copy of the recorded type, which matches
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_field const copied[] = {{&test_object_memory_type_copy, size}};
        typed_pass const recorded = {&slot, plain, 1, &state, 1};
        typed_pass const changed = {&slot, copied, 1, &state, 1};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(!panics(&t, run_typed_pass, &changed));
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    // A field of the same type (whose fields vary in size) with another size
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_field const recorded_fields[] = {{&bytes_type, 32u}};
        typed_field const changed_fields[] = {{&bytes_type, 48u}};
        typed_pass const recorded = {&slot, recorded_fields, 1, &state, 1};
        typed_pass const changed = {&slot, changed_fields, 1, &state, 1};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block's fields don't match its type")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    // More fields than the type has
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
        typed_field const changed_fields[] = {plain[0], plain[0]};
        typed_pass const recorded = {&slot, plain, 1, &state, 1};
        typed_pass const changed = {&slot, changed_fields, 2, &state, 1};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(panic_message, "A block used more fields than its type has")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    }

    substrate_fixture_destroy(&t);
}

#endif

#if ALIA_DEVELOPMENT

// a pass over the root block that uses one field of type `field` and size
// `size` at `site`
typedef struct field_pass
{
    alia_substrate_block_type_slot* slot;
    alia_substrate_field_type const* field;
    size_t size;
    alia_substrate_site site;
} field_pass;

static void
run_field_pass(substrate_fixture* t, void const* data)
{
    field_pass const* pass = (field_pass const*) data;
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        pass->slot,
        NO_SITE);
    alia_substrate_use_sized(kernel, pass->field, pass->size, pass->site);
    alia_substrate_end_block(kernel);
}

// Run a pass over the root block (of the type in `slot`) that uses one field
// of type `field` and size `size` at `site`, and return whether it panicked.
static int
pass_panics(
    substrate_fixture* t,
    alia_substrate_block_type_slot* slot,
    alia_substrate_field_type const* field,
    size_t size,
    alia_substrate_site site)
{
    field_pass const pass = {slot, field, size, site};
    return panics(t, run_field_pass, &pass);
}

static void
test_substrate_identity_validation(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_site const site_a
        = {.file = "a.c", .label = NULL, .line = 1, .column = 1};
    alia_substrate_site const site_b
        = {.file = "a.c", .label = NULL, .line = 2, .column = 1};
    alia_substrate_block_type_slot slot = layout_slot(256u, 16u);

    alia_substrate_field_type const* const memory = &test_object_memory_type;
    size_t const size = sizeof(test_object);

    // The first pass records the block's fields.
    TEST_CHECK(!pass_panics(&t, &slot, memory, size, site_a));

    // The same field at the same site matches, and so does one at an empty
    // site.
    TEST_CHECK(!pass_panics(&t, &slot, memory, size, site_a));
    TEST_CHECK(!pass_panics(&t, &slot, memory, size, NO_SITE));

    // A field of another type doesn't match, even if it's the same size.
    TEST_CHECK(pass_panics(&t, &slot, &test_object_type, size, site_a));
    TEST_CHECK(strstr(panic_message, "don't match its type") != NULL);
    TEST_MSG("message: %s", panic_message);

    // Neither does a field of the same type with a different size.
    TEST_CHECK(pass_panics(&t, &slot, memory, size + 16, site_a));
    TEST_CHECK(strstr(panic_message, "don't match its type") != NULL);
    TEST_MSG("message: %s", panic_message);

    // Nor does the same field at another site. The message names both.
    TEST_CHECK(pass_panics(&t, &slot, memory, size, site_b));
    TEST_CHECK(strstr(panic_message, "a.c:1") != NULL);
    TEST_CHECK(strstr(panic_message, "a.c:2") != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_extra_field_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    // The first pass records one field, and a later one uses a second. The
    // type has room for it, so only validation catches it.
    alia_substrate_block_type_slot slot = layout_slot(256u, 16u);
    size_t const sizes[] = {32u, 32u};
    sized_pass const one = {&slot, sizes, 1};
    sized_pass const two = {&slot, sizes, 2};
    TEST_CHECK(!panics(&t, run_sized_pass, &one));
    TEST_CHECK(panics(&t, run_sized_pass, &two));
    TEST_CHECK(
        strstr(panic_message, "A block used more fields than its type has")
        != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// a pass over the root block, which holds a mount point for a child block
typedef struct child_pass
{
    alia_substrate_block_type_slot* root_slot;
    // slot of the child's type, or null to leave the child out
    alia_substrate_block_type_slot* child_slot;
    // whether the pass deactivates the child's mount point first
    bool deactivate;
} child_pass;

static void
run_child_pass(substrate_fixture* t, void const* data)
{
    child_pass const* pass = (child_pass const*) data;
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        pass->root_slot,
        NO_SITE);
    alia_substrate_mount_point* mount
        = alia_substrate_use_mount_point(kernel, NO_SITE);
    if (pass->deactivate)
    {
        alia_substrate_deactivate_mount_point(
            alia_test_substrate_fixture_system(t->fixture), mount);
    }
    if (pass->child_slot)
    {
        alia_substrate_begin_block(kernel, mount, pass->child_slot, NO_SITE);
        alia_substrate_end_block(kernel);
    }
    alia_substrate_end_block(kernel);
}

static void
test_substrate_lifecycle_outside_refresh_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_event input_event;
    memset(&input_event, 0, sizeof(input_event));
    input_event.category = ALIA_CATEGORY_INPUT;
    alia_event_traversal input_traversal;
    memset(&input_traversal, 0, sizeof(input_traversal));
    input_traversal.event = &input_event;

    alia_substrate_block_type_slot root_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(64u, 16u);
    alia_substrate_block_type_slot undiscovered_slot = {0};
    child_pass const without_child = {&root_slot, NULL, false};
    child_pass const with_child = {&root_slot, &child_slot, false};
    child_pass const deactivating = {&root_slot, NULL, true};
    child_pass const discovering = {&root_slot, &undiscovered_slot, false};

    // A refresh creates the root block, and an input pass that follows it
    // is fine.
    TEST_CHECK(!panics(&t, run_child_pass, &without_child));
    t.ctx.kernel.events = &input_traversal;
    t.ctx.kernel.refresh = false;
    TEST_CHECK(!panics(&t, run_child_pass, &without_child));

    // But an input pass can't create a block or discover one.
    TEST_CHECK(panics(&t, run_child_pass, &with_child));
    TEST_CHECK(strstr(panic_message, "created outside") != NULL);
    TEST_MSG("message: %s", panic_message);
    TEST_CHECK(panics(&t, run_child_pass, &discovering));
    TEST_CHECK(strstr(panic_message, "discovered outside") != NULL);
    TEST_MSG("message: %s", panic_message);

    // Refreshes create the child and then deactivate it, and an input pass
    // can't reactivate it either.
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    TEST_CHECK(!panics(&t, run_child_pass, &with_child));
    TEST_CHECK(!panics(&t, run_child_pass, &deactivating));
    t.ctx.kernel.events = &input_traversal;
    t.ctx.kernel.refresh = false;
    TEST_CHECK(panics(&t, run_child_pass, &with_child));
    TEST_CHECK(strstr(panic_message, "reactivated outside") != NULL);
    TEST_MSG("message: %s", panic_message);

    // A refresh can.
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    TEST_CHECK(!panics(&t, run_child_pass, &with_child));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// how `run_component_pass` uses component markers
typedef enum component_pass
{
    // A component begins and ends around an instance ID.
    COMPONENT_AROUND_ID,
    // A component begins and the block ends before it does.
    COMPONENT_NOT_ENDED,
    // A component ends twice, so its second end has no beginning in the
    // block.
    COMPONENT_ENDED_TWICE,
    // The ID is used without the component.
    COMPONENT_SKIPPED,
    // A component with another name begins around the ID.
    COMPONENT_RENAMED,
    // The component ends before the ID rather than after it.
    COMPONENT_ENDED_EARLY
} component_pass;

static alia_substrate_block_type_slot component_slot = {0};

// module of the components in these tests
static alia_module const lib_module = {.name = "lib"};

static void
run_component_pass(substrate_fixture* t, void const* data)
{
    component_pass const pass = *(component_pass const*) data;
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_mount(t->fixture),
        &component_slot,
        NO_SITE);
    if (pass == COMPONENT_RENAMED)
        alia_substrate_begin_component(
            kernel, &lib_module, ALIA_SITE("gadget"));
    else if (pass != COMPONENT_SKIPPED)
        alia_substrate_begin_component(
            kernel, &lib_module, ALIA_SITE("widget"));
    if (pass == COMPONENT_ENDED_EARLY)
        alia_substrate_end_component(kernel);
    (void) alia_substrate_use_id(kernel, NO_SITE);
    if (pass != COMPONENT_NOT_ENDED && pass != COMPONENT_SKIPPED
        && pass != COMPONENT_ENDED_EARLY)
    {
        alia_substrate_end_component(kernel);
    }
    if (pass == COMPONENT_ENDED_TWICE)
        alia_substrate_end_component(kernel);
    alia_substrate_end_block(kernel);
}

static void
test_substrate_components(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    // Discovery and a normal pass both run without complaint.
    component_pass const balanced = COMPONENT_AROUND_ID;
    TEST_CHECK(!panics(&t, run_component_pass, &balanced));
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    TEST_CHECK(!panics(&t, run_component_pass, &balanced));
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    TEST_CHECK(!panics(&t, run_component_pass, &balanced));
    alia_test_substrate_fixture_finish_traversal(t.fixture);

    // The walk lists the markers around the ID, which is the block's only
    // field.
    alia_substrate_block const* root = alia_substrate_root_block(system);
    TEST_ASSERT(root != NULL);
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, root, &info);
    TEST_CHECK(info.field_count == 1u);
    TEST_CHECK(info.marker_count == 2u);
    alia_substrate_field_info field;
    alia_substrate_get_field_info(system, root, 0, &field);
    TEST_CHECK(field.kind == ALIA_SUBSTRATE_FIELD_INSTANCE_ID);
    alia_substrate_marker_info marker;
    alia_substrate_get_marker_info(system, root, 0, &marker);
    TEST_CHECK(marker.kind == ALIA_SUBSTRATE_MARKER_COMPONENT_BEGIN);
    TEST_CHECK(marker.field_index == 0u);
    TEST_CHECK(marker.module == &lib_module);
    TEST_CHECK(marker.site.label && strcmp(marker.site.label, "widget") == 0);
    alia_substrate_get_marker_info(system, root, 1, &marker);
    TEST_CHECK(marker.kind == ALIA_SUBSTRATE_MARKER_COMPONENT_END);
    TEST_CHECK(marker.field_index == 1u);

    // A component has to end in the block that it began in.
    component_pass const not_ended = COMPONENT_NOT_ENDED;
    TEST_CHECK(panics(&t, run_component_pass, &not_ended));
    TEST_CHECK(strstr(panic_message, "didn't end in it") != NULL);
    TEST_MSG("message: %s", panic_message);
    component_pass const ended_twice = COMPONENT_ENDED_TWICE;
    TEST_CHECK(panics(&t, run_component_pass, &ended_twice));
    TEST_CHECK(strstr(panic_message, "didn't begin in") != NULL);
    TEST_MSG("message: %s", panic_message);

    // Markers are checked against the type like fields are, including where
    // they are among the fields.
    component_pass const skipped = COMPONENT_SKIPPED;
    TEST_CHECK(panics(&t, run_component_pass, &skipped));
    TEST_CHECK(
        strstr(panic_message, "didn't reach all of its component markers")
        != NULL);
    TEST_MSG("message: %s", panic_message);
    component_pass const renamed = COMPONENT_RENAMED;
    TEST_CHECK(panics(&t, run_component_pass, &renamed));
    TEST_CHECK(
        strstr(panic_message, "component markers don't match its type")
        != NULL);
    TEST_CHECK(strstr(panic_message, "lib/gadget") != NULL);
    TEST_MSG("message: %s", panic_message);
    component_pass const ended_early = COMPONENT_ENDED_EARLY;
    TEST_CHECK(panics(&t, run_component_pass, &ended_early));
    TEST_CHECK(
        strstr(panic_message, "component markers don't match its type")
        != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
run_walk_during_pass(substrate_fixture* t, void const* data)
{
    (void) data;
    alia_substrate_root_block(alia_test_substrate_fixture_system(t->fixture));
}

static void
test_substrate_walk_during_pass_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    TEST_CHECK(panics(&t, run_walk_during_pass, NULL));
    TEST_CHECK(strstr(panic_message, "while a pass") != NULL);
    TEST_MSG("message: %s", panic_message);

    substrate_fixture_destroy(&t);
}

#endif

// --------- modified state ---------

// field type for plain state, which has no cleanup function, so its bytes say
// whether it's modified
static alia_substrate_field_type const plain_state_type
    = {.alignment = _Alignof(int),
       .size = sizeof(int),
       .cleanup = NULL,
       .name = "plain state",
       .describe = NULL,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_STATE};

// object that reports whether it's modified through its cleanup function
typedef struct reporting_object
{
    bool modified;
    // number of cleanups short of destruction
    int cleanups;
} reporting_object;

static bool
reporting_object_cleanup(
    alia_substrate_system* system, void* p, alia_substrate_field_flags_t bits)
{
    (void) system;
    reporting_object* obj = (reporting_object*) p;
    if (!(bits & ALIA_SUBSTRATE_LIFETIME_BITS))
        ++obj->cleanups;
    // The substrate only listens to this on deactivation.
    return obj->modified;
}

static alia_substrate_field_type const reporting_object_type
    = {.alignment = _Alignof(reporting_object),
       .size = sizeof(reporting_object),
       .cleanup = reporting_object_cleanup,
       .name = "reporting object",
       .describe = NULL,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_CACHE_CLEARED
              | ALIA_SUBSTRATE_ROLE_STATE};

// field type for a cache with the block lifetime, which has no cleanup
// function
static alia_substrate_field_type const plain_block_cache_type
    = {.alignment = _Alignof(int),
       .size = sizeof(int),
       .cleanup = NULL,
       .name = "plain block cache",
       .describe = NULL,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_CACHE};

// a root block with a conditional child block, whose fields hold state
typedef struct modified_fixture
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot;
    alia_substrate_block_type_slot child_slot;
    alia_substrate_mount_point* child;
    int* plain;
    reporting_object* reporting;
    // bytes of a field without a role
    uint8_t* untyped;
    int* cache;
} modified_fixture;

// Run a refresh pass that visits the child block if `visit_child` is set and
// deactivates it otherwise (as `ALIA_IF` does). Then finish the traversal, so
// that the substrate can be walked.
static void
run_modified_pass(modified_fixture* m, bool visit_child)
{
    alia_kernel_context* ctx = alia_ctx_kernel(&m->t.ctx);
    alia_test_substrate_fixture_reset_traversal(m->t.fixture, true);
    alia_stack_reset(&m->t.stack);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(m->t.fixture),
        &m->root_slot,
        NO_SITE);
    m->child = alia_substrate_use_mount_point(ctx, NO_SITE);
    if (visit_child)
    {
        alia_substrate_begin_block(ctx, m->child, &m->child_slot, NO_SITE);
        m->plain
            = (int*) alia_substrate_use(ctx, &plain_state_type, NO_SITE).ptr;
        m->reporting = (reporting_object*) alia_substrate_use(
                           ctx, &reporting_object_type, NO_SITE)
                           .ptr;
        m->untyped = (uint8_t*) use_bytes(ctx, 16u).ptr;
        m->cache
            = (int*) alia_substrate_use(ctx, &plain_block_cache_type, NO_SITE)
                  .ptr;
        alia_substrate_end_block(ctx);
    }
    else
    {
        alia_substrate_deactivate_mount_point(
            alia_test_substrate_fixture_system(m->t.fixture), m->child);
    }
    alia_substrate_end_block(ctx);
    alia_test_substrate_fixture_finish_traversal(m->t.fixture);
}

// Get the walk's information about the block in `mount`.
static alia_substrate_block_info
mount_block_info(modified_fixture* m, alia_substrate_mount_point const* mount)
{
    alia_substrate_block_info info;
    alia_substrate_get_block_info(
        alia_test_substrate_fixture_system(m->t.fixture), mount->block, &info);
    return info;
}

static void
test_substrate_modified_state(void)
{
    modified_fixture m;
    memset(&m, 0, sizeof(m));
    substrate_fixture_init(&m.t);
    m.root_slot = layout_slot(256u, 16u);
    m.child_slot = layout_slot(256u, 16u);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(m.t.fixture);
    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(m.t.fixture);

    // A new block holds nothing but zeros, so it isn't modified. The bytes of
    // a field whose role isn't state don't count, even if it has the block
    // lifetime.
    run_modified_pass(&m, true);
    m.untyped[0] = 1;
    *m.cache = 1;
    run_modified_pass(&m, false);
    TEST_CHECK(*m.cache == 1);
    alia_substrate_block_info info = mount_block_info(&m, m.child);
    TEST_CHECK(!info.active);
    TEST_CHECK(!info.modified);

    // A nonzero state field without a cleanup function is modified.
    run_modified_pass(&m, true);
    *m.plain = 3;
    run_modified_pass(&m, false);
    TEST_CHECK(mount_block_info(&m, m.child).modified);

    // Reactivating the block clears its answer, and setting the state back
    // to zero makes it unmodified again.
    run_modified_pass(&m, true);
    info = mount_block_info(&m, m.child);
    TEST_CHECK(info.active);
    TEST_CHECK(!info.modified);
    *m.plain = 0;
    run_modified_pass(&m, false);
    TEST_CHECK(!mount_block_info(&m, m.child).modified);

    // A cleanup function's answer counts on deactivation.
    run_modified_pass(&m, true);
    m.reporting->modified = true;
    run_modified_pass(&m, false);
    TEST_CHECK(mount_block_info(&m, m.child).modified);

    // Deactivating the root reaches the child through its mount point. The
    // child is already inactive, so it answers from its recorded bit without
    // being cleaned up again.
    int const cleanups = m.reporting->cleanups;
    alia_substrate_deactivate_mount_point(system, root);
    TEST_CHECK(mount_block_info(&m, root).modified);
    TEST_CHECK(m.reporting->cleanups == cleanups);

    // An active child is walked, and its answer comes up through the mount
    // point.
    run_modified_pass(&m, true);
    TEST_CHECK(mount_block_info(&m, root).active);
    alia_substrate_deactivate_mount_point(system, root);
    TEST_CHECK(mount_block_info(&m, root).modified);
    TEST_CHECK(mount_block_info(&m, m.child).modified);

    run_modified_pass(&m, true);
    m.reporting->modified = false;
    alia_substrate_deactivate_mount_point(system, root);
    TEST_CHECK(!mount_block_info(&m, root).modified);
    TEST_CHECK(!mount_block_info(&m, m.child).modified);

    // Other levels of cleanup ignore the answer.
    run_modified_pass(&m, true);
    m.reporting->modified = true;
    alia_substrate_clear_caches(system);
    TEST_CHECK(!mount_block_info(&m, root).modified);

    alia_test_substrate_fixture_cleanup_root_block(m.t.fixture);
    substrate_fixture_destroy(&m.t);
}

// field type for plain transient state, which has no cleanup function, so
// the substrate zeroes it on deactivation
static alia_substrate_field_type const plain_transient_type = {
    .alignment = _Alignof(int),
    .size = sizeof(int),
    .cleanup = NULL,
    .name = "plain transient state",
    .describe = NULL,
    .flags = ALIA_SUBSTRATE_LIFETIME_ACTIVATION | ALIA_SUBSTRATE_ROLE_STATE};

// Run a refresh pass whose root block has a child block with a transient
// field, and return the field. If `visit_child` isn't set, deactivate the
// child instead and return null.
static int*
run_transient_pass(
    substrate_fixture* t,
    alia_substrate_block_type_slot* root_slot,
    alia_substrate_block_type_slot* child_slot,
    alia_substrate_mount_point** child,
    bool visit_child)
{
    alia_kernel_context* ctx = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(t->fixture),
        root_slot,
        NO_SITE);
    *child = alia_substrate_use_mount_point(ctx, NO_SITE);
    int* transient = NULL;
    if (visit_child)
    {
        alia_substrate_begin_block(ctx, *child, child_slot, NO_SITE);
        transient
            = (int*) alia_substrate_use(ctx, &plain_transient_type, NO_SITE)
                  .ptr;
        alia_substrate_end_block(ctx);
    }
    else
    {
        alia_substrate_deactivate_mount_point(
            alia_test_substrate_fixture_system(t->fixture), *child);
    }
    alia_substrate_end_block(ctx);
    alia_test_substrate_fixture_finish_traversal(t->fixture);
    return transient;
}

static void
test_substrate_transient_state(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot root_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);
    alia_substrate_mount_point* child = NULL;

    int* transient
        = run_transient_pass(&t, &root_slot, &child_slot, &child, true);
    TEST_ASSERT(transient != NULL);
    *transient = 7;

    // Deactivation zeroes the field, and it doesn't count as modified state.
    run_transient_pass(&t, &root_slot, &child_slot, &child, false);
    TEST_CHECK(*transient == 0);
    alia_substrate_block_info info;
    alia_substrate_get_block_info(
        alia_test_substrate_fixture_system(t.fixture), child->block, &info);
    TEST_CHECK(!info.active);
    TEST_CHECK(!info.modified);

    // The block keeps the field, so the next visit sees it zeroed.
    int* again = run_transient_pass(&t, &root_slot, &child_slot, &child, true);
    TEST_CHECK(again == transient);
    TEST_CHECK(*again == 0);

    // Clearing caches leaves transient state alone.
    *again = 9;
    alia_substrate_clear_caches(alia_test_substrate_fixture_system(t.fixture));
    TEST_CHECK(*again == 9);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// --------- lifetimes and lifecycle bits ---------

// a cleanup that `logged_cleanup` recorded
typedef struct logged_cleanup_entry
{
    // tag of the field that was cleaned up
    int tag;
    alia_substrate_field_flags_t bits;
} logged_cleanup_entry;

// cleanups that `logged_cleanup` has recorded
static logged_cleanup_entry cleanup_log[16];
static int cleanup_log_count = 0;

// Record a cleanup of a logged field (an int that holds its tag).
static bool
logged_cleanup(
    alia_substrate_system* system, void* p, alia_substrate_field_flags_t bits)
{
    (void) system;
    TEST_ASSERT(cleanup_log_count < 16);
    cleanup_log[cleanup_log_count++]
        = (logged_cleanup_entry) {.tag = *(int*) p, .bits = bits};
    return false;
}

// Check that the cleanups since the last check were those in `expected` (of
// `count` entries), in order, and clear the log.
static void
check_cleanup_log(logged_cleanup_entry const* expected, int count)
{
    TEST_CHECK(cleanup_log_count == count);
    for (int i = 0; i != count && i != cleanup_log_count; ++i)
    {
        TEST_CHECK(cleanup_log[i].tag == expected[i].tag);
        TEST_CHECK(cleanup_log[i].bits == expected[i].bits);
        TEST_MSG(
            "entry %d: tag %d, bits 0x%x",
            i,
            cleanup_log[i].tag,
            (unsigned) cleanup_log[i].bits);
    }
    cleanup_log_count = 0;
}

// a logged cache, which opts into the lifecycle bits of its uses
static alia_substrate_field_type const logged_cache_type = {
    .alignment = _Alignof(int),
    .size = sizeof(int),
    .cleanup = logged_cleanup,
    .name = "logged cache",
    .describe = NULL,
    .flags = ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_CREATED
           | ALIA_SUBSTRATE_REACTIVATED | ALIA_SUBSTRATE_CACHE_CLEARED
           | ALIA_SUBSTRATE_ROLE_CACHE};

// logged transient state, which opts into nothing
static alia_substrate_field_type const logged_transient_type = {
    .alignment = _Alignof(int),
    .size = sizeof(int),
    .cleanup = logged_cleanup,
    .name = "logged transient state",
    .describe = NULL,
    .flags = ALIA_SUBSTRATE_LIFETIME_ACTIVATION | ALIA_SUBSTRATE_ROLE_STATE};

// logged state, which opts into cache clears (and hears about deactivations,
// since it's state with the block lifetime)
static alia_substrate_field_type const logged_state_type
    = {.alignment = _Alignof(int),
       .size = sizeof(int),
       .cleanup = logged_cleanup,
       .name = "logged state",
       .describe = NULL,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_CACHE_CLEARED
              | ALIA_SUBSTRATE_ROLE_STATE};

// tags of the logged fields
enum
{
    CACHE_TAG = 1,
    TRANSIENT_TAG = 2,
    STATE_TAG = 3
};

// Run a refresh pass whose root block has a child block with a logged cache,
// logged transient state and logged state (in that order), and store their
// uses in `uses`. Each field gets its tag when it's new.
static void
run_lifecycle_pass(
    substrate_fixture* t,
    alia_substrate_block_type_slot* root_slot,
    alia_substrate_block_type_slot* child_slot,
    alia_substrate_mount_point** child,
    alia_substrate_field_use uses[3])
{
    alia_kernel_context* ctx = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(t->fixture),
        root_slot,
        NO_SITE);
    *child = alia_substrate_use_mount_point(ctx, NO_SITE);
    alia_substrate_begin_block(ctx, *child, child_slot, NO_SITE);
    alia_substrate_field_type const* const types[3]
        = {&logged_cache_type, &logged_transient_type, &logged_state_type};
    for (int i = 0; i != 3; ++i)
    {
        uses[i] = alia_substrate_use(ctx, types[i], NO_SITE);
        if (alia_substrate_field_is_new(uses[i]))
            *(int*) uses[i].ptr = i + 1;
    }
    alia_substrate_end_block(ctx);
    alia_substrate_end_block(ctx);
    alia_test_substrate_fixture_finish_traversal(t->fixture);
}

static void
test_substrate_lifetimes_and_lifecycle_bits(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    alia_substrate_block_type_slot root_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);
    alia_substrate_mount_point* child = NULL;
    alia_substrate_field_use uses[3];
    cleanup_log_count = 0;

    // Creation resets every field and reports `CREATED` to the cache, which
    // opts into it.
    run_lifecycle_pass(&t, &root_slot, &child_slot, &child, uses);
    TEST_CHECK(
        uses[0].flags
        == (ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_CREATED));
    TEST_CHECK(uses[1].flags == ALIA_SUBSTRATE_LIFETIME_ACTIVATION);
    TEST_CHECK(uses[2].flags == ALIA_SUBSTRATE_LIFETIME_BLOCK);

    // Nothing happens on the next pass, so no use has any bits set.
    run_lifecycle_pass(&t, &root_slot, &child_slot, &child, uses);
    for (int i = 0; i != 3; ++i)
        TEST_CHECK(uses[i].flags == 0);
    int* const cache = (int*) uses[0].ptr;
    int* const transient = (int*) uses[1].ptr;
    int* const state = (int*) uses[2].ptr;

    // A cache clear resets the cache, which is zeroed, and the state hears
    // about it. (The cache also opts into the clear's lifecycle bit.) Fields
    // are cleaned up in reverse order.
    alia_substrate_clear_caches(system);
    {
        logged_cleanup_entry const expected[]
            = {{STATE_TAG, ALIA_SUBSTRATE_CACHE_CLEARED},
               {CACHE_TAG,
                ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_CACHE_CLEARED}};
        check_cleanup_log(expected, 2);
    }
    TEST_CHECK(*cache == 0);
    TEST_CHECK(*transient == TRANSIENT_TAG);

    // Clearing the caches again before the block is traversed does nothing.
    alia_substrate_clear_caches(system);
    check_cleanup_log(NULL, 0);

    // Deactivation resets the transient state and tells the state, but it
    // skips the cache, which is still reset.
    alia_substrate_deactivate_mount_point(system, child);
    {
        logged_cleanup_entry const expected[]
            = {{STATE_TAG,
                ALIA_SUBSTRATE_CACHE_CLEARED | ALIA_SUBSTRATE_DEACTIVATED},
               {TRANSIENT_TAG, ALIA_SUBSTRATE_LIFETIME_ACTIVATION}};
        check_cleanup_log(expected, 2);
    }
    TEST_CHECK(*transient == 0);
    TEST_CHECK(*state == STATE_TAG);

    // Reactivation reports both resets, and the lifecycle bits that each
    // field opts into.
    run_lifecycle_pass(&t, &root_slot, &child_slot, &child, uses);
    TEST_CHECK(
        uses[0].flags
        == (ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_REACTIVATED
            | ALIA_SUBSTRATE_CACHE_CLEARED));
    TEST_CHECK(uses[1].flags == ALIA_SUBSTRATE_LIFETIME_ACTIVATION);
    TEST_CHECK(uses[2].flags == ALIA_SUBSTRATE_CACHE_CLEARED);
    TEST_CHECK(*cache == CACHE_TAG);
    TEST_CHECK(*transient == TRANSIENT_TAG);
    check_cleanup_log(NULL, 0);

    // The bits are only reported once.
    run_lifecycle_pass(&t, &root_slot, &child_slot, &child, uses);
    for (int i = 0; i != 3; ++i)
        TEST_CHECK(uses[i].flags == 0);

    // A deactivation clears the caches itself, so it reports that too, both
    // when it happens and on reactivation.
    alia_substrate_deactivate_mount_point(system, child);
    {
        logged_cleanup_entry const expected[]
            = {{STATE_TAG,
                ALIA_SUBSTRATE_CACHE_CLEARED | ALIA_SUBSTRATE_DEACTIVATED},
               {TRANSIENT_TAG, ALIA_SUBSTRATE_LIFETIME_ACTIVATION},
               {CACHE_TAG,
                ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_CACHE_CLEARED}};
        check_cleanup_log(expected, 3);
    }
    run_lifecycle_pass(&t, &root_slot, &child_slot, &child, uses);
    TEST_CHECK(
        uses[0].flags
        == (ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_REACTIVATED
            | ALIA_SUBSTRATE_CACHE_CLEARED));
    TEST_CHECK(uses[1].flags == ALIA_SUBSTRATE_LIFETIME_ACTIVATION);
    TEST_CHECK(uses[2].flags == ALIA_SUBSTRATE_CACHE_CLEARED);

    // Destroying an inactive block only resets what deactivation didn't.
    alia_substrate_deactivate_mount_point(system, child);
    cleanup_log_count = 0;
    alia_substrate_reset_mount_point(system, child);
    {
        logged_cleanup_entry const expected[]
            = {{STATE_TAG, ALIA_SUBSTRATE_LIFETIME_BLOCK}};
        check_cleanup_log(expected, 1);
    }

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// slot for the keyed blocks of `test_substrate_modified_state_in_key_scope`
static alia_substrate_block_type_slot modified_keyed_slot = {0};

// Run a refresh pass whose root block has a key scope that visits keys 1 and
// 2, each with a plain state field, and return the state of key 2.
static int*
run_modified_keyed_pass(
    substrate_fixture* t, alia_substrate_block_type_slot* root_slot)
{
    alia_kernel_context* ctx = alia_ctx_kernel(&t->ctx);
    ensure_layout_slot(&modified_keyed_slot, 64u, 16u, LAYOUT_MAX_FIELDS);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(t->fixture),
        root_slot,
        NO_SITE);
    alia_instance_id const space = alia_substrate_use_id(ctx, NO_SITE);
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        ctx, space, ALIA_SUBSTRATE_RETAIN_NONE, NO_SITE);
    int* state = NULL;
    for (uint64_t key = 1; key <= 2; ++key)
    {
        alia_substrate_begin_keyed_block(
            ctx, scope, alia_id_make_u64(key), &modified_keyed_slot, NO_SITE);
        state = (int*) alia_substrate_use(ctx, &plain_state_type, NO_SITE).ptr;
        alia_substrate_end_keyed_block(ctx);
    }
    alia_substrate_end_key_scope(ctx, scope);
    alia_substrate_end_block(ctx);
    alia_test_substrate_fixture_finish_traversal(t->fixture);
    return state;
}

static void
test_substrate_modified_state_in_key_scope(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot root_slot = layout_slot(256u, 16u);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(t.fixture);
    alia_substrate_block_info info;

    // A scope whose keyed blocks hold no modified state isn't modified.
    run_modified_keyed_pass(&t, &root_slot);
    alia_substrate_deactivate_mount_point(system, root);
    alia_substrate_get_block_info(system, root->block, &info);
    TEST_CHECK(!info.modified);

    // A modified keyed block makes its scope's block modified.
    int* state = run_modified_keyed_pass(&t, &root_slot);
    *state = 5;
    alia_substrate_deactivate_mount_point(system, root);
    alia_substrate_get_block_info(system, root->block, &info);
    TEST_CHECK(info.modified);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// number of conditional branches that have been destroyed
static int destroyed_branches = 0;

static bool
branch_counter_cleanup(
    alia_substrate_system* system, void* p, alia_substrate_field_flags_t bits)
{
    (void) system;
    (void) p;
    (void) bits;
    // The field has the block lifetime and no role, so its cleanup is only
    // called when it's destroyed.
    ++destroyed_branches;
    return false;
}

// field that counts the destruction of its block
static alia_substrate_field_type const branch_counter_type
    = {.alignment = 1,
       .size = 1,
       .cleanup = branch_counter_cleanup,
       .name = "branch counter",
       .describe = NULL,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK};

// plain cached value, which is zeroed when its block's caches are cleared
static alia_substrate_field_type const branch_cache_type
    = {.alignment = _Alignof(int),
       .size = sizeof(int),
       .cleanup = NULL,
       .name = "branch cache",
       .describe = NULL,
       .flags = ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_ROLE_CACHE};

// a root block whose first field is a conditional with three branches, each
// with a plain state field and a cached value
typedef struct conditional_fixture
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot;
    alia_substrate_block_type_slot branch_slots[3];
    alia_substrate_retention_policy policy;
    // state of the branch that the most recent pass took, or null
    int* state;
    // cached value in the same branch
    int* cache;
    // whether to capture the path to `state`
    bool track_path;
    // the path to `state`, if `track_path` is set
    alia_captured_id path;
} conditional_fixture;

static void
conditional_fixture_init(
    conditional_fixture* s, alia_substrate_retention_policy policy)
{
    memset(s, 0, sizeof(*s));
    substrate_fixture_init(&s->t);
    s->root_slot = layout_slot(256u, 16u);
    for (int i = 0; i != 3; ++i)
        s->branch_slots[i] = layout_slot(64u, 16u);
    s->policy = policy;
}

// Begin a pass over the root block and its conditional. The conditional takes
// branch `index` (which uses the slot of branch `slot_index`), or none if
// `index` is negative. (The conditional uses the inline functions, which call
// the exported ones whenever they can't handle a call themselves, so this
// covers both.)
static void
traverse_conditional(conditional_fixture* s, int index, int slot_index)
{
    alia_kernel_context* ctx = alia_ctx_kernel(&s->t.ctx);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(s->t.fixture),
        &s->root_slot,
        NO_SITE);
    alia_substrate_conditional cond;
    alia_substrate_begin_conditional_inline(ctx, &cond, s->policy, NO_SITE);
    s->state = NULL;
    if (index >= 0)
    {
        alia_substrate_take_branch(
            ctx,
            &cond,
            (uint16_t) index,
            &s->branch_slots[slot_index],
            NO_SITE);
        s->state
            = (int*) alia_substrate_use(ctx, &plain_state_type, NO_SITE).ptr;
        if (s->track_path)
            capture_path(ctx, s->state, &s->path);
        s->cache
            = (int*) alia_substrate_use(ctx, &branch_cache_type, NO_SITE).ptr;
        alia_substrate_use(ctx, &branch_counter_type, NO_SITE);
    }
    alia_substrate_end_conditional_inline(ctx, &cond);
    alia_substrate_end_block(ctx);
}

// Run a refresh pass in which the conditional takes branch `index` (or none if
// it's negative), and finish its traversal without sweeping, as if the pass
// were incomplete.
static void
run_unswept_conditional_pass(conditional_fixture* s, int index)
{
    alia_test_substrate_fixture_reset_traversal(s->t.fixture, true);
    alia_stack_reset(&s->t.stack);
    traverse_conditional(s, index, index);
    alia_test_substrate_fixture_finish_traversal(s->t.fixture);
}

// Run a refresh pass in which the conditional takes branch `index` (or none if
// it's negative), and sweep after it, unless it discovered the branch.
static void
run_conditional_pass(conditional_fixture* s, int index)
{
    bool const discovers
        = index >= 0
       && alia_substrate_block_needs_discovery(&s->branch_slots[index]);
    run_unswept_conditional_pass(s, index);
    if (!discovers)
    {
        alia_substrate_sweep_system(
            alia_test_substrate_fixture_system(s->t.fixture));
    }
}

// Fill `children` with the branches that the walk lists under the
// conditional, and return how many there are.
static uint32_t
list_branches(conditional_fixture* s, alia_substrate_child_info* children)
{
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(s->t.fixture);
    alia_substrate_block const* root = alia_substrate_root_block(system);
    alia_substrate_field_info field;
    alia_substrate_get_field_info(system, root, 0, &field);
    uint32_t const count
        = alia_substrate_list_children(system, root, 0, 0, children, 4);
    TEST_CHECK(count == field.child_count);
    return count;
}

// Is the block that the walk reports as `child` modified?
static bool
branch_is_modified(
    conditional_fixture* s, alia_substrate_child_info const* child)
{
    alia_substrate_block_info info;
    alia_substrate_get_block_info(
        alia_test_substrate_fixture_system(s->t.fixture), child->block, &info);
    return info.modified;
}

// Is the block that the walk reports as `child` active?
static bool
branch_is_active(
    conditional_fixture* s, alia_substrate_child_info const* child)
{
    alia_substrate_block_info info;
    alia_substrate_get_block_info(
        alia_test_substrate_fixture_system(s->t.fixture), child->block, &info);
    return info.active;
}

static void
test_conditional_retains_all_branches(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);
    alia_substrate_child_info children[4];
    destroyed_branches = 0;

    // Branch 0 is created and holds its state while it stays current.
    run_conditional_pass(&s, 0);
    int* state0 = s.state;
    *state0 = 10;
    run_conditional_pass(&s, 0);
    TEST_CHECK(s.state == state0);
    TEST_CHECK(list_branches(&s, children) == 1);
    TEST_CHECK(!children[0].retained);

    // Taking branch 1 retains branch 0, which comes back with its state.
    run_conditional_pass(&s, 1);
    TEST_CHECK(s.state != state0);
    TEST_CHECK(*s.state == 0);
    *s.state = 11;
    TEST_CHECK(list_branches(&s, children) == 2);
    TEST_CHECK(branch_is_modified(&s, &children[1]));
    // The current branch has no entry in the store, but the retained one does,
    // and the conditional counts it as modified.
    TEST_CHECK(!children[0].retained && children[0].entry_size == 0);
    TEST_CHECK(children[1].retained && children[1].entry_size >= 64u);
    {
        alia_substrate_system* system
            = alia_test_substrate_fixture_system(s.t.fixture);
        alia_substrate_field_info field;
        alia_substrate_get_field_info(
            system, alia_substrate_root_block(system), 0, &field);
        TEST_CHECK(field.kind == ALIA_SUBSTRATE_FIELD_CONDITIONAL);
        TEST_CHECK(field.retained_count == 1);
        TEST_CHECK(field.modified_count == 1);
        TEST_CHECK(field.header_size != 0);
    }
    run_conditional_pass(&s, 0);
    TEST_CHECK(s.state == state0);
    TEST_CHECK(*s.state == 10);
    TEST_CHECK(destroyed_branches == 0);

    // Taking no branch keeps the current one too.
    run_conditional_pass(&s, -1);
    TEST_CHECK(list_branches(&s, children) == 2);
    TEST_CHECK(children[0].retained && children[1].retained);
    run_conditional_pass(&s, 1);
    TEST_CHECK(*s.state == 11);

    // Destroying the conditional's block destroys every branch.
    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    TEST_CHECK(destroyed_branches == 2);
    substrate_fixture_destroy(&s.t);
}

static void
test_conditional_branch_paths(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);
    s.track_path = true;
    alia_general_allocator const allocator = {
        .alloc = test_block_alloc, .free = test_block_free, .user_data = NULL};

    // Each branch has a path of its own, and a retained branch comes back with
    // its path.
    run_conditional_pass(&s, 0);
    alia_captured_id path0 = alia_captured_id_null();
    alia_captured_id_capture(&path0, s.path.view, &allocator);
    run_conditional_pass(&s, 1);
    TEST_CHECK(!alia_id_is_null(s.path.view));
    TEST_CHECK(!alia_id_equal(s.path.view, path0.view));
    run_conditional_pass(&s, 0);
    TEST_CHECK(alia_id_equal(s.path.view, path0.view));
    alia_captured_id_release(&path0, &allocator);

    release_path(&s.path);
    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

static void
test_conditional_retains_no_branches(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_NONE);
    alia_substrate_child_info children[4];
    destroyed_branches = 0;

    // A branch that the conditional stops taking is destroyed, even if it's
    // modified, and it's created again when the conditional comes back to
    // it.
    run_conditional_pass(&s, 0);
    *s.state = 10;
    run_conditional_pass(&s, 1);
    TEST_CHECK(destroyed_branches == 1);
    TEST_CHECK(list_branches(&s, children) == 1);
    run_conditional_pass(&s, 0);
    TEST_CHECK(*s.state == 0);
    TEST_CHECK(destroyed_branches == 2);
    run_conditional_pass(&s, -1);
    TEST_CHECK(destroyed_branches == 3);
    TEST_CHECK(list_branches(&s, children) == 0);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    TEST_CHECK(destroyed_branches == 3);
    substrate_fixture_destroy(&s.t);
}

static void
test_conditional_retains_modified_branches(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_MODIFIED);
    alia_substrate_child_info children[4];
    destroyed_branches = 0;

    // Branch 0 is modified and retained, and branch 1 isn't, so it's
    // destroyed.
    run_conditional_pass(&s, 0);
    int* state0 = s.state;
    *state0 = 10;
    run_conditional_pass(&s, 1);
    TEST_CHECK(destroyed_branches == 0);
    run_conditional_pass(&s, 2);
    TEST_CHECK(destroyed_branches == 1);
    TEST_CHECK(list_branches(&s, children) == 2);
    // Coming back to branch 0 destroys branch 2, which isn't modified either.
    run_conditional_pass(&s, 0);
    TEST_CHECK(s.state == state0);
    TEST_CHECK(*s.state == 10);
    TEST_CHECK(destroyed_branches == 2);
    TEST_CHECK(list_branches(&s, children) == 1);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    TEST_CHECK(destroyed_branches == 3);
    substrate_fixture_destroy(&s.t);
}

static void
test_conditional_deactivation(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(s.t.fixture);
    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(s.t.fixture);
    alia_substrate_block_info info;

    // Deactivating the conditional's block deactivates its current branch.
    // Neither branch is modified, so neither is the block.
    run_conditional_pass(&s, 0);
    run_conditional_pass(&s, 1);
    alia_substrate_deactivate_mount_point(system, root);
    alia_substrate_get_block_info(system, root->block, &info);
    TEST_CHECK(!info.modified);
    alia_substrate_child_info children[4];
    TEST_CHECK(list_branches(&s, children) == 2);
    alia_substrate_get_block_info(system, children[0].block, &info);
    TEST_CHECK(!info.active);

    // A modified branch that the conditional retains makes the block modified.
    run_conditional_pass(&s, 0);
    *s.state = 10;
    run_conditional_pass(&s, 1);
    alia_substrate_deactivate_mount_point(system, root);
    alia_substrate_get_block_info(system, root->block, &info);
    TEST_CHECK(info.modified);

    // So does a modified current branch.
    run_conditional_pass(&s, 0);
    *s.state = 0;
    run_conditional_pass(&s, 1);
    *s.state = 10;
    alia_substrate_deactivate_mount_point(system, root);
    alia_substrate_get_block_info(system, root->block, &info);
    TEST_CHECK(info.modified);

    // An inactive current branch is retained like an active one when a refresh
    // takes another branch.
    run_conditional_pass(&s, 2);
    TEST_CHECK(list_branches(&s, children) == 3);
    run_conditional_pass(&s, 1);
    TEST_CHECK(*s.state == 10);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

static void
test_conditional_discovers_branches(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);
    // Branch 1's type is discovered rather than created with its layout.
    s.branch_slots[1].type_bits = 0;
    alia_substrate_child_info children[4];

    // Discovering branch 1 sets branch 0 aside, still active. Branch 1's block
    // is created on the next pass, which completes the refresh, so the sweep
    // after it deactivates branch 0.
    run_conditional_pass(&s, 0);
    *s.state = 10;
    run_conditional_pass(&s, 1);
    TEST_CHECK(!alia_substrate_block_needs_discovery(&s.branch_slots[1]));
    TEST_CHECK(list_branches(&s, children) == 1);
    TEST_CHECK(children[0].retained);
    TEST_CHECK(branch_is_active(&s, &children[0]));
    run_conditional_pass(&s, 1);
    TEST_CHECK(list_branches(&s, children) == 2);
    TEST_CHECK(!branch_is_active(&s, &children[1]));
    run_conditional_pass(&s, 0);
    TEST_CHECK(*s.state == 10);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

static void
test_conditional_sets_branches_aside(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_NONE);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(s.t.fixture);
    alia_substrate_child_info children[4];
    destroyed_branches = 0;

    // Until the sweep, a branch that a refresh stopped taking stays as it was,
    // whatever the conditional's policy is.
    run_conditional_pass(&s, 0);
    int* const state0 = s.state;
    *state0 = 10;
    *s.cache = 20;
    run_unswept_conditional_pass(&s, 1);
    TEST_CHECK(destroyed_branches == 0);
    TEST_CHECK(list_branches(&s, children) == 2);
    TEST_CHECK(children[1].retained);
    TEST_CHECK(branch_is_active(&s, &children[1]));

    // So if a later pass of the refresh takes it again, nothing happened to
    // it. The sweep then applies the policy to the other branch.
    run_unswept_conditional_pass(&s, 0);
    TEST_CHECK(s.state == state0);
    TEST_CHECK(*s.state == 10);
    TEST_CHECK(*s.cache == 20);
    TEST_CHECK(destroyed_branches == 0);
    alia_substrate_sweep_system(system);
    TEST_CHECK(destroyed_branches == 1);
    TEST_CHECK(list_branches(&s, children) == 1);

    // The sweep finds a branch that was set aside by an earlier pass of the
    // refresh, even though the last pass didn't change anything.
    run_unswept_conditional_pass(&s, 1);
    run_unswept_conditional_pass(&s, 1);
    TEST_CHECK(destroyed_branches == 1);
    alia_substrate_sweep_system(system);
    TEST_CHECK(destroyed_branches == 2);
    TEST_CHECK(list_branches(&s, children) == 1);
    run_unswept_conditional_pass(&s, -1);
    run_unswept_conditional_pass(&s, -1);
    TEST_CHECK(destroyed_branches == 2);
    alia_substrate_sweep_system(system);
    TEST_CHECK(destroyed_branches == 3);
    TEST_CHECK(list_branches(&s, children) == 0);

    // Destroying the conditional's block takes the branches that are set aside
    // with it, and the next sweep has nothing left to do for them.
    run_unswept_conditional_pass(&s, 0);
    run_unswept_conditional_pass(&s, 1);
    run_unswept_conditional_pass(&s, 2);
    TEST_CHECK(list_branches(&s, children) == 3);
    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    TEST_CHECK(destroyed_branches == 6);
    run_conditional_pass(&s, 0);
    TEST_CHECK(destroyed_branches == 6);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

static void
test_conditional_cleans_up_set_aside_branches(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_MODIFIED);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(s.t.fixture);
    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(s.t.fixture);
    alia_substrate_child_info children[4];
    alia_substrate_block_info info;
    destroyed_branches = 0;

    // A cache clear reaches a branch that's set aside, since it's active.
    run_conditional_pass(&s, 0);
    *s.state = 10;
    *s.cache = 20;
    run_unswept_conditional_pass(&s, 1);
    alia_substrate_clear_caches(system);
    run_unswept_conditional_pass(&s, 0);
    TEST_CHECK(*s.state == 10);
    TEST_CHECK(*s.cache == 0);

    // Deactivating the conditional's block applies the policy without waiting
    // for the sweep. Branch 0 is modified and retained, and branch 1 isn't, so
    // it's destroyed.
    run_unswept_conditional_pass(&s, 2);
    TEST_CHECK(list_branches(&s, children) == 3);
    alia_substrate_deactivate_mount_point(system, root);
    TEST_CHECK(destroyed_branches == 1);
    alia_substrate_get_block_info(system, root->block, &info);
    TEST_CHECK(info.modified);
    TEST_CHECK(list_branches(&s, children) == 2);
    TEST_CHECK(children[1].retained);
    TEST_CHECK(!branch_is_active(&s, &children[1]));
    TEST_CHECK(branch_is_modified(&s, &children[1]));
    alia_substrate_sweep_system(system);
    TEST_CHECK(list_branches(&s, children) == 2);

    // An inactive branch can be set aside too, and it only counts as a
    // modified child once. Here, branch 0 comes back, gets deactivated with
    // the conditional's block and is then set aside.
    run_conditional_pass(&s, 0);
    TEST_CHECK(*s.state == 10);
    alia_substrate_deactivate_mount_point(system, root);
    run_conditional_pass(&s, 1);
    {
        alia_substrate_field_info field;
        alia_substrate_get_field_info(
            system, alia_substrate_root_block(system), 0, &field);
        TEST_CHECK(field.retained_count == 1);
        TEST_CHECK(field.modified_count == 1);
    }
    run_conditional_pass(&s, 0);
    TEST_CHECK(*s.state == 10);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

// a root block whose first field is a switch, whose cases each hold a plain
// state field
typedef struct switch_fixture
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot;
    alia_substrate_block_type_slot case_slots[3];
    alia_substrate_retention_policy policy;
    // state of the case that the most recent pass entered, or null
    int* state;
    // whether to capture the path to `state`
    bool track_path;
    // the path to `state`, if `track_path` is set
    alia_captured_id path;
} switch_fixture;

static void
switch_fixture_init(switch_fixture* s, alia_substrate_retention_policy policy)
{
    memset(s, 0, sizeof(*s));
    substrate_fixture_init(&s->t);
    s->root_slot = layout_slot(256u, 16u);
    for (int i = 0; i != 3; ++i)
        s->case_slots[i] = layout_slot(64u, 16u);
    s->policy = policy;
}

// a case for a pass over a switch fixture - Its key is `key`, and its block
// uses slot `slot_index`.
typedef struct switch_case
{
    alia_id_view key;
    int slot_index;
} switch_case;

// Traverse the root block and its switch, entering `c` (or no case, if it's
// null). (The switch uses the inline functions, which call the exported ones
// whenever they can't handle a call themselves, so this covers both.)
static void
traverse_switch(switch_fixture* s, switch_case const* c)
{
    alia_kernel_context* ctx = alia_ctx_kernel(&s->t.ctx);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(s->t.fixture),
        &s->root_slot,
        NO_SITE);
    alia_substrate_switch sw;
    alia_substrate_begin_switch_inline(ctx, &sw, s->policy, NO_SITE);
    s->state = NULL;
    if (c)
    {
        alia_substrate_enter_case(
            ctx, &sw, c->key, &s->case_slots[c->slot_index], NO_SITE);
        s->state
            = (int*) alia_substrate_use(ctx, &plain_state_type, NO_SITE).ptr;
        if (s->track_path)
            capture_path(ctx, s->state, &s->path);
        alia_substrate_use(ctx, &branch_counter_type, NO_SITE);
    }
    alia_substrate_end_switch_inline(ctx, &sw);
    alia_substrate_end_block(ctx);
}

// Run a refresh pass in which the switch enters `c` (or no case), and finish
// its traversal without sweeping, as if the pass were incomplete.
static void
run_unswept_switch_pass(switch_fixture* s, switch_case const* c)
{
    alia_test_substrate_fixture_reset_traversal(s->t.fixture, true);
    alia_stack_reset(&s->t.stack);
    traverse_switch(s, c);
    alia_test_substrate_fixture_finish_traversal(s->t.fixture);
}

// Run a refresh pass in which the switch enters `c` (or no case), and sweep
// after it, unless it discovered the case.
static void
run_switch_pass(switch_fixture* s, switch_case const* c)
{
    bool const discovers
        = c
       && alia_substrate_block_needs_discovery(&s->case_slots[c->slot_index]);
    run_unswept_switch_pass(s, c);
    if (!discovers)
    {
        alia_substrate_sweep_system(
            alia_test_substrate_fixture_system(s->t.fixture));
    }
}

// Fill `children` with the cases that the walk lists under the switch, and
// return how many there are. Fill `field` with the switch's field.
static uint32_t
list_cases(
    switch_fixture* s,
    alia_substrate_field_info* field,
    alia_substrate_child_info* children)
{
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(s->t.fixture);
    alia_substrate_block const* root = alia_substrate_root_block(system);
    alia_substrate_get_field_info(system, root, 0, field);
    TEST_CHECK(field->kind == ALIA_SUBSTRATE_FIELD_SWITCH);
    uint32_t const count
        = alia_substrate_list_children(system, root, 0, 0, children, 4);
    TEST_CHECK(count == field->child_count);
    return count;
}

// a key that's too long to be captured into a switch's record
static char const long_key_text[] = "a key that doesn't fit inline";

static void
test_switch_retains_all_cases(void)
{
    int const allocations = live_allocations;
    switch_fixture s;
    switch_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);
    alia_substrate_field_info field;
    alia_substrate_child_info children[4];
    destroyed_branches = 0;

    switch_case const ten = {alia_id_make_i32(10), 0};
    switch_case const twenty = {alia_id_make_i32(20), 1};
    switch_case const other = {alia_id_null(), 2};
    switch_case const long_key
        = {alia_id_make_bytes(
               long_key_text, (uint32_t) (sizeof(long_key_text) - 1)),
           1};

    // Case 10 is created and holds its state while it stays current.
    run_switch_pass(&s, &ten);
    int* state10 = s.state;
    *state10 = 1;
    run_switch_pass(&s, &ten);
    TEST_CHECK(s.state == state10);
    TEST_CHECK(list_cases(&s, &field, children) == 1);
    TEST_CHECK(alia_id_equal(children[0].key, ten.key));
    TEST_CHECK(!children[0].retained);
    TEST_CHECK(children[0].entry_size == 0);

    // Entering case 20 retains case 10, which is listed with its key.
    run_switch_pass(&s, &twenty);
    TEST_CHECK(*s.state == 0);
    *s.state = 2;
    TEST_CHECK(list_cases(&s, &field, children) == 2);
    TEST_CHECK(alia_id_equal(children[0].key, twenty.key));
    TEST_CHECK(alia_id_equal(children[1].key, ten.key));
    TEST_CHECK(children[1].retained && children[1].entry_size >= 64u);
    TEST_CHECK(field.retained_count == 1 && field.modified_count == 1);

    // The default case's key is null.
    run_switch_pass(&s, &other);
    TEST_CHECK(list_cases(&s, &field, children) == 3);
    TEST_CHECK(alia_id_is_null(children[0].key));

    // A long key gets an allocation of its own, which comes and goes with
    // the case.
    run_switch_pass(&s, &long_key);
    TEST_CHECK(list_cases(&s, &field, children) == 4);
    TEST_CHECK(alia_id_equal(children[0].key, long_key.key));
    *s.state = 3;
    run_switch_pass(&s, &ten);
    TEST_CHECK(s.state == state10);
    TEST_CHECK(*s.state == 1);
    run_switch_pass(&s, &long_key);
    TEST_CHECK(*s.state == 3);
    run_switch_pass(&s, &twenty);
    TEST_CHECK(*s.state == 2);

    // Entering no case keeps the current one too.
    run_switch_pass(&s, NULL);
    TEST_CHECK(list_cases(&s, &field, children) == 4);
    TEST_CHECK(field.retained_count == 4);
    TEST_CHECK(destroyed_branches == 0);

    // Destroying the switch's block destroys every case and releases every
    // key.
    run_switch_pass(&s, &long_key);
    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    TEST_CHECK(destroyed_branches == 4);
    substrate_fixture_destroy(&s.t);
    TEST_CHECK(live_allocations == allocations);
}

static void
test_switch_case_paths(void)
{
    switch_fixture s;
    switch_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);
    s.track_path = true;
    alia_general_allocator const allocator = {
        .alloc = test_block_alloc, .free = test_block_free, .user_data = NULL};
    switch_case const ten = {alia_id_make_i32(10), 0};
    switch_case const twenty = {alia_id_make_i32(20), 1};

    // Each case has a path of its own, and a retained case comes back with its
    // path.
    run_switch_pass(&s, &ten);
    alia_captured_id path10 = alia_captured_id_null();
    alia_captured_id_capture(&path10, s.path.view, &allocator);
    run_switch_pass(&s, &twenty);
    TEST_CHECK(!alia_id_is_null(s.path.view));
    TEST_CHECK(!alia_id_equal(s.path.view, path10.view));
    run_switch_pass(&s, &ten);
    TEST_CHECK(alia_id_equal(s.path.view, path10.view));
    alia_captured_id_release(&path10, &allocator);

    release_path(&s.path);
    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

static void
test_path_for_block_type_with_several_holders(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_kernel_context* ctx = alia_ctx_kernel(&t.ctx);
    alia_substrate_block_type_slot root_slot = layout_slot(512u, 16u);
    // Everything below has blocks of this one type.
    alia_substrate_block_type_slot shared_slot = layout_slot(64u, 16u);
    enum
    {
        KEYED,
        BRANCH,
        CASE,
        MOUNTED,
        HOLDER_COUNT
    };
    alia_captured_id paths[2][HOLDER_COUNT];
    memset(paths, 0, sizeof(paths));

    // The second pass checks that what holds a block doesn't depend on what
    // held the last block of its type.
    for (int pass = 0; pass != 2; ++pass)
    {
        alia_test_substrate_fixture_reset_traversal(t.fixture, true);
        alia_stack_reset(&t.stack);
        alia_substrate_begin_block(
            ctx,
            alia_test_substrate_fixture_root_mount(t.fixture),
            &root_slot,
            NO_SITE);

        // Begin with a plain mount point in the first pass, since nothing
        // has held a block of the type yet.
        alia_substrate_mount_point* mount
            = alia_substrate_use_mount_point(ctx, NO_SITE);
        alia_substrate_begin_block(ctx, mount, &shared_slot, NO_SITE);
        capture_path(
            ctx,
            alia_substrate_use(ctx, &plain_state_type, NO_SITE).ptr,
            &paths[pass][MOUNTED]);
        alia_substrate_end_block(ctx);

        alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
            ctx, ALIA_INSTANCE_ID_NONE, ALIA_SUBSTRATE_RETAIN_NONE, NO_SITE);
        alia_substrate_begin_keyed_block(
            ctx, scope, alia_id_make_i32(1), &shared_slot, NO_SITE);
        capture_path(
            ctx,
            alia_substrate_use(ctx, &plain_state_type, NO_SITE).ptr,
            &paths[pass][KEYED]);
        alia_substrate_end_keyed_block(ctx);
        alia_substrate_end_key_scope(ctx, scope);

        alia_substrate_conditional cond;
        alia_substrate_begin_conditional(
            ctx, &cond, ALIA_SUBSTRATE_RETAIN_NONE, NO_SITE);
        alia_substrate_take_branch(ctx, &cond, 3, &shared_slot, NO_SITE);
        capture_path(
            ctx,
            alia_substrate_use(ctx, &plain_state_type, NO_SITE).ptr,
            &paths[pass][BRANCH]);
        alia_substrate_end_conditional(ctx, &cond);

        alia_substrate_switch sw;
        alia_substrate_begin_switch(
            ctx, &sw, ALIA_SUBSTRATE_RETAIN_NONE, NO_SITE);
        alia_substrate_enter_case(
            ctx, &sw, alia_id_make_i32(1), &shared_slot, NO_SITE);
        capture_path(
            ctx,
            alia_substrate_use(ctx, &plain_state_type, NO_SITE).ptr,
            &paths[pass][CASE]);
        alia_substrate_end_switch(ctx, &sw);

        alia_substrate_end_block(ctx);
        finish_refresh(&t);
    }

    for (int i = 0; i != HOLDER_COUNT; ++i)
    {
        TEST_CHECK(!alia_id_is_null(paths[0][i].view));
        TEST_CHECK(alia_id_equal(paths[0][i].view, paths[1][i].view));
        TEST_MSG("holder %d", i);
        for (int j = 0; j != i; ++j)
            TEST_CHECK(!alia_id_equal(paths[0][i].view, paths[0][j].view));
        release_path(&paths[0][i]);
        release_path(&paths[1][i]);
    }
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_switch_retains_no_cases(void)
{
    switch_fixture s;
    switch_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_NONE);
    alia_substrate_field_info field;
    alia_substrate_child_info children[4];
    destroyed_branches = 0;

    switch_case const one = {alia_id_make_i32(1), 0};
    switch_case const two = {alia_id_make_i32(2), 1};

    // A case that the switch stops entering is destroyed, even if it's
    // modified, and it's created again when the switch comes back to it.
    run_switch_pass(&s, &one);
    *s.state = 10;
    run_switch_pass(&s, &two);
    TEST_CHECK(destroyed_branches == 1);
    TEST_CHECK(list_cases(&s, &field, children) == 1);
    run_switch_pass(&s, &one);
    TEST_CHECK(*s.state == 0);
    TEST_CHECK(destroyed_branches == 2);
    run_switch_pass(&s, NULL);
    TEST_CHECK(destroyed_branches == 3);
    TEST_CHECK(list_cases(&s, &field, children) == 0);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

static void
test_switch_sets_cases_aside(void)
{
    switch_fixture s;
    switch_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_NONE);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(s.t.fixture);
    alia_substrate_field_info field;
    alia_substrate_child_info children[4];
    destroyed_branches = 0;

    // (The long key makes sure that a case that's set aside keeps a copy of
    // its key.)
    switch_case const long_key
        = {alia_id_make_bytes(
               long_key_text, (uint32_t) (sizeof(long_key_text) - 1)),
           0};
    switch_case const two = {alia_id_make_i32(2), 1};

    // A case that a refresh stops entering comes back as it was if a later
    // pass of the refresh enters it again.
    run_switch_pass(&s, &long_key);
    int* const state = s.state;
    *state = 10;
    run_unswept_switch_pass(&s, &two);
    TEST_CHECK(list_cases(&s, &field, children) == 2);
    TEST_CHECK(alia_id_equal(children[1].key, long_key.key));
    run_unswept_switch_pass(&s, &long_key);
    TEST_CHECK(s.state == state);
    TEST_CHECK(*s.state == 10);
    TEST_CHECK(destroyed_branches == 0);

    // Otherwise, the sweep applies the policy, whichever pass of the refresh
    // set the case aside.
    run_unswept_switch_pass(&s, &two);
    run_unswept_switch_pass(&s, &two);
    TEST_CHECK(destroyed_branches == 0);
    alia_substrate_sweep_system(system);
    TEST_CHECK(destroyed_branches == 1);
    run_unswept_switch_pass(&s, NULL);
    run_unswept_switch_pass(&s, NULL);
    TEST_CHECK(destroyed_branches == 1);
    alia_substrate_sweep_system(system);
    TEST_CHECK(destroyed_branches == 2);
    TEST_CHECK(list_cases(&s, &field, children) == 0);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

static void
test_switch_cases_share_a_site(void)
{
    switch_fixture s;
    switch_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);

    // Cases with different keys at the same site (as in a router) are still
    // different cases, with state of their own.
    switch_case const first = {alia_id_make_i32(1), 0};
    switch_case const second = {alia_id_make_i32(2), 0};
    run_switch_pass(&s, &first);
    *s.state = 1;
    run_switch_pass(&s, &second);
    TEST_CHECK(*s.state == 0);
    *s.state = 2;
    run_switch_pass(&s, &first);
    TEST_CHECK(*s.state == 1);
    run_switch_pass(&s, &second);
    TEST_CHECK(*s.state == 2);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

static void
test_switch_deactivation(void)
{
    switch_fixture s;
    switch_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(s.t.fixture);
    alia_substrate_mount_point* root
        = alia_test_substrate_fixture_root_mount(s.t.fixture);
    alia_substrate_block_info info;

    switch_case const one = {alia_id_make_i32(1), 0};
    switch_case const two = {alia_id_make_i32(2), 1};

    // A modified case that the switch retains makes the block modified, and
    // deactivating the block deactivates the current case.
    run_switch_pass(&s, &one);
    *s.state = 10;
    run_switch_pass(&s, &two);
    alia_substrate_deactivate_mount_point(system, root);
    alia_substrate_get_block_info(system, root->block, &info);
    TEST_CHECK(info.modified);
    alia_substrate_field_info field;
    alia_substrate_child_info children[4];
    TEST_CHECK(list_cases(&s, &field, children) == 2);
    alia_substrate_get_block_info(system, children[0].block, &info);
    TEST_CHECK(!info.active);

    // The case comes back with its state when the block is traversed again.
    run_switch_pass(&s, &one);
    TEST_CHECK(*s.state == 10);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

static void
test_switch_discovers_cases(void)
{
    switch_fixture s;
    switch_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);
    // Case 2's type is discovered rather than created with its layout.
    s.case_slots[1].type_bits = 0;
    alia_substrate_field_info field;
    alia_substrate_child_info children[4];

    switch_case const one = {alia_id_make_i32(1), 0};
    switch_case const two = {alia_id_make_i32(2), 1};

    // Discovering case 2 sets case 1 aside, and case 2's block is created on
    // the next pass.
    run_switch_pass(&s, &one);
    *s.state = 10;
    run_switch_pass(&s, &two);
    TEST_CHECK(!alia_substrate_block_needs_discovery(&s.case_slots[1]));
    TEST_CHECK(list_cases(&s, &field, children) == 1);
    TEST_CHECK(children[0].retained);
    run_switch_pass(&s, &two);
    TEST_CHECK(list_cases(&s, &field, children) == 2);
    TEST_CHECK(alia_id_equal(children[0].key, two.key));
    run_switch_pass(&s, &one);
    TEST_CHECK(*s.state == 10);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

#if ALIA_DEVELOPMENT

// a pass for `panics` that traverses a conditional fixture
typedef struct conditional_pass
{
    conditional_fixture* s;
    int index;
    int slot_index;
} conditional_pass;

static void
run_conditional_pass_for_panics(substrate_fixture* t, void const* data)
{
    (void) t;
    conditional_pass const* pass = (conditional_pass const*) data;
    traverse_conditional(pass->s, pass->index, pass->slot_index);
}

static void
test_conditional_misuse_panics(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);

    alia_event input_event;
    memset(&input_event, 0, sizeof(input_event));
    input_event.category = ALIA_CATEGORY_INPUT;
    alia_event_traversal input_traversal;
    memset(&input_traversal, 0, sizeof(input_traversal));
    input_traversal.event = &input_event;

    conditional_pass const branch0 = {&s, 0, 0};
    conditional_pass const branch1 = {&s, 1, 1};
    conditional_pass const no_branch = {&s, -1, -1};
    conditional_pass const branch2_at_branch0 = {&s, 2, 0};

    // A refresh takes branch 0, and an input pass that follows it is fine.
    TEST_CHECK(!panics(&s.t, run_conditional_pass_for_panics, &branch0));
    s.t.ctx.kernel.events = &input_traversal;
    s.t.ctx.kernel.refresh = false;
    TEST_CHECK(!panics(&s.t, run_conditional_pass_for_panics, &branch0));

    // But an input pass can't take another branch or none.
    TEST_CHECK(panics(&s.t, run_conditional_pass_for_panics, &branch1));
    TEST_CHECK(strstr(panic_message, "different branch outside") != NULL);
    TEST_MSG("message: %s", panic_message);
    TEST_CHECK(panics(&s.t, run_conditional_pass_for_panics, &no_branch));
    TEST_CHECK(strstr(panic_message, "didn't take the branch") != NULL);
    TEST_MSG("message: %s", panic_message);

    // Two indices can't share a slot.
    alia_test_substrate_fixture_prepare_refresh_event(s.t.fixture, &s.t.ctx);
    TEST_CHECK(
        panics(&s.t, run_conditional_pass_for_panics, &branch2_at_branch0));
    TEST_CHECK(strstr(panic_message, "share a block type slot") != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

// a pass for `panics` that takes a branch with a dynamic slot
typedef struct dynamic_branch_pass
{
    alia_substrate_block_type_slot* root_slot;
    alia_substrate_block_type_slot* branch_slot;
    uint32_t index;
} dynamic_branch_pass;

static void
run_dynamic_branch_pass(substrate_fixture* t, void const* data)
{
    dynamic_branch_pass const* pass = (dynamic_branch_pass const*) data;
    alia_kernel_context* ctx = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(t->fixture),
        pass->root_slot,
        NO_SITE);
    alia_substrate_conditional cond;
    alia_substrate_begin_conditional(
        ctx, &cond, ALIA_SUBSTRATE_RETAIN_ALL, NO_SITE);
    alia_substrate_take_branch(
        ctx, &cond, pass->index, pass->branch_slot, NO_SITE);
    use_bytes(ctx, 8);
    alia_substrate_end_conditional(ctx, &cond);
    alia_substrate_end_block(ctx);
}

static void
test_conditional_shared_dynamic_slot_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);
    alia_substrate_block_type_slot root_slot = layout_slot(256u, 16u);
    alia_substrate_block_type_slot branch_slot;
    alia_substrate_init_dynamic_slot(&branch_slot);

    // The first pass discovers the branch's type, and the second creates its
    // block.
    dynamic_branch_pass const branch0 = {&root_slot, &branch_slot, 0};
    TEST_CHECK(!panics(&t, run_dynamic_branch_pass, &branch0));
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    TEST_CHECK(!panics(&t, run_dynamic_branch_pass, &branch0));
    finish_refresh(&t);

    // Another branch can't use the same slot, or it would get the first one's
    // state.
    dynamic_branch_pass const branch1 = {&root_slot, &branch_slot, 1};
    TEST_CHECK(panics(&t, run_dynamic_branch_pass, &branch1));
    TEST_CHECK(strstr(panic_message, "share a block type slot") != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_substrate_destroy_dynamic_slot(&branch_slot);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

// a pass for `panics` that takes two branches of a conditional
static void
take_two_branches(substrate_fixture* t, void const* data)
{
    conditional_fixture* s = (conditional_fixture*) data;
    (void) t;
    alia_kernel_context* ctx = alia_ctx_kernel(&s->t.ctx);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(s->t.fixture),
        &s->root_slot,
        NO_SITE);
    alia_substrate_conditional cond;
    alia_substrate_begin_conditional(ctx, &cond, s->policy, NO_SITE);
    alia_substrate_take_branch(ctx, &cond, 0, &s->branch_slots[0], NO_SITE);
    alia_substrate_take_branch(ctx, &cond, 1, &s->branch_slots[1], NO_SITE);
}

static void
test_conditional_second_branch_panics(void)
{
    conditional_fixture s;
    conditional_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);
    TEST_CHECK(panics(&s.t, take_two_branches, &s));
    TEST_CHECK(strstr(panic_message, "second branch") != NULL);
    TEST_MSG("message: %s", panic_message);
    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

// a pass for `panics` that traverses a switch fixture
typedef struct switch_pass
{
    switch_fixture* s;
    switch_case const* c;
} switch_pass;

static void
run_switch_pass_for_panics(substrate_fixture* t, void const* data)
{
    (void) t;
    switch_pass const* pass = (switch_pass const*) data;
    traverse_switch(pass->s, pass->c);
}

// a pass for `panics` that enters two cases of a switch
static void
enter_two_cases(substrate_fixture* t, void const* data)
{
    switch_fixture* s = (switch_fixture*) data;
    (void) t;
    alia_kernel_context* ctx = alia_ctx_kernel(&s->t.ctx);
    alia_substrate_begin_block(
        ctx,
        alia_test_substrate_fixture_root_mount(s->t.fixture),
        &s->root_slot,
        NO_SITE);
    alia_substrate_switch sw;
    alia_substrate_begin_switch(ctx, &sw, s->policy, NO_SITE);
    alia_substrate_enter_case(
        ctx, &sw, alia_id_make_i32(1), &s->case_slots[0], NO_SITE);
    alia_substrate_enter_case(
        ctx, &sw, alia_id_make_i32(2), &s->case_slots[1], NO_SITE);
}

static void
test_switch_misuse_panics(void)
{
    switch_fixture s;
    switch_fixture_init(&s, ALIA_SUBSTRATE_RETAIN_ALL);

    switch_case const one = {alia_id_make_i32(1), 0};
    switch_case const two = {alia_id_make_i32(2), 1};
    switch_pass const enter_one = {&s, &one};
    switch_pass const enter_two = {&s, &two};
    switch_pass const enter_none = {&s, NULL};

    // A refresh enters case 1, and an input pass that follows it is fine.
    TEST_CHECK(!panics(&s.t, run_switch_pass_for_panics, &enter_one));
    s.t.ctx.kernel.events = &s.t.input_traversal;
    s.t.ctx.kernel.refresh = false;
    TEST_CHECK(!panics(&s.t, run_switch_pass_for_panics, &enter_one));

    // But an input pass can't enter another case or none.
    TEST_CHECK(panics(&s.t, run_switch_pass_for_panics, &enter_two));
    TEST_CHECK(strstr(panic_message, "different case outside") != NULL);
    TEST_MSG("message: %s", panic_message);
    TEST_CHECK(panics(&s.t, run_switch_pass_for_panics, &enter_none));
    TEST_CHECK(strstr(panic_message, "skipped the case") != NULL);
    TEST_MSG("message: %s", panic_message);

    // No pass can enter two cases.
    alia_test_substrate_fixture_prepare_refresh_event(s.t.fixture, &s.t.ctx);
    TEST_CHECK(panics(&s.t, enter_two_cases, &s));
    TEST_CHECK(strstr(panic_message, "second case") != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(s.t.fixture);
    substrate_fixture_destroy(&s.t);
}

#endif

void
substrate_tests(void)
{
    test_basic_block();
    test_basic_block_discovery();
    test_new_fields_are_zeroed();
    test_substrate_use_mount_point();
    test_substrate_destructors();
    test_substrate_deactivate_mount_point();
    test_substrate_modified_state();
    test_substrate_modified_state_in_key_scope();
    test_substrate_transient_state();
    test_substrate_lifetimes_and_lifecycle_bits();
    test_conditional_retains_all_branches();
    test_conditional_branch_paths();
    test_conditional_retains_no_branches();
    test_conditional_retains_modified_branches();
    test_conditional_deactivation();
    test_conditional_discovers_branches();
    test_conditional_sets_branches_aside();
    test_conditional_cleans_up_set_aside_branches();
    test_switch_retains_all_cases();
    test_switch_case_paths();
    test_path_for_block_type_with_several_holders();
    test_switch_retains_no_cases();
    test_switch_sets_cases_aside();
    test_switch_cases_share_a_site();
    test_switch_deactivation();
    test_switch_discovers_cases();
    test_substrate_deactivation_log();
    test_substrate_clear_caches();
    test_substrate_deactivation_log_capacity();
    test_substrate_path_for_object_flat();
    test_substrate_path_for_object_nested();
    test_substrate_path_for_object_stable_normal_pass();
    test_substrate_path_for_object_discovery();
    test_substrate_path_for_object_under_discovery();
    test_substrate_path_capture_smoke();
    test_substrate_generations();
    test_substrate_use_consecutive_ids();
    test_substrate_id_pool_commit();
    test_substrate_id_ranges_unique_across_blocks();
    test_substrate_ids_stable_on_normal_pass();
    test_substrate_ids_discovery_does_not_carve_pool();
    test_keyed_block_basic();
    test_keyed_block_reorder();
    test_keyed_block_sweep_stale();
    test_keyed_scope_retains_all();
    test_keyed_block_marked_while_visited_is_collected_once_stale();
    test_keyed_block_nested_scopes();
    test_keyed_block_moves_between_scopes();
    test_keyed_block_paths();
    test_keyed_scope_lifetime_follows_its_block();
    test_keyed_scope_nested_in_its_own_space();
    test_keyed_block_input_pass();
    test_keyed_block_input_pass_preserves_order();
    test_key_scope_cache_clear_on_deactivate();
    test_key_scope_cache_clear_preserves_sibling_block();
    test_substrate_discovery_cleanup_is_deferred();
    test_substrate_discovery_shadows_known_blocks();
    test_substrate_discovery_ids_are_reserved();
    test_substrate_standalone_block();
    test_substrate_dynamic_slot();
    test_substrate_walk();
    test_keyed_block_moves_into_discovering_block();
    test_keyed_block_moves_into_block_nested_in_discovery();
    test_keyed_block_under_discovery_with_its_owner_skipped();
    test_new_key_under_discovery_is_created_again();
#if !ALIA_DEVELOPMENT && ALIA_HARDENED
    test_substrate_hardened_field_checks();
    test_substrate_hardened_inline_checks();
#endif
#if ALIA_DEVELOPMENT || ALIA_HARDENED
    test_substrate_incomplete_traversal_panics();
#endif
#if ALIA_HARDENED
    test_substrate_slot_change_panics();
    test_substrate_overflow_panics();
    test_substrate_field_size_mismatch_panics();
    test_substrate_missing_lifetime_panics();
    test_mount_point_of_another_type_panics();
#endif
#if ALIA_DEVELOPMENT
    test_substrate_identity_validation();
    test_substrate_extra_field_panics();
    test_substrate_lifecycle_outside_refresh_panics();
    test_substrate_walk_during_pass_panics();
    test_substrate_components();
    test_key_visited_twice_panics();
    test_conditional_misuse_panics();
    test_conditional_shared_dynamic_slot_panics();
    test_conditional_second_branch_panics();
    test_switch_misuse_panics();
    test_incomplete_refresh_sweep_panics();
#endif
}
