#include <alia/test/kernel/substrate_fixture.h>

#include <alia/abi/base/stack.h>
#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/ids.h>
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

static void*
test_block_alloc(void* user_data, size_t size, size_t alignment)
{
    (void) user_data;
    if (alignment <= sizeof(void*))
        return malloc(size);
    return aligned_alloc_portable(alignment, size);
}

static void
test_block_free(void* user_data, void* ptr, size_t size, size_t alignment)
{
    (void) user_data;
    (void) size;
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
    // mode of the most recent cleanup short of destruction
    alia_substrate_cleanup_mode last_mode;
} test_state;

typedef struct test_object
{
    test_state* state;
    int id;
    int cached_value;
} test_object;

static void
test_object_cleanup(
    alia_substrate_system* system, void* p, alia_substrate_cleanup_mode mode)
{
    (void) system;
    test_object* obj = (test_object*) p;
    switch (mode)
    {
        case ALIA_SUBSTRATE_CLEAR_CACHE:
        case ALIA_SUBSTRATE_DEACTIVATE:
            obj->state->last_mode = mode;
            obj->state->clear_cache_ids[obj->state->clear_cache_count++]
                = obj->id;
            obj->cached_value = 0;
            break;
        case ALIA_SUBSTRATE_DESTROY:
            obj->state->ids[obj->state->count++] = obj->id;
            break;
    }
}

// --------- field and block types ---------

// The tests use empty sites, which match anything, since each pass through a
// block is written out separately.
#define NO_SITE ((alia_substrate_site) {0})

// field type for a test object, with its cleanup
static alia_substrate_field_type const test_object_type
    = {.alignment = _Alignof(test_object),
       .cleanup = test_object_cleanup,
       .name = "test_object",
       .describe = NULL};

// field type for raw memory that holds a test object
static alia_substrate_field_type const test_object_memory_type
    = ALIA_FIELD_TYPE(test_object, "test_object memory");

// field type for raw bytes whose size is given by each use
static alia_substrate_field_type const bytes_type
    = {.alignment = 16, .cleanup = NULL, .name = "bytes", .describe = NULL};

// Use `size` raw bytes from the current block.
static alia_substrate_use_result
use_bytes(alia_kernel_context* ctx, size_t size)
{
    return alia_substrate_use(ctx, &bytes_type, size, NO_SITE);
}

// Make a slot for a new block type that has only a layout. (Its fields are
// recorded by the first traversal that initializes a block of it.)
static alia_substrate_block_type_slot
layout_slot(size_t size, size_t align, uint32_t identity_count)
{
    alia_substrate_block_type_slot slot
        = {.index = alia_test_substrate_create_block_type(
               size, align, identity_count)};
    return slot;
}

// Make `*slot` refer to a new layout-only type if it doesn't already refer to
// a type.
static void
ensure_layout_slot(
    alia_substrate_block_type_slot* slot,
    size_t size,
    size_t align,
    uint32_t identity_count)
{
    if (slot->index == 0)
        *slot = layout_slot(size, align, identity_count);
}

// --------- helpers to build a minimal C substrate fixture ---------

typedef struct substrate_fixture
{
    alia_test_substrate_fixture* fixture;
    alia_stack stack;
    void* stack_buffer;
    alia_ui_context ctx;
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

    // Passes are refresh passes unless a test says otherwise, since only
    // refresh passes may create blocks.
    alia_test_substrate_fixture_prepare_refresh_event(t->fixture, &t->ctx);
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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 0);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_use_result use1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use1.ptr != NULL);
    TEST_CHECK(use1.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);

    alia_substrate_use_result use2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use2.ptr != NULL);
    TEST_CHECK(((uint8_t*) use2.ptr - (uint8_t*) use1.ptr) == 256);
    TEST_CHECK(use2.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);

    alia_substrate_use_result use3 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use3.ptr != NULL);
    TEST_CHECK(((uint8_t*) use3.ptr - (uint8_t*) use2.ptr) == 256);
    TEST_CHECK(use3.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_basic_block_discovery(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    // Enter discovery mode by passing an empty slot.
    alia_substrate_block_type_slot discovery_slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);

    alia_substrate_use_result use1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use1.ptr != NULL);
    TEST_CHECK(use1.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY);

    alia_substrate_use_result use2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use2.ptr != NULL);
    // In discovery, each field gets its own scratch memory, so fields aren't
    // laid out as they are in a block.
    TEST_CHECK(use2.ptr != use1.ptr);
    TEST_CHECK(use2.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY);

    alia_substrate_use_result use3 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use3.ptr != NULL);
    TEST_CHECK(use3.ptr != use2.ptr);
    TEST_CHECK(use3.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    // Discovery recorded the block's type in its slot. The block header is
    // 16 bytes.
    TEST_ASSERT(!alia_substrate_block_needs_discovery(&discovery_slot));
    TEST_CHECK(
        alia_test_substrate_block_type_size(discovery_slot.index)
        == 768u + 16u);
    TEST_CHECK(
        alia_test_substrate_block_type_align(discovery_slot.index) == 16u);

    // Now initialize a block of the discovered type.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);

    alia_substrate_use_result init1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(init1.ptr != NULL);
    TEST_CHECK(init1.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);

    alia_substrate_use_result init2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(init2.ptr != NULL);
    TEST_CHECK(((uint8_t*) init2.ptr - (uint8_t*) init1.ptr) == 256);
    TEST_CHECK(init2.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);

    alia_substrate_use_result init3 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(init3.ptr != NULL);
    TEST_CHECK(((uint8_t*) init3.ptr - (uint8_t*) init2.ptr) == 256);
    TEST_CHECK(init3.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_use_anchor(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 0);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u, 0);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_anchor* child
        = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);

    // Allocate inside the child.
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);
    alia_substrate_use_result use1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use1.ptr != NULL);
    TEST_CHECK(use1.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);

    alia_substrate_use_result use2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use2.ptr != NULL);
    TEST_CHECK(((uint8_t*) use2.ptr - (uint8_t*) use1.ptr) == 256);
    TEST_CHECK(use2.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);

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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 0);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u, 0);

    test_state state;
    memset(&state, 0, sizeof(state));
    state.count = 0;

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    // Root objects 1 and 2.
    alia_substrate_use_result r1 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(r1.ptr != NULL);
    TEST_CHECK(r1.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
    ((test_object*) r1.ptr)->state = &state;
    ((test_object*) r1.ptr)->id = 1;

    alia_substrate_use_result r2 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(r2.ptr != NULL);
    TEST_CHECK(r2.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
    ((test_object*) r2.ptr)->state = &state;
    ((test_object*) r2.ptr)->id = 2;

    // Child block.
    alia_substrate_anchor* child
        = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    alia_substrate_use_result c1 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(c1.ptr != NULL);
    TEST_CHECK(c1.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
    ((test_object*) c1.ptr)->state = &state;
    ((test_object*) c1.ptr)->id = 3;

    alia_substrate_use_result c2 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(c2.ptr != NULL);
    TEST_CHECK(c2.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
    ((test_object*) c2.ptr)->state = &state;
    ((test_object*) c2.ptr)->id = 4;

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    // Back to root: objects 5 and 6.
    alia_substrate_use_result r3 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(r3.ptr != NULL);
    TEST_CHECK(r3.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
    ((test_object*) r3.ptr)->state = &state;
    ((test_object*) r3.ptr)->id = 5;

    alia_substrate_use_result r4 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(r4.ptr != NULL);
    TEST_CHECK(r4.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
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
test_substrate_deactivate_anchor(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 0);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u, 0);

    test_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_anchor* child;
    void* child_obj_ptr;

    // First traversal: create a child block with cached data.
    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    child = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    alia_substrate_use_result c1 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(c1.ptr != NULL);
    TEST_CHECK(c1.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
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
    alia_substrate_deactivate_anchor(
        alia_test_substrate_fixture_system(t.fixture), child);
    TEST_CHECK(state.clear_cache_count == 1);
    TEST_CHECK(state.clear_cache_ids[0] == 1);
    TEST_CHECK(state.count == 0);
    TEST_CHECK(((test_object*) child_obj_ptr)->cached_value == 0);

    // Second traversal: the block should be reused in normal mode.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_anchor* child2
        = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child2 == child);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    alia_substrate_use_result c2 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(c2.ptr != NULL);
    TEST_CHECK(c2.ptr == child_obj_ptr);
    TEST_CHECK(c2.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL);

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

static void
test_substrate_path_for_object_flat(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 0);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_use_result use1 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    alia_substrate_use_result use2 = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use1.ptr != NULL);
    TEST_ASSERT(use2.ptr != NULL);

    alia_id_view path1a
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use1.ptr);
    alia_id_view path1b
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use1.ptr);
    alia_id_view path2
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use2.ptr);

    TEST_CHECK(!alia_id_view_is_null(path1a));
    TEST_CHECK(path1a.type_id == ALIA_ID_TYPE_U64);
    TEST_CHECK(alia_id_view_equal(path1a, path1b));
    TEST_CHECK(alia_id_view_hash(path1a) == alia_id_view_hash(path1b));
    TEST_CHECK(!alia_id_view_equal(path1a, path2));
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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 0);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u, 0);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);

    alia_substrate_anchor* child
        = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);
    alia_substrate_use_result use = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use.ptr != NULL);

    alia_id_view path
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use.ptr);
    TEST_CHECK(path.type_id == ALIA_ID_TYPE_PAIR);
    TEST_CHECK(
        test_u64_from_id(alia_id_view_pair_right(path))
        == (uint64_t) ((uint8_t*) use.ptr - (uint8_t*) child->block));
    TEST_CHECK(alia_id_view_pair_left(path).type_id == ALIA_ID_TYPE_U64);
    TEST_CHECK(
        test_u64_from_id(alia_id_view_pair_left(path))
        != test_u64_from_id(alia_id_view_pair_right(path)));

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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 0);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_use_result init_use
        = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(init_use.ptr != NULL);
    TEST_CHECK(init_use.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
    alia_id_view init_path = alia_substrate_path_for_object(
        alia_ctx_kernel(&t.ctx), init_use.ptr);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_use_result normal_use
        = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(normal_use.ptr != NULL);
    TEST_CHECK(normal_use.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL);
    alia_id_view normal_path = alia_substrate_path_for_object(
        alia_ctx_kernel(&t.ctx), normal_use.ptr);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(alia_id_view_equal(init_path, normal_path));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_path_for_object_discovery(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_block_type_slot discovery_slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &discovery_slot, NO_SITE);

    alia_substrate_use_result use = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use.ptr != NULL);
    TEST_CHECK(alia_id_view_is_null(
        alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use.ptr)));

    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_path_capture_smoke(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 0);
    alia_substrate_block_type_slot child_slot = layout_slot(1024u, 16u, 0);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_anchor* child
        = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);
    alia_substrate_use_result use = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
    TEST_ASSERT(use.ptr != NULL);

    alia_id_view path
        = alia_substrate_path_for_object(alia_ctx_kernel(&t.ctx), use.ptr);
    alia_struct_spec cap_spec = alia_captured_id_spec(path);
    TEST_ASSERT(cap_spec.size > 0);
    void* mem = aligned_alloc_portable(cap_spec.align, cap_spec.size);
    TEST_ASSERT(mem != NULL);
    alia_captured_id_capture_into(path, mem, cap_spec.size);
    alia_captured_id* captured = (alia_captured_id*) mem;
    TEST_CHECK(alia_captured_id_matches_view(captured, path));
    alia_captured_id_release(mem);
    aligned_free_portable(mem);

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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 1);

    alia_instance_id previous_id = ALIA_INSTANCE_ID_NONE;
    for (int i = 0; i < 2; ++i)
    {
        alia_test_substrate_fixture_reset_traversal(t.fixture, true);
        alia_stack_reset(&t.stack);

        alia_substrate_begin_block(
            alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
        alia_substrate_use_result use
            = use_bytes(alia_ctx_kernel(&t.ctx), 256u);
        alia_instance_id const id
            = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);

        TEST_ASSERT(use.ptr != NULL);
        TEST_CHECK(use.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 5);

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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 3);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    // The pool is carved from the memoized identity count at INIT begin.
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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u, 0);
    alia_substrate_block_type_slot child_a_slot = layout_slot(512u, 16u, 2);
    alia_substrate_block_type_slot child_b_slot = layout_slot(512u, 16u, 1);

    // First pass: create the root block (no identity uses) and two child
    // anchors so the next pass can INIT sibling children under a NORMAL root.
    // (Every pass through the root uses the same anchors.)
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_slot, NO_SITE);
    alia_substrate_anchor* child_a
        = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_anchor* child_b
        = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    TEST_CHECK(alia_instance_id_equal(pool->next, pool_start));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE)
        == child_a);
    TEST_CHECK(
        alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE)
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

    TEST_CHECK(alia_instance_id_equal(child_a_base, pool_start));
    TEST_CHECK(alia_instance_id_equal(
        child_b_id, alia_instance_id_at(child_a_base, 2)));
    TEST_CHECK(alia_instance_id_equal(
        pool->next, alia_instance_id_at(pool_start, 3)));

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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u, 3);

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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot seed_slot = layout_slot(256u, 16u, 1);

    // Advance the real pool so that INIT IDs are visibly distinct from the
    // start of the pool.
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
        alia_test_substrate_block_type_identity_count(discovery_slot.index)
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
} keyed_visit_state;

static void*
keyed_visit_object(
    substrate_fixture* t,
    alia_substrate_key_scope* scope,
    uint64_t key,
    keyed_visit_state* state,
    int object_id)
{
    ensure_layout_slot(&keyed_block_slot, 512u, 16u, 0);
    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(&t->ctx),
        scope,
        alia_id_view_make_u64(key),
        &keyed_block_slot,
        NO_SITE);
    alia_substrate_use_result use = alia_substrate_use(
        alia_ctx_kernel(&t->ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(use.ptr != NULL);
    test_object* obj = (test_object*) use.ptr;
    if (use.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT)
    {
        obj->state = &state->destroy_state;
        obj->id = object_id;
        obj->cached_value = 0;
        if (state->ptr_count < 8)
            state->ptrs[state->ptr_count++] = use.ptr;
    }
    return use.ptr;
}

static void
keyed_visit_end(substrate_fixture* t)
{
    alia_substrate_end_keyed_block(alia_ctx_kernel(&t->ctx));
}

static void
run_keyed_pass(
    substrate_fixture* t,
    alia_substrate_key_table* table,
    keyed_visit_state* state,
    uint64_t const* keys,
    size_t key_count)
{
    alia_substrate_key_scope* scope
        = alia_substrate_begin_key_scope(alia_ctx_kernel(&t->ctx), table);
    for (size_t i = 0; i < key_count; ++i)
    {
        keyed_visit_object(t, scope, keys[i], state, (int) keys[i]);
        keyed_visit_end(t);
    }
    alia_substrate_end_key_scope(alia_ctx_kernel(&t->ctx), scope);
}

static void
test_keyed_block_basic(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot root_block_slot
        = layout_slot(4096u, 16u, 0);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_substrate_key_table* table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE);
    TEST_ASSERT(table != NULL);

    uint64_t keys[] = {1u, 2u};
    run_keyed_pass(&t, table, &state, keys, 2);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    alia_substrate_key_scope* scope
        = alia_substrate_begin_key_scope(alia_ctx_kernel(&t.ctx), table);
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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot root_block_slot
        = layout_slot(4096u, 16u, 0);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_substrate_key_table* table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE);
    uint64_t pass1[] = {2u, 1u};
    run_keyed_pass(&t, table, &state, pass1, 2);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    uint64_t pass2[] = {1u, 2u};
    run_keyed_pass(&t, table, &state, pass2, 2);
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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot root_block_slot
        = layout_slot(4096u, 16u, 0);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_substrate_key_table* table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE);
    uint64_t pass1[] = {1u, 2u, 3u};
    run_keyed_pass(&t, table, &state, pass1, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    uint64_t pass2[] = {1u, 2u};
    run_keyed_pass(&t, table, &state, pass2, 2);
    alia_substrate_sweep_table_keys(alia_ctx_kernel(&t.ctx), table);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(state.destroy_state.count == 1);
    TEST_CHECK(state.destroy_state.ids[0] == 3);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_scope_requires_explicit_delete(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot root_block_slot
        = layout_slot(4096u, 16u, 0);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_substrate_key_table* table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx),
        ALIA_SUBSTRATE_KEY_TABLE_REQUIRES_EXPLICIT_DELETE,
        NO_SITE);
    uint64_t pass1[] = {1u, 2u, 3u};
    run_keyed_pass(&t, table, &state, pass1, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    uint64_t pass2[] = {1u, 2u};
    run_keyed_pass(&t, table, &state, pass2, 2);
    alia_substrate_sweep_table_keys(alia_ctx_kernel(&t.ctx), table);
    TEST_CHECK(state.destroy_state.count == 0);

    alia_substrate_delete_key(table, alia_id_view_make_u64(3u));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    uint64_t pass3[] = {1u, 2u};
    run_keyed_pass(&t, table, &state, pass3, 2);
    alia_substrate_sweep_table_keys(alia_ctx_kernel(&t.ctx), table);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    TEST_CHECK(state.destroy_state.count == 1);
    TEST_CHECK(state.destroy_state.ids[0] == 3);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_nested_scopes(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot root_block_slot
        = layout_slot(4096u, 16u, 0);
    alia_substrate_block_type_slot outer_keyed_slot
        = layout_slot(512u, 16u, 0);
    keyed_visit_state outer_state;
    keyed_visit_state inner_state;
    memset(&outer_state, 0, sizeof(outer_state));
    memset(&inner_state, 0, sizeof(inner_state));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_substrate_key_table* outer_table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE);
    alia_substrate_key_scope* outer
        = alia_substrate_begin_key_scope(alia_ctx_kernel(&t.ctx), outer_table);
    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(&t.ctx),
        outer,
        alia_id_view_make_u64(1u),
        &outer_keyed_slot,
        NO_SITE);
    alia_substrate_key_table* inner_table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE);
    alia_substrate_key_scope* inner
        = alia_substrate_begin_key_scope(alia_ctx_kernel(&t.ctx), inner_table);
    void* inner_ptr = keyed_visit_object(&t, inner, 1u, &inner_state, 101);
    keyed_visit_end(&t);
    alia_substrate_end_key_scope(alia_ctx_kernel(&t.ctx), inner);
    alia_substrate_use_result outer_use = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_memory_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(outer_use.ptr != NULL);
    void* outer_ptr = outer_use.ptr;
    test_object* outer_obj = (test_object*) outer_use.ptr;
    if (outer_use.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT)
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

static void
test_keyed_block_partial_pass(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot root_block_slot
        = layout_slot(4096u, 16u, 0);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_substrate_key_table* table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE);
    uint64_t pass1[] = {1u, 2u, 3u};
    run_keyed_pass(&t, table, &state, pass1, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_reset_traversal(t.fixture, false);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    uint64_t partial[] = {1u, 2u};
    run_keyed_pass(&t, table, &state, partial, 2);
    alia_substrate_sweep_table_keys(alia_ctx_kernel(&t.ctx), table);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    TEST_CHECK(state.destroy_state.count == 0);

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    run_keyed_pass(&t, table, &state, partial, 2);
    alia_substrate_sweep_table_keys(alia_ctx_kernel(&t.ctx), table);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    TEST_CHECK(state.destroy_state.count == 1);
    TEST_CHECK(state.destroy_state.ids[0] == 3);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_keyed_block_partial_preserves_prediction(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot root_block_slot
        = layout_slot(4096u, 16u, 0);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    alia_substrate_key_table* table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE);
    uint64_t pass1[] = {1u, 2u, 3u};
    run_keyed_pass(&t, table, &state, pass1, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_reset_traversal(t.fixture, false);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    uint64_t scrambled[] = {3u, 1u, 2u};
    run_keyed_pass(&t, table, &state, scrambled, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    run_keyed_pass(&t, table, &state, pass1, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);
    uint64_t reordered[] = {3u, 1u, 2u};
    run_keyed_pass(&t, table, &state, reordered, 3);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    TEST_CHECK(state.ptr_count == 3);
    TEST_CHECK(state.destroy_state.count == 0);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_key_table_cache_clear_on_deactivate(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    alia_substrate_block_type_slot root_block_slot
        = layout_slot(4096u, 16u, 0);
    alia_substrate_block_type_slot child_slot = layout_slot(4096u, 16u, 0);
    keyed_visit_state state;
    memset(&state, 0, sizeof(state));

    alia_substrate_anchor* child = NULL;
    alia_substrate_key_table* table = NULL;
    void* keyed_ptrs[2];

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    child = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(child != NULL);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);

    table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE);
    TEST_ASSERT(table != NULL);

    alia_substrate_key_scope* scope
        = alia_substrate_begin_key_scope(alia_ctx_kernel(&t.ctx), table);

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

    alia_substrate_deactivate_anchor(system, child);

    TEST_CHECK(state.destroy_state.clear_cache_count == 2);
    TEST_CHECK(
        (state.destroy_state.clear_cache_ids[0] == 1
         && state.destroy_state.clear_cache_ids[1] == 2)
        || (state.destroy_state.clear_cache_ids[0] == 2
            && state.destroy_state.clear_cache_ids[1] == 1));
    TEST_CHECK(state.destroy_state.count == 0);
    TEST_CHECK(((test_object*) keyed_ptrs[0])->cached_value == 0);
    TEST_CHECK(((test_object*) keyed_ptrs[1])->cached_value == 0);

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE) == child);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);
    TEST_CHECK(
        alia_substrate_use_key_table(
            alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE)
        == table);

    scope = alia_substrate_begin_key_scope(alia_ctx_kernel(&t.ctx), table);

    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(&t.ctx),
        scope,
        alia_id_view_make_u64(1u),
        &keyed_block_slot,
        NO_SITE);
    alia_substrate_use_result reuse1 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(reuse1.ptr != NULL);
    TEST_CHECK(reuse1.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL);
    TEST_CHECK(reuse1.ptr == keyed_ptrs[0]);
    alia_substrate_end_keyed_block(alia_ctx_kernel(&t.ctx));

    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(&t.ctx),
        scope,
        alia_id_view_make_u64(2u),
        &keyed_block_slot,
        NO_SITE);
    alia_substrate_use_result reuse2 = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(reuse2.ptr != NULL);
    TEST_CHECK(reuse2.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL);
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
test_key_table_cache_clear_preserves_sibling_block(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    alia_substrate_block_type_slot root_block_slot
        = layout_slot(4096u, 16u, 0);
    alia_substrate_block_type_slot child_slot = layout_slot(4096u, 16u, 0);
    alia_substrate_block_type_slot sibling_slot = layout_slot(1024u, 16u, 0);

    test_state sibling_state;
    memset(&sibling_state, 0, sizeof(sibling_state));
    keyed_visit_state keyed_state;
    memset(&keyed_state, 0, sizeof(keyed_state));

    alia_substrate_anchor* keyed_child = NULL;
    alia_substrate_anchor* sibling_child = NULL;
    void* sibling_obj_ptr = NULL;
    void* keyed_ptr = NULL;

    alia_test_substrate_fixture_advance_refresh(t.fixture);
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), root, &root_block_slot, NO_SITE);

    keyed_child = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(keyed_child != NULL);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), keyed_child, &child_slot, NO_SITE);
    alia_substrate_key_table* table = alia_substrate_use_key_table(
        alia_ctx_kernel(&t.ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL, NO_SITE);
    alia_substrate_key_scope* scope
        = alia_substrate_begin_key_scope(alia_ctx_kernel(&t.ctx), table);
    keyed_ptr = keyed_visit_object(&t, scope, 1u, &keyed_state, 1);
    ((test_object*) keyed_ptr)->cached_value = 42;
    keyed_visit_end(&t);
    alia_substrate_end_key_scope(alia_ctx_kernel(&t.ctx), scope);
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    sibling_child
        = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    TEST_ASSERT(sibling_child != NULL);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), sibling_child, &sibling_slot, NO_SITE);
    alia_substrate_use_result sibling_use = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(sibling_use.ptr != NULL);
    sibling_obj_ptr = sibling_use.ptr;
    ((test_object*) sibling_use.ptr)->state = &sibling_state;
    ((test_object*) sibling_use.ptr)->id = 10;
    ((test_object*) sibling_use.ptr)->cached_value = 77;
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));

    alia_substrate_deactivate_anchor(system, keyed_child);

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

// Traverse a root block holding a child block (with two IDs and an object)
// that holds a nested block (with one ID). Return the child's anchor.
static alia_substrate_anchor*
traverse_logged_blocks(
    substrate_fixture* t,
    test_state* state,
    alia_instance_id* child_ids,
    alia_instance_id* nested_id)
{
    static alia_substrate_block_type_slot root_slot = {0};
    ensure_layout_slot(&root_slot, 256u, 16u, 0);
    static alia_substrate_block_type_slot child_slot = {0};
    ensure_layout_slot(&child_slot, 256u, 16u, 2);
    static alia_substrate_block_type_slot nested_slot = {0};
    ensure_layout_slot(&nested_slot, 256u, 16u, 1);

    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);

    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_anchor(t->fixture),
        &root_slot,
        NO_SITE);
    alia_substrate_anchor* child = alia_substrate_use_anchor(kernel, NO_SITE);
    alia_substrate_begin_block(kernel, child, &child_slot, NO_SITE);
    *child_ids = alia_substrate_use_id(kernel, NO_SITE);
    (void) alia_substrate_use_id(kernel, NO_SITE);
    alia_substrate_use_result obj = alia_substrate_use(
        kernel, &test_object_type, sizeof(test_object), NO_SITE);
    if (obj.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT)
    {
        ((test_object*) obj.ptr)->state = state;
        ((test_object*) obj.ptr)->id = 1;
    }
    alia_substrate_anchor* nested = alia_substrate_use_anchor(kernel, NO_SITE);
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

// Check that the live entries in the log of `system` from `cursor` onward are
// exactly the child and nested ranges (in either order).
static void
check_logged_blocks(
    alia_substrate_system* system,
    uint32_t cursor,
    alia_instance_id child_ids,
    alia_instance_id nested_id)
{
    TEST_CHECK(count_live_entries(system, cursor) == 2);
    uint32_t count = 0;
    alia_instance_id_range const* log
        = alia_substrate_read_deactivations(system, cursor, &count);
    int saw_child = 0;
    int saw_nested = 0;
    for (uint32_t i = 0; i != count; ++i)
    {
        if (log[i].base.value == child_ids.value && log[i].count == 2)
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
    alia_substrate_anchor* child
        = traverse_logged_blocks(&t, &state, &child_ids, &nested_id);

    // Clearing caches reaches the object in the child block, but it doesn't
    // deactivate anything, so nothing is logged.
    alia_substrate_clear_caches(system);
    TEST_CHECK(state.clear_cache_count == 1);
    TEST_CHECK(state.last_mode == ALIA_SUBSTRATE_CLEAR_CACHE);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == cursor);

    // The blocks are still active, so deactivating the child still works.
    alia_substrate_deactivate_anchor(system, child);
    TEST_CHECK(state.clear_cache_count == 2);
    TEST_CHECK(state.last_mode == ALIA_SUBSTRATE_DEACTIVATE);
    check_logged_blocks(system, cursor, child_ids, nested_id);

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
    alia_substrate_anchor* child
        = traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    TEST_CHECK(count_live_entries(system, cursor) == 0);

    // Deactivating the child logs it along with the block nested inside it.
    alia_substrate_deactivate_anchor(system, child);
    check_logged_blocks(system, cursor, child_ids, nested_id);
    TEST_CHECK(state.clear_cache_count == 1);

    // Deactivating it again does nothing, not even clearing caches.
    alia_substrate_deactivate_anchor(system, child);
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
    alia_substrate_deactivate_anchor(system, child);
    check_logged_blocks(system, cursor, child_ids, nested_id);
    TEST_CHECK(state.clear_cache_count == 2);

    // Trimming discards entries before the cursor. A reader whose cursor is
    // behind the start of the log reads what remains.
    alia_substrate_trim_deactivation_log(system, cursor);
    check_logged_blocks(system, 0, child_ids, nested_id);

    // Reactivating a block whose entry has been trimmed is harmless.
    cursor = alia_substrate_deactivation_log_end(system);
    alia_substrate_trim_deactivation_log(system, cursor);
    (void) traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == cursor);

    // Destroying blocks that are already inactive doesn't log them again.
    alia_substrate_deactivate_anchor(system, child);
    cursor = alia_substrate_deactivation_log_end(system);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == cursor);
    TEST_CHECK(state.count == 1);

    // Destroying active blocks logs them.
    (void) traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    check_logged_blocks(system, cursor, child_ids, nested_id);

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
        alia_substrate_anchor* child
            = traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
        alia_substrate_deactivate_anchor(system, child);
    }
    uint32_t const end = alia_substrate_deactivation_log_end(system);
    TEST_CHECK(end - start == 6);
    // The oldest entries were evicted, so reading from the start yields what
    // remains.
    (void) alia_substrate_read_deactivations(system, start, &count);
    TEST_CHECK(count == 4);
    check_logged_blocks(system, end - 2, child_ids, nested_id);

    // Shrinking the log keeps the newest entries without changing sequence
    // numbers.
    alia_substrate_set_deactivation_log_capacity(system, 1);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == end);
    (void) alia_substrate_read_deactivations(system, start, &count);
    TEST_CHECK(count == 1);

    // A capacity of 0 disables the log.
    alia_substrate_set_deactivation_log_capacity(system, 0);
    alia_substrate_anchor* child
        = traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    alia_substrate_deactivate_anchor(system, child);
    TEST_CHECK(alia_substrate_deactivation_log_end(system) == end);
    (void) alia_substrate_read_deactivations(system, start, &count);
    TEST_CHECK(count == 0);

    // Logging resumes once the log has room again.
    alia_substrate_set_deactivation_log_capacity(system, 8);
    (void) traverse_logged_blocks(&t, &state, &child_ids, &nested_id);
    alia_substrate_deactivate_anchor(system, child);
    check_logged_blocks(system, end, child_ids, nested_id);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_discovery_cleanup_is_deferred(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    test_state state;
    memset(&state, 0, sizeof(state));

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_block_type_slot slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_use_result use = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(use.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY);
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

static void
test_substrate_discovery_releases_known_children(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_instance_id_pool* pool
        = alia_test_substrate_fixture_instance_ids(t.fixture);
    test_state state;
    memset(&state, 0, sizeof(state));

    // The child's type is already known, so it's created for real even
    // though its parent is being discovered.
    alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u, 1);

    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);

    alia_substrate_block_type_slot slot = {0};
    alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
    alia_substrate_begin_block(alia_ctx_kernel(&t.ctx), root, &slot, NO_SITE);
    alia_substrate_anchor* child
        = alia_substrate_use_anchor(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_begin_block(
        alia_ctx_kernel(&t.ctx), child, &child_slot, NO_SITE);
    alia_instance_id const child_id
        = alia_substrate_use_id(alia_ctx_kernel(&t.ctx), NO_SITE);
    alia_substrate_use_result use = alia_substrate_use(
        alia_ctx_kernel(&t.ctx),
        &test_object_type,
        sizeof(test_object),
        NO_SITE);
    TEST_ASSERT(use.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
    ((test_object*) use.ptr)->state = &state;
    ((test_object*) use.ptr)->id = 3;
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(&t.ctx));
    TEST_CHECK(
        alia_instance_id_equal(pool->next, alia_instance_id_at(child_id, 1)));
    TEST_CHECK(state.count == 0);

    // The anchor is a discovered field, so finishing the traversal cleans it
    // up, which destroys the child block (rather than leaking it).
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    TEST_CHECK(state.count == 1);
    TEST_CHECK(state.ids[0] == 3);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_substrate_discovery_ids_are_reserved(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);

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

    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    test_state state;
    memset(&state, 0, sizeof(state));
    alia_substrate_block_type* type = NULL;
    void* object = NULL;

    // The first pass discovers the block's type, which goes to the owner
    // rather than to a slot.
    enum alia_substrate_block_traversal_mode const expected_modes[]
        = {ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY,
           ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT,
           ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL};
    for (int i = 0; i != 3; ++i)
    {
        alia_test_substrate_fixture_reset_traversal(t.fixture, true);
        alia_stack_reset(&t.stack);
        alia_test_substrate_fixture_prepare_refresh_event(t.fixture, &t.ctx);
        alia_substrate_begin_standalone_block(
            alia_ctx_kernel(&t.ctx), root, &type, NO_SITE);
        alia_substrate_use_result use = alia_substrate_use(
            alia_ctx_kernel(&t.ctx),
            &test_object_type,
            sizeof(test_object),
            NO_SITE);
        TEST_CHECK(use.mode == expected_modes[i]);
        if (use.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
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

#if !ALIA_DEVELOPMENT && ALIA_HARDENED

// Without development checks, a traversal that initializes a block but
// doesn't reach all of its fields destroys the block, cleaning up only the
// fields that it reached.
static void
test_substrate_incomplete_initialization_is_undone(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_kernel_context* kernel = alia_ctx_kernel(&t.ctx);
    alia_substrate_anchor* root
        = alia_test_substrate_fixture_root_anchor(t.fixture);
    alia_substrate_block_type_slot slot = layout_slot(256u, 16u, 0);
    test_state state;
    memset(&state, 0, sizeof(state));

    // The first block records two objects.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);
    alia_substrate_begin_block(kernel, root, &slot, NO_SITE);
    for (int i = 0; i != 2; ++i)
    {
        test_object* obj
            = (test_object*) alia_substrate_use(
                  kernel, &test_object_type, sizeof(test_object), NO_SITE)
                  .ptr;
        obj->state = &state;
        obj->id = i;
    }
    alia_substrate_end_block(kernel);
    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.count == 2);

    // The next one only reaches the first.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);
    alia_substrate_begin_block(kernel, root, &slot, NO_SITE);
    test_object* obj
        = (test_object*) alia_substrate_use(
              kernel, &test_object_type, sizeof(test_object), NO_SITE)
              .ptr;
    obj->state = &state;
    obj->id = 10;
    alia_substrate_end_block(kernel);
    TEST_CHECK(root->block == NULL);
    TEST_CHECK(state.count == 3);
    TEST_CHECK(state.ids[2] == 10);

    // A later pass that reaches both creates the block again.
    alia_test_substrate_fixture_reset_traversal(t.fixture, true);
    alia_stack_reset(&t.stack);
    alia_substrate_begin_block(kernel, root, &slot, NO_SITE);
    for (int i = 0; i != 2; ++i)
    {
        alia_substrate_use_result use = alia_substrate_use(
            kernel, &test_object_type, sizeof(test_object), NO_SITE);
        TEST_CHECK(use.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT);
        ((test_object*) use.ptr)->state = &state;
        ((test_object*) use.ptr)->id = 20 + i;
    }
    alia_substrate_end_block(kernel);
    TEST_CHECK(root->block != NULL);
    TEST_CHECK(state.count == 3);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    TEST_CHECK(state.count == 5);
    TEST_CHECK(state.ids[3] == 21);
    TEST_CHECK(state.ids[4] == 20);

    substrate_fixture_destroy(&t);
}

#endif

#if ALIA_DEVELOPMENT || ALIA_HARDENED

// state for catching panics
static jmp_buf panic_jump;
static char panic_message[1024];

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
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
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
        alia_test_substrate_fixture_root_anchor(t->fixture),
        pass->slot,
        NO_SITE);
    for (size_t i = 0; i != pass->count; ++i)
        use_bytes(kernel, pass->sizes[i]);
    alia_substrate_end_block(kernel);
}

#endif

#if ALIA_HARDENED

static void
test_substrate_overflow_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    // The type has room for 64 bytes of fields after the block header. Its
    // fields haven't been recorded, so validation doesn't catch this first.
    alia_substrate_block_type_slot slot = layout_slot(80u, 16u, 0);
    size_t const sizes[] = {32u, 64u};
    sized_pass const pass = {&slot, sizes, 2};
    TEST_CHECK(panics(&t, run_sized_pass, &pass));
    TEST_CHECK(
        strstr(panic_message, "more memory than its type declares") != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

static void
test_anchor_of_another_type_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    // The root anchor gets a block of the first type, and then a pass begins
    // a block of the second type there.
    alia_substrate_block_type_slot first_slot = layout_slot(256u, 16u, 0);
    alia_substrate_block_type_slot second_slot = layout_slot(256u, 16u, 0);
    sized_pass const first = {&first_slot, NULL, 0};
    sized_pass const second = {&second_slot, NULL, 0};
    TEST_CHECK(!panics(&t, run_sized_pass, &first));
    TEST_CHECK(panics(&t, run_sized_pass, &second));
    TEST_CHECK(
        strstr(panic_message, "An anchor holds a block of a different type")
        != NULL);
    TEST_MSG("message: %s", panic_message);

    alia_test_substrate_fixture_cleanup_root_block(t.fixture);
    substrate_fixture_destroy(&t);
}

#endif

#if !ALIA_DEVELOPMENT && ALIA_HARDENED

// a field for `run_typed_pass` to use
typedef struct typed_field
{
    alia_substrate_field_type const* type;
    size_t size;
} typed_field;

// a pass over the root block that uses the given fields - The test objects
// that it initializes refer to `state`.
typedef struct typed_pass
{
    alia_substrate_block_type_slot* slot;
    typed_field const* fields;
    size_t count;
    test_state* state;
} typed_pass;

static void
run_typed_pass(substrate_fixture* t, void const* data)
{
    typed_pass const* pass = (typed_pass const*) data;
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_anchor(t->fixture),
        pass->slot,
        NO_SITE);
    for (size_t i = 0; i != pass->count; ++i)
    {
        alia_substrate_use_result use = alia_substrate_use(
            kernel, pass->fields[i].type, pass->fields[i].size, NO_SITE);
        if (pass->fields[i].type == &test_object_type
            && use.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT)
        {
            ((test_object*) use.ptr)->state = pass->state;
            ((test_object*) use.ptr)->id = (int) i;
        }
    }
    alia_substrate_end_block(kernel);
}

// Without development checks, a block's fields are only checked where they
// have cleanup functions. In each case below, the first pass records the
// type's fields, and the second differs from them in one way.
static void
test_substrate_cleanup_field_checks(void)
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
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u, 0);
        typed_pass const recorded = {&slot, plain, 1, &state};
        typed_pass const changed = {&slot, cleaned, 1, &state};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(
                panic_message,
                "A block used a field with a cleanup function where its type "
                "has none like it")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
        TEST_CHECK(state.count == 0);
    }

    // A plain field where the type has one with a cleanup function
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u, 0);
        typed_pass const recorded = {&slot, cleaned, 1, &state};
        typed_pass const changed = {&slot, plain, 1, &state};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(
                panic_message,
                "A block used a field without a cleanup function where its "
                "type has one")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        // The object that the first pass initialized is still there to be
        // cleaned up.
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
        TEST_CHECK(state.count == 1);
    }

    // The right number of fields, but with an empty one where the type has
    // its last field with a cleanup function - The empty field is at the
    // offset of the one that it replaces, so it doesn't overlap it.
    {
        alia_substrate_block_type_slot slot = layout_slot(256u, 16u, 0);
        typed_field const recorded_fields[]
            = {{&bytes_type, 32u}, {&test_object_type, size}};
        typed_field const changed_fields[]
            = {{&bytes_type, 32u}, {&bytes_type, 0u}};
        typed_pass const recorded = {&slot, recorded_fields, 2, &state};
        typed_pass const changed = {&slot, changed_fields, 2, &state};
        TEST_CHECK(!panics(&t, run_typed_pass, &recorded));
        TEST_CHECK(panics(&t, run_typed_pass, &changed));
        TEST_CHECK(
            strstr(
                panic_message,
                "A block's traversal didn't reach all of the fields of its "
                "type that have cleanup functions")
            != NULL);
        TEST_MSG("message: %s", panic_message);
        alia_test_substrate_fixture_cleanup_root_block(t.fixture);
        TEST_CHECK(state.count == 2);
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
        alia_test_substrate_fixture_root_anchor(t->fixture),
        pass->slot,
        NO_SITE);
    alia_substrate_use(kernel, pass->field, pass->size, pass->site);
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
    alia_substrate_block_type_slot slot = layout_slot(256u, 16u, 0);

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
test_substrate_incomplete_traversal_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    alia_substrate_block_type_slot slot = layout_slot(256u, 16u, 0);
    size_t const sizes[] = {32u, 32u};
    sized_pass const full = {&slot, sizes, 2};
    sized_pass const partial = {&slot, sizes, 1};

    // The first pass records two fields, and a later one stops short of
    // them.
    TEST_CHECK(!panics(&t, run_sized_pass, &full));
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

static void
test_substrate_extra_field_panics(void)
{
    substrate_fixture t;
    substrate_fixture_init(&t);

    // The first pass records one field, and a later one uses a second. The
    // type has room for it, so only validation catches it.
    alia_substrate_block_type_slot slot = layout_slot(256u, 16u, 0);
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

// a pass over the root block, which holds an anchor for a child block
typedef struct child_pass
{
    alia_substrate_block_type_slot* root_slot;
    // slot of the child's type, or null to leave the child out
    alia_substrate_block_type_slot* child_slot;
    // whether the pass deactivates the child's anchor first
    bool deactivate;
} child_pass;

static void
run_child_pass(substrate_fixture* t, void const* data)
{
    child_pass const* pass = (child_pass const*) data;
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_anchor(t->fixture),
        pass->root_slot,
        NO_SITE);
    alia_substrate_anchor* anchor = alia_substrate_use_anchor(kernel, NO_SITE);
    if (pass->deactivate)
    {
        alia_substrate_deactivate_anchor(
            alia_test_substrate_fixture_system(t->fixture), anchor);
    }
    if (pass->child_slot)
    {
        alia_substrate_begin_block(kernel, anchor, pass->child_slot, NO_SITE);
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

    alia_substrate_block_type_slot root_slot = layout_slot(256u, 16u, 0);
    alia_substrate_block_type_slot child_slot = layout_slot(64u, 16u, 0);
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
    COMPONENT_ENDED_TWICE
} component_pass;

static alia_substrate_block_type_slot component_slot = {0};

static void
run_component_pass(substrate_fixture* t, void const* data)
{
    component_pass const pass = *(component_pass const*) data;
    alia_kernel_context* kernel = alia_ctx_kernel(&t->ctx);
    alia_substrate_begin_block(
        kernel,
        alia_test_substrate_fixture_root_anchor(t->fixture),
        &component_slot,
        NO_SITE);
    alia_substrate_begin_component(kernel, "lib", ALIA_SITE("widget"));
    (void) alia_substrate_use_id(kernel, NO_SITE);
    if (pass != COMPONENT_NOT_ENDED)
        alia_substrate_end_component(kernel);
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

    // The walk lists the markers around the ID.
    alia_substrate_block const* root = alia_substrate_root_block(system);
    TEST_ASSERT(root != NULL);
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, root, &info);
    TEST_CHECK(info.field_count == 3u);
    alia_substrate_field_info field;
    alia_substrate_get_field_info(system, root, 0, &field);
    TEST_CHECK(field.kind == ALIA_SUBSTRATE_FIELD_COMPONENT_BEGIN);
    TEST_CHECK(field.module && strcmp(field.module, "lib") == 0);
    TEST_CHECK(field.site.label && strcmp(field.site.label, "widget") == 0);
    TEST_CHECK(field.size == 0u);
    alia_substrate_get_field_info(system, root, 1, &field);
    TEST_CHECK(field.kind == ALIA_SUBSTRATE_FIELD_INSTANCE_ID);
    alia_substrate_get_field_info(system, root, 2, &field);
    TEST_CHECK(field.kind == ALIA_SUBSTRATE_FIELD_COMPONENT_END);

    // A component has to end in the block that it began in.
    component_pass const not_ended = COMPONENT_NOT_ENDED;
    TEST_CHECK(panics(&t, run_component_pass, &not_ended));
    TEST_CHECK(strstr(panic_message, "didn't end in it") != NULL);
    TEST_MSG("message: %s", panic_message);
    component_pass const ended_twice = COMPONENT_ENDED_TWICE;
    TEST_CHECK(panics(&t, run_component_pass, &ended_twice));
    TEST_CHECK(strstr(panic_message, "didn't begin in") != NULL);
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

void
substrate_tests(void)
{
    test_basic_block();
    test_basic_block_discovery();
    test_substrate_use_anchor();
    test_substrate_destructors();
    test_substrate_deactivate_anchor();
    test_substrate_deactivation_log();
    test_substrate_clear_caches();
    test_substrate_deactivation_log_capacity();
    test_substrate_path_for_object_flat();
    test_substrate_path_for_object_nested();
    test_substrate_path_for_object_stable_normal_pass();
    test_substrate_path_for_object_discovery();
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
    test_keyed_scope_requires_explicit_delete();
    test_keyed_block_nested_scopes();
    test_keyed_block_partial_pass();
    test_keyed_block_partial_preserves_prediction();
    test_key_table_cache_clear_on_deactivate();
    test_key_table_cache_clear_preserves_sibling_block();
    test_substrate_discovery_cleanup_is_deferred();
    test_substrate_discovery_releases_known_children();
    test_substrate_discovery_ids_are_reserved();
    test_substrate_standalone_block();
#if !ALIA_DEVELOPMENT && ALIA_HARDENED
    test_substrate_incomplete_initialization_is_undone();
    test_substrate_cleanup_field_checks();
#endif
#if ALIA_HARDENED
    test_substrate_overflow_panics();
    test_anchor_of_another_type_panics();
#endif
#if ALIA_DEVELOPMENT
    test_substrate_identity_validation();
    test_substrate_incomplete_traversal_panics();
    test_substrate_extra_field_panics();
    test_substrate_lifecycle_outside_refresh_panics();
    test_substrate_walk_during_pass_panics();
    test_substrate_components();
#endif
}
