#pragma once

// C++ substrate test fixture. Not part of the public alia API.

#include <alia/abi/base/arena.h>
#include <alia/abi/base/stack.h>
#include <alia/abi/kernel/effects.h>
#include <alia/impl/context.hpp>

#include <alia/test/kernel/substrate_fixture.h>

#include <doctest/doctest.h>

#include <cstdlib>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace alia { namespace test {

inline void*
aligned_alloc_portable(size_t align, size_t size)
{
#if defined(_MSC_VER)
    return _aligned_malloc(size, align);
#else
    size_t rounded = (size + align - 1u) / align * align;
    return aligned_alloc(align, rounded);
#endif
}

inline void
aligned_free_portable(void* p)
{
#if defined(_MSC_VER)
    _aligned_free(p);
#else
    free(p);
#endif
}

inline void*
test_block_alloc(void* user_data, size_t size, size_t alignment)
{
    (void) user_data;
    if (alignment <= sizeof(void*))
        return malloc(size);
    return aligned_alloc_portable(alignment, size);
}

inline void
test_block_free(void* user_data, void* ptr, size_t size, size_t alignment)
{
    (void) user_data;
    (void) size;
    if (alignment <= sizeof(void*))
        free(ptr);
    else
        aligned_free_portable(ptr);
}

// Make a slot for a new block type that has only a layout. (Its fields are
// recorded by the first traversal that initializes a block of it, and there
// can be at most `max_fields` of them.)
inline alia_substrate_block_type_slot
layout_slot(size_t size, size_t align, uint32_t max_fields = 256)
{
    return alia_substrate_block_type_slot{
        .type_bits
        = alia_test_substrate_create_block_type(size, align, max_fields)};
}

struct substrate_fixture
{
    alia_test_substrate_fixture* fixture = nullptr;
    alia_stack stack{};
    void* stack_buffer = nullptr;
    // scratch buffer
    void* scratch_buffer = nullptr;
    // UI context storage
    alia_ui_context storage{};
    // event and event traversal for input passes
    alia_event input_event{.category = ALIA_CATEGORY_INPUT};
    alia_event_traversal input_traversal{};
    // handle for `storage`
    ui_context ctx{&storage};

    substrate_fixture()
    {
        init();
    }

    ~substrate_fixture()
    {
        destroy();
    }

    substrate_fixture(substrate_fixture const&) = delete;
    substrate_fixture&
    operator=(substrate_fixture const&) = delete;

    // Begin a new traversal, for a refresh pass or (if `refresh` is false) an
    // input pass. The context follows.
    void
    reset_traversal(bool refresh = true)
    {
        alia_test_substrate_fixture_reset_traversal(fixture, refresh);
        alia_stack_reset(&stack);
        alia_arena_reset(&storage.kernel.scratch);
        storage.kernel.effects = {};
        alia_test_substrate_fixture_prepare_refresh_event(fixture, ctx);
        if (!refresh)
        {
            input_traversal.event = &input_event;
            storage.kernel.events = &input_traversal;
            storage.kernel.refresh = false;
        }
    }

    // Run posted effects and reset the scratch arena for the next posting
    // sequence.
    void
    run_effects()
    {
        alia_run_effects(alia_ctx_kernel(ctx));
        alia_arena_reset(&storage.kernel.scratch);
        storage.kernel.effects = {};
    }

    alia_substrate_mount_point*
    root_mount()
    {
        return alia_test_substrate_fixture_root_mount(fixture);
    }

    void
    cleanup_root_block()
    {
        alia_test_substrate_fixture_cleanup_root_block(fixture);
    }

 private:
    void
    init()
    {
        alia_general_allocator allocator
            = {.alloc = test_block_alloc,
               .free = test_block_free,
               .user_data = nullptr};
        fixture = alia_test_substrate_fixture_create(allocator);
        REQUIRE(fixture);

        stack_buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, 64u * 1024u);
        REQUIRE(stack_buffer);
        alia_stack_bind(
            &stack,
            stack_buffer,
            64u * 1024u,
            alia_stack_grow_callback_none());

        scratch_buffer = aligned_alloc_portable(ALIA_MAX_ALIGN, 64u * 1024u);
        REQUIRE(scratch_buffer);
        storage = {};
        storage.kernel.substrate
            = alia_test_substrate_fixture_traversal(fixture);
        storage.kernel.stack = &stack;
        alia_bump_allocator_bind(
            &storage.kernel.scratch,
            scratch_buffer,
            64u * 1024u,
            alia_grow_callback_none());
        ctx = ui_context{&storage};
        alia_test_substrate_fixture_prepare_refresh_event(fixture, ctx);
    }

    void
    destroy()
    {
        if (scratch_buffer)
            aligned_free_portable(scratch_buffer);
        scratch_buffer = nullptr;

        if (stack_buffer)
            aligned_free_portable(stack_buffer);
        stack_buffer = nullptr;

        if (fixture)
            alia_test_substrate_fixture_destroy(fixture);
        fixture = nullptr;
    }
};

}} // namespace alia::test
