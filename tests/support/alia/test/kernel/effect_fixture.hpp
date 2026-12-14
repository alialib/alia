#pragma once

// C++ effect-log test fixture. Not part of the public alia API.

#include <alia/abi/base/arena.h>
#include <alia/abi/kernel/effects.h>
#include <alia/impl/context.hpp>

#include <doctest/doctest.h>

#include <cstdlib>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace alia { namespace test {

inline void*
effect_aligned_alloc(size_t align, size_t size)
{
#if defined(_MSC_VER)
    return _aligned_malloc(size, align);
#else
    size_t rounded = (size + align - 1u) / align * align;
    return aligned_alloc(align, rounded);
#endif
}

inline void
effect_aligned_free(void* p)
{
#if defined(_MSC_VER)
    _aligned_free(p);
#else
    free(p);
#endif
}

// `effect_fixture` provides a scratch arena and effect log wired into a
// `kernel_context` for tests.
struct effect_fixture
{
    // scratch buffer
    void* buffer = nullptr;
    // kernel context storage
    alia_kernel_context storage{};
    // handle for `storage`
    kernel_context ctx{&storage};

    effect_fixture()
    {
        buffer = effect_aligned_alloc(ALIA_MAX_ALIGN, 64u * 1024u);
        REQUIRE(buffer);
        alia_bump_allocator_bind(
            &storage.scratch, buffer, 64u * 1024u, alia_grow_callback_none());
    }

    ~effect_fixture()
    {
        if (buffer)
            effect_aligned_free(buffer);
        buffer = nullptr;
    }

    effect_fixture(effect_fixture const&) = delete;
    effect_fixture&
    operator=(effect_fixture const&) = delete;

    // Run posted effects and reset the scratch arena for the next posting
    // sequence.
    void
    run()
    {
        alia_run_effects(ctx);
        alia_arena_reset(&storage.scratch);
        storage.effects = {};
    }
};

}} // namespace alia::test
