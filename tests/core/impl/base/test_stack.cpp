#include <alia/impl/base/stack.hpp>

#include <alia/abi/base/memory.h>

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <new>

using namespace alia;

namespace {

struct small_entry
{
    int index;
};

struct alignas(64) aligned_entry
{
    int index;
    char padding[100];
};

struct big_entry
{
    int index;
    char padding[3000];
};

template<class Entry>
void
push(alia_kernel_context& ctx, Entry*& pushed, int index)
{
    pushed = &stack_push<Entry>(&ctx);
    pushed->index = index;
}

template<class Entry>
bool
pop_matches(alia_kernel_context& ctx, void* pushed, int index)
{
    Entry& entry = stack_pop<Entry>(&ctx);
    return &entry == pushed && entry.index == index;
}

// Push entries of three different types, nested `depth` deep, and check that
// each one is what's popped again.
bool
nest(alia_kernel_context& ctx, int index, int depth)
{
    if (index == depth)
        return true;
    small_entry* small;
    aligned_entry* aligned;
    big_entry* big;
    push(ctx, small, 3 * index);
    push(ctx, aligned, 3 * index + 1);
    push(ctx, big, 3 * index + 2);
    bool const aligned_right
        = reinterpret_cast<std::uintptr_t>(aligned) % 64 == 0;
    // Do it twice, so that most chunks are left and entered again.
    bool const inner = nest(ctx, index + 1, depth)
                    && (index % 4 != 0 || nest(ctx, index + 1, depth));
    return pop_matches<big_entry>(ctx, big, 3 * index + 2)
        && pop_matches<aligned_entry>(ctx, aligned, 3 * index + 1)
        && pop_matches<small_entry>(ctx, small, 3 * index) && inner
        && aligned_right;
}

} // namespace

TEST_CASE("stack entries across chunks")
{
    alia_memory_ops ops = alia_memory_ops_system();
    SUBCASE("growing in place")
    {
    }
    SUBCASE("adding chunks")
    {
        ops.vm = nullptr;
    }

    alia_struct_spec const spec = alia_memory_system_object_spec();
    void* const storage
        = ::operator new(spec.size, std::align_val_t(spec.align));
    alia_memory_system* const memory = alia_memory_system_init(storage, ops);
    alia_memory_pool_id const pool = alia_memory_register_pool(
        memory, "test", ALIA_MEMORY_POOL_STACK, ALIA_MEMORY_PASS_LOCAL);

    // The second time, everything fits in one chunk.
    for (int pass = 0; pass != 2; ++pass)
    {
        alia_stack stack = alia_memory_open_stack(memory, pool);
        alia_memory_chunk* const first = stack.chunk;
        alia_kernel_context ctx = {};
        ctx.stack = &stack;
        CHECK(nest(ctx, 0, 20));
        CHECK(stack.chunk == first);
        CHECK(alia_stack_position(&stack) == 0);
        CHECK(alia_stack_peak(&stack) > 20 * 3000);
        bool const has_chunks = first->next != nullptr;
        CHECK(has_chunks == (!ops.vm && pass == 0));
        alia_memory_commit_stack(memory, pool, &stack);
        alia_memory_consolidate(memory);
    }

    alia_memory_system_destroy(memory);
    ::operator delete(storage, std::align_val_t(spec.align));
}
