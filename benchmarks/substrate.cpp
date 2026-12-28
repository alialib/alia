// Benchmarks of the substrate
//
// These measure the substrate through its C ABI, the way component code uses
// it, without the rest of the UI system. Each scenario builds a fixed shape of
// blocks and fields, and each timed iteration is one complete refresh pass
// over it. Times are reported per field use (`alia_substrate_use` and the
// calls built on it), with the cost of beginning and ending blocks spread
// across the uses.
//
// The scenarios:
//
// - `tree/uniform` - the steady state of a tree of about a thousand blocks,
//   with a mix of plain fields, fields with cleanup functions, instance IDs
//   and mount points - This is the main number.
// - `tree/varied` - the same tree, but each plain field position has its own
//   field type (with the same layout), so a pass touches hundreds of field
//   type statics instead of a handful - Comparing it with `tree/uniform` shows
//   what reading field types costs.
// - `flat` - one block of plain fields, for the raw cost of a use
// - `keyed/stable` and `keyed/shuffled` - a key scope of a thousand keyed
//   blocks, visited in the same order on every pass (so prediction hits) or
//   in a different order on every pass (so it misses)
// - `tree/init_destroy` - creating the whole tree and destroying it again
// - `tree/discovery` - discovering the whole tree
//
// Each scenario runs on its own substrate system, since the root block's type
// is discovered from what the scenario does.
//
// Where the benchmark's code and data land in memory changes its speed by
// several percent, so `scripts/compare_benchmarks.py` runs builds with
// different code layouts (see `alia_substrate_benchmark_placements` in
// CMakeLists.txt) and with different data layouts. For the latter, it sets
// `ALIA_BENCHMARK_LAYOUT_SEED` to a positive number, which gives every
// allocation that the harness makes a random amount of space before it and
// runs the benchmarks with a random amount of the machine stack already in
// use. Without it, the layout is left alone.

#define ANKERL_NANOBENCH_IMPLEMENT
#include "bench_common.hpp"

#include <alia/abi/base/arena.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/base/stack.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/events.h>
#include <alia/impl/events.hpp>

#include <alia/kernel/substrate.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <vector>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace {

// MEMORY

void*
aligned_alloc_portable(size_t align, size_t size)
{
#if defined(_MSC_VER)
    return _aligned_malloc(size, align);
#else
    size_t const rounded = (size + align - 1u) / align * align;
    return std::aligned_alloc(align, rounded);
#endif
}

void
aligned_free_portable(void* p)
{
#if defined(_MSC_VER)
    _aligned_free(p);
#else
    std::free(p);
#endif
}

// seed for the random data layout (from `ALIA_BENCHMARK_LAYOUT_SEED`) - Zero
// leaves the layout alone.
uint32_t layout_seed = 0;

// generator for the random data layout
std::minstd_rand layout_random;

// Allocate `size` bytes aligned to `align`. With a layout seed, put a random
// number of aligned slots (from one to `slots`) before them, and store the
// address of the underlying allocation just before the result.
void*
layout_alloc(size_t align, size_t size, size_t slots)
{
    if (layout_seed == 0)
        return aligned_alloc_portable(align, size);
    align = (std::max) (align, sizeof(void*));
    size_t const offset = align * (1 + layout_random() % slots);
    char* const base
        = static_cast<char*>(aligned_alloc_portable(align, size + offset));
    if (!base)
        return nullptr;
    char* const result = base + offset;
    std::memcpy(result - sizeof(void*), &base, sizeof(void*));
    return result;
}

// Free memory from `layout_alloc`.
void
layout_free(void* ptr)
{
    if (layout_seed == 0 || !ptr)
    {
        aligned_free_portable(ptr);
        return;
    }
    void* base;
    std::memcpy(&base, static_cast<char*>(ptr) - sizeof(void*), sizeof(void*));
    aligned_free_portable(base);
}

// number of allocations that the substrate has made through `block_alloc`
uint64_t substrate_allocations = 0;

// Allocate memory for the substrate (which the system heap provides). Each
// allocation is moved by up to four slots, which keeps the blocks about as
// close together as they'd otherwise be.
void*
block_alloc(void* user_data, size_t size, size_t alignment)
{
    (void) user_data;
    ++substrate_allocations;
    return layout_alloc(
        (std::max) (alignment, size_t(ALIA_MIN_ALIGN)), size, 4);
}

void
block_free(void* user_data, void* ptr, size_t size, size_t alignment)
{
    (void) user_data;
    (void) size;
    (void) alignment;
    layout_free(ptr);
}

// Allocate one of the harness's own buffers, which can be moved by up to
// 4 KiB.
void*
buffer_alloc(size_t align, size_t size)
{
    return layout_alloc(
        align, size, (std::max) (size_t(4096) / align, size_t(1)));
}

// Exit because the harness couldn't be set up.
[[noreturn]] void
fail(char const* message)
{
    std::fprintf(stderr, "substrate benchmark: %s\n", message);
    std::exit(1);
}

// HARNESS

// capacity of the scratch arena that discovery uses - This has to hold a
// record of every field of every block that a pass discovers.
size_t const scratch_capacity = size_t(64) << 20;

// capacity of the pass's stack, which holds one block traversal state for
// each level of nesting
size_t const stack_capacity = size_t(1) << 20;

// capacity of the context's own scratch arena
size_t const context_scratch_capacity = size_t(1) << 20;

// `substrate_harness` owns a substrate system and runs refresh passes over
// it, the way the UI system's dispatcher does, but without anything else.
struct substrate_harness
{
    void* kernel_storage = nullptr;
    alia_kernel* kernel = nullptr;
    alia_instance_id_pool instance_ids{};
    alia_substrate_system system{};
    alia_substrate_traversal traversal{};

    void* scratch_buffer = nullptr;
    alia_bump_allocator scratch{};
    void* stack_buffer = nullptr;
    alia_stack stack{};
    void* context_scratch_buffer = nullptr;

    alia_event refresh_event{};
    alia_event_traversal events{};
    alia_kernel_context ctx{};

    // refresh counter - Every pass is a complete refresh, so it advances
    // once per pass.
    uint32_t refresh_counter = 0;

    substrate_harness()
    {
        alia_struct_spec const kernel_spec = alia_kernel_object_spec();
        kernel_storage = buffer_alloc(kernel_spec.align, kernel_spec.size);
        scratch_buffer = buffer_alloc(ALIA_MAX_ALIGN, scratch_capacity);
        stack_buffer = buffer_alloc(ALIA_MAX_ALIGN, stack_capacity);
        context_scratch_buffer
            = buffer_alloc(ALIA_MAX_ALIGN, context_scratch_capacity);
        if (!kernel_storage || !scratch_buffer || !stack_buffer
            || !context_scratch_buffer)
        {
            fail("out of memory");
        }

        kernel = alia_kernel_init(kernel_storage, alia_memory_ops_system());
        alia_instance_id_pool_init(&instance_ids);
        alia::substrate_system_init(
            system,
            alia_general_allocator{
                .alloc = block_alloc,
                .free = block_free,
                .user_data = nullptr},
            &instance_ids);

        alia_bump_allocator_bind(
            &scratch,
            scratch_buffer,
            scratch_capacity,
            alia_grow_callback_none());
        alia_stack_bind(
            &stack,
            stack_buffer,
            stack_capacity,
            alia_stack_grow_callback_none());
    }

    ~substrate_harness()
    {
        alia::substrate_system_destroy(system);
        alia_kernel_destroy(kernel);
        layout_free(context_scratch_buffer);
        layout_free(stack_buffer);
        layout_free(scratch_buffer);
        layout_free(kernel_storage);
    }

    substrate_harness(substrate_harness const&) = delete;
    substrate_harness&
    operator=(substrate_harness const&) = delete;

    // Run one refresh pass, calling `content` inside the root block, and
    // sweep the keys afterward if the pass was complete (as the UI system
    // does). Return whether it was complete (i.e., it didn't discover
    // anything).
    template<class Content>
    bool
    run_pass(Content&& content)
    {
        alia_arena_reset(&scratch);
        alia_stack_reset(&stack);
        alia::substrate_traversal_init(traversal, system, &scratch, true);

        refresh_event = alia_make_refresh_event(alia_refresh{false});
        events = alia_event_traversal{};
        events.event = &refresh_event;

        ctx = alia_kernel_context{};
        ctx.object = kernel;
        ctx.substrate = &traversal;
        ctx.events = &events;
        ctx.refresh = true;
        ctx.stack = &stack;
        alia_bump_allocator_bind(
            &ctx.scratch,
            context_scratch_buffer,
            context_scratch_capacity,
            alia_grow_callback_none());

        alia_substrate_begin_block(
            &ctx, &system.root_mount, &system.root_slot, ALIA_SITE("root"));
        content(&ctx);
        alia_substrate_end_block(&ctx);

        alia::substrate_traversal_finish(traversal);
        bool const complete
            = !alia::as_refresh_event(refresh_event).incomplete;
        if (complete)
            alia_substrate_sweep_system(&system);
        return complete;
    }

    // Run passes until one is complete, so that every block type is known
    // and every block exists.
    template<class Content>
    void
    settle(Content&& content)
    {
        for (int i = 0; i != 16; ++i)
        {
            if (run_pass(content))
                return;
        }
        fail("the scenario's passes never completed");
    }
};

// SUBSTRATE SIZE

// size of a substrate, as the walk reports it
struct substrate_size
{
    // number of blocks
    size_t blocks = 0;
    // total size of the blocks in bytes, including their headers
    size_t bytes = 0;
};

// Add `block` and the blocks nested in it to `size`.
void
measure_block(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    substrate_size& size)
{
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, block, &info);
    ++size.blocks;
    size.bytes += info.size;
    for (uint32_t i = 0; i != info.field_count; ++i)
    {
        alia_substrate_field_info field;
        alia_substrate_get_field_info(system, block, i, &field);
        uint32_t first = 0;
        while (first < field.child_count)
        {
            alia_substrate_child_info children[64];
            uint32_t const count = alia_substrate_list_children(
                system, block, i, first, children, 64);
            if (count == 0)
                break;
            for (uint32_t j = 0; j != count; ++j)
            {
                if (children[j].block)
                    measure_block(system, children[j].block, size);
            }
            first += count;
        }
    }
}

substrate_size
measure_substrate(alia_substrate_system const* system)
{
    substrate_size size;
    if (alia_substrate_block const* root = alia_substrate_root_block(system))
        measure_block(system, root, size);
    return size;
}

// FIELDS

// a 16-byte plain value
struct vec4
{
    float x, y, z, w;
};

// an object with a cleanup function
struct object
{
    uint64_t value;
    uint64_t cache;
};

// Clean up an object, dropping its cache on the notices that it opts into.
bool
object_cleanup(
    alia_substrate_system* system,
    void* field,
    alia_substrate_field_flags_t bits)
{
    (void) system;
    auto* o = static_cast<object*>(field);
    if (!(bits & ALIA_SUBSTRATE_LIFETIME_BITS))
        o->cache = 0;
    return false;
}

// The plain fields have the block lifetime, so that testing whether they're
// new is a real test (as it is for most fields), rather than one that folds
// away.
constexpr alia_substrate_field_flags_t plain_flags
    = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_STATE;
alia_substrate_field_type const int_type
    = ALIA_FIELD_TYPE(int, nullptr, "int", plain_flags);
alia_substrate_field_type const float_type
    = ALIA_FIELD_TYPE(float, nullptr, "float", plain_flags);
alia_substrate_field_type const double_type
    = ALIA_FIELD_TYPE(double, nullptr, "double", plain_flags);
alia_substrate_field_type const vec4_type
    = ALIA_FIELD_TYPE(vec4, nullptr, "vec4", plain_flags);
alia_substrate_field_type const object_type
    = {.alignment = alignof(object),
       .size = sizeof(object),
       .cleanup = object_cleanup,
       .name = "object",
       .describe = nullptr,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_CACHE_CLEARED
              | ALIA_SUBSTRATE_DEACTIVATED | ALIA_SUBSTRATE_ROLE_STATE};

// number of plain fields in each item of the tree
constexpr int plain_fields_per_item = 5;

// number of objects (fields with cleanup functions) in each item of the tree
constexpr int objects_per_item = 3;

// type of each plain field position in an item of the tree
alia_substrate_field_type const* const plain_types[plain_fields_per_item] = {
    &int_type,
    &float_type,
    &vec4_type,
    &int_type,
    &double_type,
};

// a field type on a cache line (or two) of its own, as separately defined
// statics tend to be
struct alignas(128) padded_field_type
{
    alia_substrate_field_type type;
};

// counter of field uses - Each helper below counts its uses, so that times
// can be reported per use. The count costs the same in every build that's
// compared, so it doesn't affect comparisons.
struct use_counter
{
    size_t uses = 0;
};

// Use a field of type `type` (which fixes its size), and initialize it if
// it's new.
inline void*
use_bytes(
    alia_kernel_context* ctx,
    use_counter& counter,
    alia_substrate_field_type const* type)
{
    ++counter.uses;
    alia_substrate_field_use const r
        = alia_substrate_use_inline(ctx, type, ALIA_SITE("plain"));
    if (alia_substrate_field_is_new(r))
        std::memset(r.ptr, 0, type->size);
    return r.ptr;
}

inline object*
use_object(alia_kernel_context* ctx, use_counter& counter)
{
    ++counter.uses;
    alia_substrate_field_use const r
        = alia_substrate_use_inline(ctx, &object_type, ALIA_SITE("object"));
    auto* o = static_cast<object*>(r.ptr);
    if (alia_substrate_field_is_new(r))
        *o = object{0, 0};
    return o;
}

inline alia_instance_id
use_id(alia_kernel_context* ctx, use_counter& counter)
{
    ++counter.uses;
    return alia_substrate_use_id_inline(ctx, ALIA_SITE("id"));
}

inline alia_substrate_mount_point*
use_mount_point(alia_kernel_context* ctx, use_counter& counter)
{
    ++counter.uses;
    return alia_substrate_use_mount_point(ctx, ALIA_SITE("mount point"));
}

// SCENARIOS

// `tree_scenario` is a tree of sections, each holding a fixed number of
// items, inside one block of its own (so that the whole tree can be
// destroyed by resetting one mount point):
//
//   tree block: a mount point for each section
//     section block: an instance ID, an int and a mount point for each item
//       item block: an instance ID, plain fields and objects
//
// The sections share a site, but each section's items have a site of their
// own, so a pass reaches a block type for each section. In the varied form,
// each of those sites gives each plain field position its own field type.
struct tree_scenario
{
    static constexpr int section_count = 64;
    static constexpr int items_per_section = 16;

    bool varied = false;

    alia_substrate_block_type_slot tree_slot{};
    alia_substrate_block_type_slot section_slot{};
    alia_substrate_block_type_slot item_slots[section_count]{};

    // field types of the varied form, for each section and plain field
    // position
    std::unique_ptr<padded_field_type[]> varied_types;

    // mount point of the tree block (in the root block)
    alia_substrate_mount_point* tree_mount = nullptr;

    use_counter counter;

    // sink for values read from fields, so that the reads aren't optimized
    // away
    uint64_t sink = 0;

    explicit tree_scenario(bool varied) : varied(varied)
    {
        if (varied)
        {
            varied_types.reset(
                new padded_field_type[section_count * plain_fields_per_item]);
            for (int s = 0; s != section_count; ++s)
            {
                for (int k = 0; k != plain_fields_per_item; ++k)
                {
                    varied_types[s * plain_fields_per_item + k].type
                        = *plain_types[k];
                }
            }
        }
    }

    alia_substrate_field_type const*
    plain_type(int section, int position) const
    {
        return varied
                 ? &varied_types[section * plain_fields_per_item + position]
                        .type
                 : plain_types[position];
    }

    // Forget every block type, so that the next pass discovers them all.
    void
    forget_types()
    {
        tree_slot.type_bits = 0;
        section_slot.type_bits = 0;
        for (auto& slot : item_slots)
            slot.type_bits = 0;
    }

    void
    item(alia_kernel_context* ctx, int section)
    {
        sink += use_id(ctx, counter).value;
        for (int k = 0; k != plain_fields_per_item; ++k)
        {
            auto* p = static_cast<uint8_t*>(
                use_bytes(ctx, counter, plain_type(section, k)));
            sink += p[0];
        }
        for (int k = 0; k != objects_per_item; ++k)
            sink += use_object(ctx, counter)->value;
    }

    void
    section(alia_kernel_context* ctx, int s)
    {
        sink += use_id(ctx, counter).value;
        sink += *static_cast<int*>(use_bytes(ctx, counter, &int_type));
        for (int i = 0; i != items_per_section; ++i)
        {
            alia_substrate_mount_point* mount = use_mount_point(ctx, counter);
            alia_substrate_begin_block(
                ctx, mount, &item_slots[s], ALIA_SITE("item"));
            item(ctx, s);
            alia_substrate_end_block(ctx);
        }
    }

    void
    operator()(alia_kernel_context* ctx)
    {
        tree_mount = use_mount_point(ctx, counter);
        alia_substrate_begin_block(
            ctx, tree_mount, &tree_slot, ALIA_SITE("tree"));
        for (int s = 0; s != section_count; ++s)
        {
            alia_substrate_mount_point* mount = use_mount_point(ctx, counter);
            alia_substrate_begin_block(
                ctx, mount, &section_slot, ALIA_SITE("section"));
            section(ctx, s);
            alia_substrate_end_block(ctx);
        }
        alia_substrate_end_block(ctx);
    }
};

// `flat_scenario` is one block of plain fields.
struct flat_scenario
{
    static constexpr int field_count = 1024;

    alia_substrate_block_type_slot slot{};
    use_counter counter;
    uint64_t sink = 0;

    void
    operator()(alia_kernel_context* ctx)
    {
        alia_substrate_mount_point* mount = use_mount_point(ctx, counter);
        alia_substrate_begin_block(ctx, mount, &slot, ALIA_SITE("flat"));
        for (int i = 0; i != field_count; ++i)
        {
            sink += *static_cast<int*>(use_bytes(ctx, counter, &int_type));
        }
        alia_substrate_end_block(ctx);
    }
};

// `keyed_scenario` is a key scope (with a table of its own) that visits a
// keyed block for each of its keys, in the order that `order` gives. Each
// keyed block holds an instance ID, an int and an object.
struct keyed_scenario
{
    static constexpr int key_count = 1024;

    // orders in which to visit the keys - Each pass uses the next one.
    std::vector<std::vector<uint64_t>> orders;
    size_t next_order = 0;

    alia_substrate_block_type_slot slot{};
    use_counter counter;
    uint64_t sink = 0;

    // Make a scenario that visits its keys in the same order on every pass
    // (if `shuffled` is false) or in one of several random orders.
    explicit keyed_scenario(bool shuffled)
    {
        std::vector<uint64_t> order(key_count);
        for (int i = 0; i != key_count; ++i)
            order[i] = uint64_t(i);
        if (!shuffled)
        {
            orders.push_back(order);
            return;
        }
        std::mt19937_64 rng(1);
        for (int i = 0; i != 8; ++i)
        {
            std::shuffle(order.begin(), order.end(), rng);
            orders.push_back(order);
        }
    }

    void
    operator()(alia_kernel_context* ctx)
    {
        std::vector<uint64_t> const& order = orders[next_order];
        next_order = (next_order + 1) % orders.size();

        ++counter.uses;
        alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
            ctx,
            ALIA_INSTANCE_ID_NONE,
            ALIA_SUBSTRATE_RETAIN_NONE,
            ALIA_SITE("scope"));
        for (uint64_t key : order)
        {
            alia_substrate_begin_keyed_block(
                ctx, scope, alia_id_make_u64(key), &slot, ALIA_SITE("keyed"));
            sink += use_id(ctx, counter).value;
            sink += *static_cast<int*>(use_bytes(ctx, counter, &int_type));
            sink += use_object(ctx, counter)->value;
            alia_substrate_end_keyed_block(ctx);
        }
        alia_substrate_end_key_scope(ctx, scope);
    }
};

// ways of writing the conditionals of a `branch_scenario`
enum class branch_style
{
    // a mount point for each branch, deactivating the branches that aren't
    // taken (as `ALIA_IF` used to)
    mount_points,
    // a substrate conditional, retaining the branches that aren't taken (as
    // `ALIA_IF` does now)
    conditional,
    // a substrate switch, keyed by the branch's index (as `ALIA_SWITCH` is
    // keyed by its case values)
    switch_case,
    // a key scope that visits the branch's index as its only key, retaining
    // the blocks of the keys that it stops visiting
    key_scope,
    // the same, but destroying the blocks of the keys that it stops visiting,
    // so that a change creates one keyed block and destroys another
    key_scope_churn
};

// `branch_scenario` is a block of conditionals. Each one has
// `branch_count` branches, whose blocks hold an int, and it takes one of
// them, or none if it's a lone `if`. The conditionals are written in one of
// the styles above. Each conditional's choice either stays the same or
// changes on every pass. The use counter counts conditionals, so times are
// per conditional.
struct branch_scenario
{
    static constexpr int conditional_count = 1024;
    static constexpr int max_branches = 3;

    int branch_count;
    branch_style style;
    bool flip;

    alia_substrate_block_type_slot block_slot{};
    alia_substrate_block_type_slot branch_slots[max_branches]{};

    // number of passes so far, which changes the choices when `flip` is set
    int pass = 0;

    use_counter counter;
    uint64_t sink = 0;

    branch_scenario(int branch_count, branch_style style, bool flip)
        : branch_count(branch_count), style(style), flip(flip)
    {
    }

    // Get the branch that conditional `i` takes, or -1 if it takes none.
    int
    taken(int i) const
    {
        // A lone `if` takes its branch half of the time.
        int const choices = branch_count == 1 ? 2 : branch_count;
        int const choice = (i + (flip ? pass : 0)) % choices;
        return choice < branch_count ? choice : -1;
    }

    void
    branch_content(alia_kernel_context* ctx)
    {
        alia_substrate_field_use const r
            = alia_substrate_use_inline(ctx, &int_type, ALIA_SITE("value"));
        if (alia_substrate_field_is_new(r))
            *static_cast<int*>(r.ptr) = 0;
        sink += *static_cast<int*>(r.ptr);
    }

    void
    with_mount_points(alia_kernel_context* ctx, int i)
    {
        int const t = taken(i);
        for (int b = 0; b != branch_count; ++b)
        {
            alia_substrate_mount_point* mount
                = alia_substrate_use_mount_point(ctx, ALIA_SITE("branch"));
            if (b == t)
            {
                alia_substrate_begin_block(
                    ctx, mount, &branch_slots[b], ALIA_SITE("branch"));
                branch_content(ctx);
                alia_substrate_end_block(ctx);
            }
            else
            {
                alia_substrate_deactivate_mount_point(
                    alia_ctx_substrate_system(ctx), mount);
            }
        }
    }

    void
    with_conditional(alia_kernel_context* ctx, int i)
    {
        int const t = taken(i);
        alia_substrate_conditional cond;
        alia_substrate_begin_conditional_inline(
            ctx, &cond, ALIA_SUBSTRATE_RETAIN_ALL, ALIA_SITE("conditional"));
        if (t >= 0)
        {
            alia_substrate_take_branch(
                ctx,
                &cond,
                uint16_t(t),
                &branch_slots[t],
                ALIA_SITE("branch"));
            branch_content(ctx);
        }
        alia_substrate_end_conditional_inline(ctx, &cond);
    }

    void
    with_switch(alia_kernel_context* ctx, int i)
    {
        int const t = taken(i);
        alia_substrate_switch sw;
        alia_substrate_begin_switch_inline(
            ctx, &sw, ALIA_SUBSTRATE_RETAIN_ALL, ALIA_SITE("switch"));
        if (t >= 0)
        {
            alia_substrate_enter_case(
                ctx,
                &sw,
                alia_id_make_i64(t),
                &branch_slots[t],
                ALIA_SITE("case"));
            branch_content(ctx);
        }
        alia_substrate_end_switch_inline(ctx, &sw);
    }

    void
    with_key_scope(
        alia_kernel_context* ctx,
        int i,
        alia_substrate_retention_policy policy)
    {
        int const t = taken(i);
        alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
            ctx, ALIA_INSTANCE_ID_NONE, policy, ALIA_SITE("scope"));
        if (t >= 0)
        {
            alia_substrate_begin_keyed_block(
                ctx,
                scope,
                alia_id_make_i64(t),
                &branch_slots[t],
                ALIA_SITE("keyed"));
            branch_content(ctx);
            alia_substrate_end_keyed_block(ctx);
        }
        alia_substrate_end_key_scope(ctx, scope);
    }

    void
    operator()(alia_kernel_context* ctx)
    {
        ++pass;
        alia_substrate_mount_point* mount
            = alia_substrate_use_mount_point(ctx, ALIA_SITE("conditionals"));
        alia_substrate_begin_block(
            ctx, mount, &block_slot, ALIA_SITE("conditionals"));
        for (int i = 0; i != conditional_count; ++i)
        {
            ++counter.uses;
            switch (style)
            {
                case branch_style::mount_points:
                    with_mount_points(ctx, i);
                    break;
                case branch_style::conditional:
                    with_conditional(ctx, i);
                    break;
                case branch_style::switch_case:
                    with_switch(ctx, i);
                    break;
                case branch_style::key_scope:
                    with_key_scope(ctx, i, ALIA_SUBSTRATE_RETAIN_ALL);
                    break;
                case branch_style::key_scope_churn:
                    with_key_scope(ctx, i, ALIA_SUBSTRATE_RETAIN_NONE);
                    break;
            }
        }
        alia_substrate_end_block(ctx);
    }
};

// RUNNING

// Count the uses in one pass of `scenario`, which must already be settled.
template<class Scenario>
size_t
count_uses(substrate_harness& harness, Scenario& scenario)
{
    scenario.counter.uses = 0;
    harness.run_pass(scenario);
    return scenario.counter.uses;
}

// lines that describe the shape of each scenario, which are printed after
// the timings (so that they don't break up nanobench's table)
std::vector<std::string> shape_reports;

// Record the size of a scenario's substrate, how many uses a pass makes and
// how many allocations a pass makes per use.
void
report_shape(
    char const* name,
    substrate_harness const& harness,
    size_t uses_per_pass,
    double allocations_per_use = 0)
{
    substrate_size const size = measure_substrate(&harness.system);
    char line[160];
    std::snprintf(
        line,
        sizeof(line),
        "%-24s %8zu uses/pass %6zu blocks %9zu block bytes "
        "%6.2f allocs/use",
        name,
        uses_per_pass,
        size.blocks,
        size.bytes,
        allocations_per_use);
    shape_reports.push_back(line);
}

// Benchmark the steady state of `scenario`.
template<class Scenario>
void
bench_steady_state(
    ankerl::nanobench::Bench& bench, char const* name, Scenario& scenario)
{
    substrate_harness harness;
    harness.settle(scenario);
    // A few more passes let a scenario that changes on every pass reach its
    // steady state (e.g., by creating every branch of a chain) and let
    // anything that grows on the first of them (e.g., the sweep list) grow
    // before allocations are counted.
    for (int i = 0; i != 4; ++i)
        harness.run_pass(scenario);
    uint64_t const allocations = substrate_allocations;
    size_t const uses = count_uses(harness, scenario);
    report_shape(
        name,
        harness,
        uses,
        double(substrate_allocations - allocations) / double(uses));
    bench.batch(uses).unit("use").run(name, [&] {
        harness.run_pass(scenario);
        ankerl::nanobench::doNotOptimizeAway(scenario.sink);
    });
}

// Benchmark allocating and freeing a block of `size` bytes through the
// substrate's allocator, which is what each allocation in a scenario costs
// when the heap can reuse the memory it just freed.
void
bench_allocation(
    ankerl::nanobench::Bench& bench, char const* name, size_t size)
{
    bench.batch(1).unit("alloc").run(name, [&] {
        void* const p = block_alloc(nullptr, size, ALIA_MIN_ALIGN);
        ankerl::nanobench::doNotOptimizeAway(p);
        block_free(nullptr, p, size, ALIA_MIN_ALIGN);
    });
}

// Benchmark creating the whole tree in one pass and destroying it again.
void
bench_init_destroy(ankerl::nanobench::Bench& bench)
{
    char const* const name = "tree/init_destroy";
    tree_scenario scenario(false);
    substrate_harness harness;
    harness.settle(scenario);
    size_t const uses = count_uses(harness, scenario);
    report_shape(name, harness, uses);
    // The first passes are slower while the allocator settles, and runs are
    // short enough that they would count, so they're run as warmup. (The
    // setting is restored afterward, for any benchmarks that follow.)
    uint64_t const warmup = bench.warmup();
    if (!benchmark_smoke_mode())
        bench.warmup(200);
    bench.batch(uses).unit("use").run(name, [&] {
        alia_substrate_reset_mount_point(&harness.system, scenario.tree_mount);
        harness.run_pass(scenario);
        ankerl::nanobench::doNotOptimizeAway(scenario.sink);
    });
    bench.warmup(warmup);
}

// Benchmark discovering the whole tree. Every pass registers new block types
// in the process-wide table, which only grows, so this runs a fixed number of
// iterations.
void
bench_discovery(ankerl::nanobench::Bench& bench)
{
    char const* const name = "tree/discovery";
    tree_scenario scenario(false);
    substrate_harness harness;
    harness.settle(scenario);
    size_t const uses = count_uses(harness, scenario);
    // Clear out the tree, so that discovery passes don't also traverse the
    // blocks that exist.
    alia_substrate_reset_mount_point(&harness.system, scenario.tree_mount);
    char line[160];
    std::snprintf(line, sizeof(line), "%-20s %8zu uses/pass", name, uses);
    shape_reports.push_back(line);

    // The iteration settings are restored afterward, for any benchmarks that
    // follow.
    size_t const epochs = bench.epochs();
    uint64_t const epoch_iterations = bench.epochIterations();
    uint64_t const warmup = bench.warmup();
    if (!benchmark_smoke_mode())
        bench.epochs(10).epochIterations(20).warmup(2);
    bench.batch(uses).unit("use").run(name, [&] {
        scenario.forget_types();
        harness.run_pass(scenario);
        ankerl::nanobench::doNotOptimizeAway(scenario.sink);
    });
    bench.epochs(epochs).epochIterations(epoch_iterations).warmup(warmup);
}

// a scenario made of conditionals (see `branch_scenario`)
struct branch_case
{
    char const* name;
    int branch_count;
    branch_style style;
    bool flip;
};

// lone `if`s and three-branch chains, written in each style, keeping or
// changing their choices
constexpr branch_case branch_cases[] = {
    {"if/mount_points", 1, branch_style::mount_points, false},
    {"if/conditional", 1, branch_style::conditional, false},
    {"if/mount_points/flip", 1, branch_style::mount_points, true},
    {"if/conditional/flip", 1, branch_style::conditional, true},
    {"chain/mount_points", 3, branch_style::mount_points, false},
    {"chain/conditional", 3, branch_style::conditional, false},
    {"chain/mount_points/flip", 3, branch_style::mount_points, true},
    {"chain/conditional/flip", 3, branch_style::conditional, true},
    {"chain/switch", 3, branch_style::switch_case, false},
    {"chain/switch/flip", 3, branch_style::switch_case, true},
    {"chain/key-scope", 3, branch_style::key_scope, false},
    {"chain/key-scope/flip", 3, branch_style::key_scope, true},
    {"chain/key-scope/churn", 3, branch_style::key_scope_churn, true},
};

// Run the passes of the branch scenario named `name` for `seconds`, without
// measuring them, so that a profiler can sample them. Return whether there's
// such a scenario.
bool
run_for_profiling(char const* name, double seconds)
{
    for (branch_case const& c : branch_cases)
    {
        if (std::strcmp(c.name, name) != 0)
            continue;
        branch_scenario scenario(c.branch_count, c.style, c.flip);
        substrate_harness harness;
        harness.settle(scenario);
        auto const start = std::chrono::steady_clock::now();
        uint64_t passes = 0;
        while (std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - start)
                   .count()
               < seconds)
        {
            for (int i = 0; i != 100; ++i)
                harness.run_pass(scenario);
            passes += 100;
        }
        std::printf("%s: %llu passes\n", name, (unsigned long long) passes);
        return true;
    }
    std::fprintf(stderr, "no branch scenario named %s\n", name);
    return false;
}

// Run all of the benchmarks and report their results.
ALIA_NEVER_INLINE int
run_benchmarks(int argc, char** argv)
{
    // `ALIA_BENCHMARK_PROFILE` names a scenario to run for profiling instead
    // (for `ALIA_BENCHMARK_PROFILE_SECONDS`, or 10 seconds).
    if (char const* const name = std::getenv("ALIA_BENCHMARK_PROFILE"))
    {
        char const* const seconds
            = std::getenv("ALIA_BENCHMARK_PROFILE_SECONDS");
        return run_for_profiling(name, seconds ? std::atof(seconds) : 10.0)
                 ? 0
                 : 1;
    }

    ankerl::nanobench::Bench bench = make_bench();
    bench.title("substrate").relative(false);

    {
        tree_scenario scenario(false);
        bench_steady_state(bench, "tree/uniform", scenario);
    }
    {
        tree_scenario scenario(true);
        bench_steady_state(bench, "tree/varied", scenario);
    }
    {
        flat_scenario scenario;
        bench_steady_state(bench, "flat", scenario);
    }
    {
        keyed_scenario scenario(false);
        bench_steady_state(bench, "keyed/stable", scenario);
    }
    {
        keyed_scenario scenario(true);
        bench_steady_state(bench, "keyed/shuffled", scenario);
    }
    bench_init_destroy(bench);
    bench_discovery(bench);
    for (branch_case const& c : branch_cases)
    {
        branch_scenario scenario(c.branch_count, c.style, c.flip);
        bench_steady_state(bench, c.name, scenario);
    }
    // the sizes of a keyed block's two allocations in
    // `chain/key-scope/churn` (its entry, with an inline key, and the block
    // itself)
    // These are measured per allocation, so they have a bench of their own.
    // (Changing a bench's unit discards the results that it already has.)
    ankerl::nanobench::Bench alloc_bench = make_bench();
    alloc_bench.title("substrate").relative(false);
    bench_allocation(alloc_bench, "alloc/entry", 80);
    bench_allocation(alloc_bench, "alloc/block", 24);

    std::printf(
        "\nALIA_DEVELOPMENT=%d ALIA_HARDENED=%d "
        "ALIA_BENCHMARK_LAYOUT_SEED=%u\n",
        int(ALIA_DEVELOPMENT),
        int(ALIA_HARDENED),
        unsigned(layout_seed));
    for (std::string const& line : shape_reports)
        std::printf("%s\n", line.c_str());
    std::printf("\n");
    ankerl::nanobench::render(
        ankerl::nanobench::templates::csv(), bench, std::cout);
    ankerl::nanobench::render(
        ankerl::nanobench::templates::csv(), alloc_bench, std::cout);
    if (!benchmark_smoke_mode())
    {
        char const* const path
            = argc > 1 ? argv[1] : "substrate_benchmark_results.json";
        std::ofstream json_out(path);
        bench.render(ankerl::nanobench::templates::json(), json_out);
    }
    return 0;
}

} // namespace

int
main(int argc, char** argv)
{
    if (char const* const seed = std::getenv("ALIA_BENCHMARK_LAYOUT_SEED"))
        layout_seed = uint32_t(std::strtoul(seed, nullptr, 10));
    if (layout_seed != 0)
    {
        layout_random.seed(layout_seed);
        // Use up to 4 KiB of the stack before running the benchmarks. The
        // pointer is volatile so that the space isn't optimized away.
        size_t const depth = 16 * (1 + layout_random() % 256);
#if defined(_MSC_VER)
        void* volatile stack_offset = _alloca(depth);
#else
        void* volatile stack_offset = __builtin_alloca(depth);
#endif
        (void) stack_offset;
    }
    return run_benchmarks(argc, argv);
}
