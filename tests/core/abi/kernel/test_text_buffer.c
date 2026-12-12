#include <alia/test/kernel/substrate_fixture.h>

#include <alia/abi/base/arena.h>
#include <alia/abi/base/stack.h>
#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/ids.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/kernel/text_buffer.h>
#include <alia/abi/ui/context.h>

#include <stdlib.h>
#include <string.h>

// Acutest main is provided by `tests/core/abi/runner.c`.
#define TEST_NO_MAIN
#include "acutest.h"

static void*
test_alloc(void* user_data, size_t size, size_t alignment)
{
    (void) user_data;
#if defined(_MSC_VER)
    return _aligned_malloc(size, alignment);
#else
    size_t rounded = (size + alignment - 1u) / alignment * alignment;
    return aligned_alloc(alignment, rounded);
#endif
}

static void
test_free(void* user_data, void* ptr, size_t size, size_t alignment)
{
    (void) user_data;
    (void) size;
    (void) alignment;
#if defined(_MSC_VER)
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}

typedef struct buffer_fixture
{
    alia_test_substrate_fixture* fixture;
    alia_stack stack;
    void* stack_buffer;
    void* scratch_buffer;
    // slot for the root block's type - Each fixture gets a new type, since
    // each test's root block holds different fields.
    alia_substrate_block_type_slot root_slot;
    alia_ui_context ctx;
    // event for passes that aren't refresh passes
    alia_event input_event;
} buffer_fixture;

static void
buffer_fixture_init(buffer_fixture* t)
{
    memset(t, 0, sizeof(*t));
    alia_general_allocator allocator
        = {.alloc = test_alloc, .free = test_free, .user_data = NULL};
    t->fixture = alia_test_substrate_fixture_create(allocator);
    TEST_ASSERT(t->fixture != NULL);
    t->stack_buffer = test_alloc(NULL, 64u * 1024u, ALIA_MAX_ALIGN);
    TEST_ASSERT(t->stack_buffer != NULL);
    alia_stack_bind(
        &t->stack, t->stack_buffer, 64u * 1024u, alia_grow_callback_none());
    t->ctx.kernel.substrate
        = alia_test_substrate_fixture_traversal(t->fixture);
    t->ctx.kernel.stack = &t->stack;
    t->scratch_buffer = test_alloc(NULL, 64u * 1024u, ALIA_MAX_ALIGN);
    TEST_ASSERT(t->scratch_buffer != NULL);
    alia_bump_allocator_bind(
        &t->ctx.kernel.scratch,
        t->scratch_buffer,
        64u * 1024u,
        alia_grow_callback_none());
    t->input_event.category = ALIA_CATEGORY_INPUT;
    t->root_slot.index
        = alia_test_substrate_create_block_type(4096u, 16u, 256u);
}

static void
buffer_fixture_destroy(buffer_fixture* t)
{
    alia_test_substrate_fixture_cleanup_root_block(t->fixture);
    test_free(NULL, t->stack_buffer, 0, ALIA_MAX_ALIGN);
    test_free(NULL, t->scratch_buffer, 0, ALIA_MAX_ALIGN);
    alia_test_substrate_fixture_destroy(t->fixture);
}

static alia_kernel_context*
kernel(buffer_fixture* t)
{
    return alia_ctx_kernel(&t->ctx);
}

// Begin a pass over the root block with the type in `slot` (which is filled
// in if the pass discovers the block's type).
static void
begin_pass_with_slot(
    buffer_fixture* t, bool refresh, alia_substrate_block_type_slot* slot)
{
    alia_test_substrate_fixture_prepare_refresh_event(t->fixture, &t->ctx);
    if (refresh)
    {
        alia_test_substrate_fixture_advance_refresh(t->fixture);
    }
    else
    {
        t->ctx.kernel.events->event = &t->input_event;
        t->ctx.kernel.refresh = false;
    }
    alia_test_substrate_fixture_reset_traversal(t->fixture, true);
    alia_stack_reset(&t->stack);
    alia_arena_reset(&t->ctx.kernel.scratch);
    alia_substrate_site const site = {0};
    alia_substrate_begin_block(
        kernel(t),
        alia_test_substrate_fixture_root_anchor(t->fixture),
        slot,
        site);
}

static void
begin_pass(buffer_fixture* t, bool refresh)
{
    begin_pass_with_slot(t, refresh, &t->root_slot);
}

static void
end_pass(buffer_fixture* t)
{
    alia_substrate_end_block(kernel(t));
}

static bool
text_is(alia_text_input_signal text, char const* expected)
{
    size_t const length = strlen(expected);
    return text.length == length && memcmp(text.text, expected, length) == 0
        && text.text[length] == '\0';
}

// Run a pass with a single `alia_snprintf` call site.
static alia_text_input_signal
run_items_pass(buffer_fixture* t, bool refresh, int count)
{
    begin_pass(t, refresh);
    alia_text_input_signal const text
        = alia_snprintf(kernel(t), 16, "%d items", count);
    end_pass(t);
    return text;
}

// Run a pass with a single call site that formats `text` into 256 bytes.
static alia_text_input_signal
run_long_pass(buffer_fixture* t, char const* text)
{
    begin_pass(t, true);
    alia_text_input_signal const result
        = alia_snprintf(kernel(t), 256, "%s", text);
    end_pass(t);
    return result;
}

#if defined(NDEBUG)
// Run a pass that assigns `text` to a buffer of 8 bytes.
static alia_text_input_signal
run_assign_pass(buffer_fixture* t, char const* text)
{
    begin_pass(t, true);
    alia_text_buffer* const buffer = alia_use_text_buffer(kernel(t), 8);
    alia_text_buffer_assign(kernel(t), buffer, text, strlen(text));
    end_pass(t);
    return alia_text_buffer_signal(buffer);
}
#endif

static void
test_revisions_are_unique(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);
    begin_pass(&t, true);
    alia_kernel* const k = alia_ctx_object(kernel(&t));
    uint64_t const a = alia_kernel_mint_revision(k);
    uint64_t const b = alia_kernel_mint_revision(k);
    TEST_CHECK(a != 0 && b != 0 && a != b);
    end_pass(&t);
    buffer_fixture_destroy(&t);
}

static void
test_formats_text(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);
    alia_text_input_signal const text = run_items_pass(&t, true, 3);
    TEST_CHECK(text_is(text, "3 items"));
    TEST_CHECK(!alia_id_view_is_null(text.value_id));
    buffer_fixture_destroy(&t);
}

static void
test_revision_changes_with_text(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);
    alia_text_input_signal const first = run_items_pass(&t, true, 3);
    alia_text_input_signal const same = run_items_pass(&t, true, 3);
    TEST_CHECK(alia_id_view_equal(first.value_id, same.value_id));
    alia_text_input_signal const changed = run_items_pass(&t, true, 4);
    TEST_CHECK(text_is(changed, "4 items"));
    TEST_CHECK(!alia_id_view_equal(first.value_id, changed.value_id));
    buffer_fixture_destroy(&t);
}

static void
test_only_writes_on_refresh_passes(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);
    alia_text_input_signal const refreshed = run_items_pass(&t, true, 3);
    // Text from the last refresh carries through other passes, even if the
    // arguments differ.
    alia_text_input_signal const input = run_items_pass(&t, false, 4);
    TEST_CHECK(text_is(input, "3 items"));
    TEST_CHECK(alia_id_view_equal(refreshed.value_id, input.value_id));
    alia_text_input_signal const next = run_items_pass(&t, true, 4);
    TEST_CHECK(text_is(next, "4 items"));
    buffer_fixture_destroy(&t);
}

// Run a pass in which one buffer is written from one of two branches.
static alia_text_input_signal
run_branch_pass(buffer_fixture* t, bool has_value, int value)
{
    begin_pass(t, true);
    alia_text_buffer* const buffer = alia_use_text_buffer(kernel(t), 16);
    if (has_value)
        alia_text_buffer_printf(kernel(t), buffer, "%d", value);
    else
        alia_text_buffer_printf(kernel(t), buffer, "--");
    end_pass(t);
    return alia_text_buffer_signal(buffer);
}

static void
test_branches_share_a_buffer(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);
    alia_text_input_signal const none = run_branch_pass(&t, false, 0);
    TEST_CHECK(text_is(none, "--"));
    alia_text_input_signal const some = run_branch_pass(&t, true, 7);
    TEST_CHECK(text_is(some, "7"));
    TEST_CHECK(!alia_id_view_equal(none.value_id, some.value_id));
    alia_text_input_signal const same = run_branch_pass(&t, true, 7);
    TEST_CHECK(alia_id_view_equal(some.value_id, same.value_id));
    buffer_fixture_destroy(&t);
}

static void
test_assign(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);
    begin_pass(&t, true);
    alia_text_buffer* const buffer = alia_use_text_buffer(kernel(&t), 8);
    // A new buffer has no text until something is written to it.
    TEST_CHECK(!alia_text_buffer_has_text(buffer));
    alia_text_buffer_assign(kernel(&t), buffer, "abcdef", 3);
    TEST_CHECK(alia_text_buffer_has_text(buffer));
    end_pass(&t);
    TEST_CHECK(text_is(alia_text_buffer_signal(buffer), "abc"));
    buffer_fixture_destroy(&t);
}

static void
test_growable_buffers(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);

    char long_text[401];
    memset(long_text, 'x', 400);
    long_text[400] = '\0';

    begin_pass(&t, true);
    alia_text_input_signal const first
        = alia_sprintf(kernel(&t), "%s", long_text);
    end_pass(&t);
    TEST_CHECK(text_is(first, long_text));

    begin_pass(&t, true);
    alia_text_input_signal const same
        = alia_sprintf(kernel(&t), "%s", long_text);
    end_pass(&t);
    TEST_CHECK(alia_id_view_equal(first.value_id, same.value_id));

    long_text[399] = 'y';
    begin_pass(&t, true);
    alia_text_input_signal const changed
        = alia_sprintf(kernel(&t), "%s", long_text);
    end_pass(&t);
    TEST_CHECK(text_is(changed, long_text));
    TEST_CHECK(!alia_id_view_equal(first.value_id, changed.value_id));

    // Going back to short text works too.
    begin_pass(&t, true);
    alia_text_input_signal const short_text
        = alia_sprintf(kernel(&t), "%s", "short");
    end_pass(&t);
    TEST_CHECK(text_is(short_text, "short"));

    buffer_fixture_destroy(&t);
}

static void
test_revisions_count_changes(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);
    alia_text_input_signal const first = run_items_pass(&t, true, 3);
    // The low bit says that the buffer has text, and the rest counts its
    // changes.
    TEST_CHECK(alia_id_view_equal(first.value_id, alia_id_view_make_u32(3)));
    run_items_pass(&t, true, 3);
    alia_text_input_signal const changed = run_items_pass(&t, true, 4);
    TEST_CHECK(alia_id_view_equal(changed.value_id, alia_id_view_make_u32(5)));
    buffer_fixture_destroy(&t);
}

static void
test_revisions_are_local_to_their_buffers(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);
    begin_pass(&t, true);
    alia_text_input_signal const a = alia_snprintf(kernel(&t), 8, "a");
    alia_text_input_signal const b = alia_snprintf(kernel(&t), 8, "b");
    end_pass(&t);
    // Each buffer counts its own changes, so buffers with the same history
    // have the same value ID. Whatever chooses between them must tag the
    // choice.
    TEST_CHECK(alia_id_view_equal(a.value_id, b.value_id));
    buffer_fixture_destroy(&t);
}

static void
test_discovery_passes(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);

    // An empty slot makes the first pass a discovery pass, where the
    // substrate hands out scratch memory.
    alia_substrate_block_type_slot slot = {0};
    begin_pass_with_slot(&t, true, &slot);
    alia_text_input_signal fixed = alia_snprintf(kernel(&t), 16, "%d", 5);
    alia_text_input_signal growable = alia_sprintf(kernel(&t), "%s", "grown");
    // A growable buffer's text is only valid until the end of a discovery
    // pass, so it's checked here.
    TEST_CHECK(text_is(fixed, "5"));
    TEST_CHECK(text_is(growable, "grown"));
    alia_substrate_end_block(kernel(&t));

    begin_pass_with_slot(&t, true, &slot);
    fixed = alia_snprintf(kernel(&t), 16, "%d", 5);
    growable = alia_sprintf(kernel(&t), "%s", "grown");
    end_pass(&t);
    TEST_CHECK(text_is(fixed, "5"));
    TEST_CHECK(text_is(growable, "grown"));

    buffer_fixture_destroy(&t);
}

static void
test_growable_buffers_after_cache_clears(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);

    begin_pass(&t, true);
    alia_text_buffer* const buffer = alia_use_growable_text_buffer(kernel(&t));
    // A new buffer has no text.
    TEST_CHECK(!alia_text_buffer_has_text(buffer));
    alia_text_buffer_printf(kernel(&t), buffer, "%d items", 3);
    TEST_CHECK(alia_text_buffer_has_text(buffer));
    end_pass(&t);
    alia_text_input_signal const text = alia_text_buffer_signal(buffer);
    TEST_CHECK(text_is(text, "3 items"));
    uint32_t const written = buffer->revision;

    alia_substrate_clear_caches(alia_test_substrate_fixture_system(t.fixture));

    // Clearing caches drops the text, and dropping it counts as a change.
    TEST_CHECK(!alia_text_buffer_has_text(buffer));
    TEST_CHECK((buffer->revision >> 1) == (written >> 1) + 1);

    // The buffer has no text after the clear, so even a pass that isn't a
    // refresh pass writes it.
    begin_pass(&t, false);
    TEST_CHECK(alia_use_growable_text_buffer(kernel(&t)) == buffer);
    alia_text_buffer_printf(kernel(&t), buffer, "%d items", 3);
    end_pass(&t);
    TEST_CHECK(alia_text_buffer_has_text(buffer));
    alia_text_input_signal const rewritten = alia_text_buffer_signal(buffer);
    TEST_CHECK(text_is(rewritten, "3 items"));
    // The rewritten text has a different value ID from the original text,
    // even though its bytes are the same.
    TEST_CHECK(!alia_id_view_equal(text.value_id, rewritten.value_id));

    buffer_fixture_destroy(&t);
}

static void
test_large_fixed_buffers(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);

    // Buffers larger than the stack buffer are formatted in scratch memory.
    char long_text[201];
    memset(long_text, 'x', 200);
    long_text[200] = '\0';
    alia_text_input_signal first = run_long_pass(&t, long_text);
    TEST_CHECK(text_is(first, long_text));
    alia_text_input_signal same = run_long_pass(&t, long_text);
    TEST_CHECK(alia_id_view_equal(first.value_id, same.value_id));

    buffer_fixture_destroy(&t);
}

#if defined(NDEBUG)
// Truncation asserts in debug builds, so this only runs in release builds.
static void
test_truncation_keeps_revisions(void)
{
    buffer_fixture t;
    buffer_fixture_init(&t);
    alia_text_input_signal first = run_assign_pass(&t, "abcdefghij");
    TEST_CHECK(text_is(first, "abcdefg"));
    alia_text_input_signal same = run_assign_pass(&t, "abcdefghij");
    TEST_CHECK(alia_id_view_equal(first.value_id, same.value_id));
    buffer_fixture_destroy(&t);
}
#endif

void
text_buffer_tests(void)
{
    test_revisions_are_unique();
    test_formats_text();
    test_revision_changes_with_text();
    test_only_writes_on_refresh_passes();
    test_branches_share_a_buffer();
    test_assign();
    test_growable_buffers();
    test_revisions_count_changes();
    test_revisions_are_local_to_their_buffers();
    test_discovery_passes();
    test_growable_buffers_after_cache_clears();
    test_large_fixed_buffers();
#if defined(NDEBUG)
    test_truncation_keeps_revisions();
#endif
}
