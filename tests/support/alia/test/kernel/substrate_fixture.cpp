#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/substrate.h>

#include <alia/abi/base/arena.h>
#include <alia/abi/ui/events.h>
#include <alia/impl/events.hpp>

#include <alia/kernel/substrate.h>
#include <alia/test/kernel/substrate_fixture.h>

#include <cstdlib>
#include <new>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace {

size_t const max_arena_capacity = 16384;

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

size_t
test_grow_fn(
    void* user, void* base, size_t existing_capacity, size_t bytes_requested)
{
    (void) user;
    (void) base;
    (void) bytes_requested;

    ALIA_ASSERT(existing_capacity * 2 <= max_arena_capacity);
    return existing_capacity * 2;
}

} // namespace

struct alia_test_substrate_fixture
{
    alia_instance_id_pool instance_ids{};
    alia_substrate_system system;
    alia_substrate_traversal traversal;
    uint32_t refresh_counter = 0;

    // scratch bump used by substrate discovery-mode allocations
    void* scratch_buffer = nullptr;
    alia_bump_allocator scratch = {};

    // minimal event state so discovery mode can mark refresh incomplete
    alia_event_traversal event_traversal = {};
    alia_event refresh_event = {};

    // kernel for the kernel-wide services that components use (e.g., minting
    // revisions) - Its own substrate system is unused.
    void* kernel_storage = nullptr;
    alia_kernel* kernel = nullptr;
};

extern "C" {

alia_test_substrate_fixture*
alia_test_substrate_fixture_create(alia_general_allocator allocator)
{
    // The fixture is constructed (rather than just allocated) so that its
    // default member initializers run.
    auto* fixture = new (std::nothrow) alia_test_substrate_fixture();
    if (!fixture)
        return nullptr;

    fixture->scratch_buffer
        = aligned_alloc_portable(ALIA_MAX_ALIGN, max_arena_capacity);
    if (!fixture->scratch_buffer)
    {
        delete fixture;
        return nullptr;
    }

    alia_bump_allocator_bind(
        &fixture->scratch,
        fixture->scratch_buffer,
        max_arena_capacity / 2u,
        alia_grow_callback{.user = nullptr, .grow = test_grow_fn});

    alia_struct_spec const kernel_spec = alia_kernel_object_spec();
    fixture->kernel_storage
        = aligned_alloc_portable(kernel_spec.align, kernel_spec.size);
    if (!fixture->kernel_storage)
    {
        aligned_free_portable(fixture->scratch_buffer);
        delete fixture;
        return nullptr;
    }
    fixture->kernel
        = alia_kernel_init(fixture->kernel_storage, alia_memory_ops_system());

    // substrate system + traversal setup
    alia_instance_id_pool_init(&fixture->instance_ids);
    alia::substrate_system_init(
        fixture->system, allocator, &fixture->instance_ids);
    alia::substrate_traversal_init(
        fixture->traversal,
        fixture->system,
        &fixture->scratch,
        fixture->refresh_counter,
        false);

    return fixture;
}

void
alia_test_substrate_fixture_destroy(alia_test_substrate_fixture* fixture)
{
    if (!fixture)
        return;

    // Clean up anything that the last traversal discovered, then the
    // substrate itself. (Tests may have already cleaned up the root block.)
    alia::substrate_traversal_finish(fixture->traversal);
    alia::substrate_system_destroy(fixture->system);

    if (fixture->scratch_buffer)
    {
        aligned_free_portable(fixture->scratch_buffer);
        fixture->scratch_buffer = nullptr;
    }

    alia_kernel_destroy(fixture->kernel);
    aligned_free_portable(fixture->kernel_storage);

    delete fixture;
}

alia_substrate_traversal*
alia_test_substrate_fixture_traversal(alia_test_substrate_fixture* fixture)
{
    return fixture ? &fixture->traversal : nullptr;
}

alia_substrate_system*
alia_test_substrate_fixture_system(alia_test_substrate_fixture* fixture)
{
    return fixture ? &fixture->system : nullptr;
}

alia_substrate_anchor*
alia_test_substrate_fixture_root_anchor(alia_test_substrate_fixture* fixture)
{
    return fixture ? &fixture->system.root_anchor : nullptr;
}

alia_instance_id_pool*
alia_test_substrate_fixture_instance_ids(alia_test_substrate_fixture* fixture)
{
    return fixture ? &fixture->instance_ids : nullptr;
}

void
alia_test_substrate_fixture_prepare_refresh_event(
    alia_test_substrate_fixture* fixture, alia_ui_context* ctx)
{
    if (!fixture || !ctx)
        return;

    fixture->refresh_event = alia_make_refresh_event(alia_refresh{false});
    fixture->event_traversal.event = &fixture->refresh_event;
    ctx->kernel.events = &fixture->event_traversal;
    ctx->kernel.refresh = true;
    ctx->kernel.object = fixture->kernel;
}

void
alia_test_substrate_fixture_reset_traversal(
    alia_test_substrate_fixture* fixture, bool allow_prediction_updates)
{
    if (!fixture)
        return;

    // Clean up anything that the last traversal discovered, then reset the
    // scratch arena and traversal state so that discovery allocations start
    // from a clean offset each time.
    alia::substrate_traversal_finish(fixture->traversal);
    alia_arena_reset(&fixture->scratch);
    alia::substrate_traversal_init(
        fixture->traversal,
        fixture->system,
        &fixture->scratch,
        fixture->refresh_counter,
        allow_prediction_updates);
}

void
alia_test_substrate_fixture_finish_traversal(
    alia_test_substrate_fixture* fixture)
{
    if (!fixture)
        return;

    alia::substrate_traversal_finish(fixture->traversal);
}

void
alia_test_substrate_fixture_cleanup_root_block(
    alia_test_substrate_fixture* fixture)
{
    if (!fixture)
        return;

    if (fixture->system.root_anchor.block)
        alia::substrate_system_reset(fixture->system);
}

void
alia_test_substrate_fixture_advance_refresh(
    alia_test_substrate_fixture* fixture)
{
    if (!fixture)
        return;

    ++fixture->refresh_counter;
}

uint32_t
alia_test_substrate_create_block_type(
    size_t size, size_t align, uint32_t identity_count)
{
    return alia::substrate_create_block_type(size, align, identity_count);
}

size_t
alia_test_substrate_block_type_size(uint32_t index)
{
    return alia::substrate_block_type(index)->size;
}

size_t
alia_test_substrate_block_type_align(uint32_t index)
{
    return alia::substrate_block_type(index)->align;
}

uint32_t
alia_test_substrate_block_type_identity_count(uint32_t index)
{
    return alia::substrate_block_type(index)->identity_count;
}

} // extern "C"
