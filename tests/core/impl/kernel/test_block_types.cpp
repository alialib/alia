#include <alia/abi/base/ids.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/impl/events.hpp>
#include <alia/impl/kernel/substrate.hpp>
#include <alia/kernel/substrate.h>

#include <alia/test/kernel/substrate_fixture.hpp>

#include <doctest/doctest.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

using namespace alia;
using namespace alia::test;

namespace {

// number of bytes that the type table has allocated and hasn't freed
std::atomic<int64_t> live_type_bytes{0};

void*
counted_alloc(void* user_data, size_t size, size_t alignment)
{
    live_type_bytes.fetch_add(int64_t(size), std::memory_order_relaxed);
    return test_block_alloc(user_data, size, alignment);
}

void
counted_free(void* user_data, void* ptr, size_t size, size_t alignment)
{
    live_type_bytes.fetch_sub(int64_t(size), std::memory_order_relaxed);
    test_block_free(user_data, ptr, size, alignment);
}

// The type table uses the default heap, which has to be set before anything
// uses it, so this happens before any test runs. (Nothing else in these tests
// uses the default heap.)
[[maybe_unused]] bool const default_heap_is_set = [] {
    alia_memory_ops ops = alia_memory_ops_system();
    ops.heap = {.user = nullptr, .alloc = counted_alloc, .free = counted_free};
    alia_memory_set_default_ops(ops);
    return true;
}();

// Check that `scenario` frees every type that it creates. (It's run twice,
// since the table itself can grow the first time, but it reuses the indices of
// freed types after that.)
template<class Scenario>
void
check_frees_its_types(Scenario&& scenario)
{
    scenario();
    int64_t const before = live_type_bytes.load();
    scenario();
    CHECK(live_type_bytes.load() == before);
}

// plain state, whose size varies, so that the slots' types can differ
alia_substrate_field_type const sized_state_type
    = {.alignment = alignof(uint32_t),
       .size = ALIA_SUBSTRATE_VARIABLE_SIZE,
       .cleanup = nullptr,
       .name = "sized state",
       .describe = nullptr,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_STATE};

// Run a refresh pass over a root block that holds a child block for each of
// `slots`. Child `i` has `i + 1` integers, which record `i` when they're new.
// Return whether every child had the right integers.
bool
run_slots_pass(
    substrate_fixture& t,
    alia_substrate_block_type_slot& root_slot,
    std::vector<alia_substrate_block_type_slot>& slots)
{
    alia_kernel_context* ctx = alia_ctx_kernel(t.ctx);
    alia_substrate_site const site{};
    bool valid = true;
    t.reset_traversal();
    alia_substrate_begin_block(ctx, t.root_mount(), &root_slot, site);
    for (uint32_t i = 0; i != uint32_t(slots.size()); ++i)
    {
        alia_substrate_mount_point* mount
            = alia_substrate_use_mount_point(ctx, site);
        alia_substrate_begin_block(ctx, mount, &slots[i], site);
        alia_substrate_field_use use = alia_substrate_use_sized(
            ctx, &sized_state_type, (i + 1) * sizeof(uint32_t), site);
        auto* const values = static_cast<uint32_t*>(use.ptr);
        for (uint32_t j = 0; j != i + 1; ++j)
        {
            if (alia_substrate_field_is_new(use))
                values[j] = i;
            valid = valid && values[j] == i;
        }
        alia_substrate_end_block(ctx);
    }
    alia_substrate_end_block(ctx);
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    return valid;
}

} // namespace

namespace {

// Call `body` on several threads at once, each with a fixture of its own.
// `body` returns whether everything was as it should be. (doctest's checks
// aren't used on the other threads.)
template<class Body>
void
run_on_threads(Body&& body)
{
    constexpr int thread_count = 4;
    std::vector<std::unique_ptr<substrate_fixture>> fixtures;
    for (int i = 0; i != thread_count; ++i)
        fixtures.push_back(std::make_unique<substrate_fixture>());

    // All the threads wait until everything is ready, so that they discover
    // things at the same time.
    std::atomic<bool> start{false};
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int i = 0; i != thread_count; ++i)
    {
        threads.emplace_back([&, i] {
            while (!start.load(std::memory_order_acquire))
            {
            }
            if (!body(*fixtures[i]))
                failures.fetch_add(1, std::memory_order_relaxed);
        });
    }
    start.store(true, std::memory_order_release);
    for (std::thread& thread : threads)
        thread.join();
    CHECK(failures.load() == 0);
}

} // namespace

TEST_CASE(
    "systems on different threads can discover the same sites"
    * doctest::skip(!ALIA_THREADSAFE))
{
    // (Static types are never freed, so there are only a few rounds of this.
    // The table can be configured to only have room for 255 types.)
    for (int round = 0; round != 4; ++round)
    {
        alia_substrate_block_type_slot root_slot{};
        std::vector<alia_substrate_block_type_slot> slots(16);
        run_on_threads([&](substrate_fixture& t) {
            bool valid = true;
            for (int pass = 0; pass != 3; ++pass)
                valid = run_slots_pass(t, root_slot, slots) && valid;
            t.cleanup_root_block();
            return valid;
        });
    }
}

TEST_CASE(
    "systems on different threads can add and free types at once"
    * doctest::skip(!ALIA_THREADSAFE))
{
    auto scenario = [] {
        run_on_threads([](substrate_fixture& t) {
            bool valid = true;
            for (int round = 0; round != 100; ++round)
            {
                alia_substrate_block_type_slot root_slot;
                alia_substrate_init_dynamic_slot(&root_slot);
                std::vector<alia_substrate_block_type_slot> slots(16);
                for (auto& slot : slots)
                    alia_substrate_init_dynamic_slot(&slot);
                for (int pass = 0; pass != 3; ++pass)
                    valid = run_slots_pass(t, root_slot, slots) && valid;
                // Free some of the types with their slots and others with
                // their blocks.
                for (size_t i = 0; i != slots.size() / 2; ++i)
                    alia_substrate_destroy_dynamic_slot(&slots[i]);
                t.cleanup_root_block();
                for (size_t i = slots.size() / 2; i != slots.size(); ++i)
                    alia_substrate_destroy_dynamic_slot(&slots[i]);
                alia_substrate_destroy_dynamic_slot(&root_slot);
            }
            return valid;
        });
    };
    scenario();
    // Every type was freed, so all that the table still has is its own memory,
    // which can only grow by a chunk if this run had more types at once.
    int64_t const before = live_type_bytes.load();
    scenario();
    int64_t const growth = live_type_bytes.load() - before;
    CHECK(growth >= 0);
    CHECK(growth <= int64_t(256 * sizeof(void*)));
}

namespace {

// content that's created at run time, whose fields depend on its data
struct run_time_content
{
    // ID of this version of the content
    int id = 0;
    // number of integers that it holds
    uint32_t size = 1;
    // the type of the blocks that show it
    dynamic_block_type type{};
};

// Run refresh passes over `body`, in a root block that uses the system's own
// slot, until one is complete, and then sweep. Return the number of passes.
template<class Body>
int
refresh_until_complete(substrate_fixture& t, Body&& body)
{
    alia_substrate_system& system
        = *alia_test_substrate_fixture_system(t.fixture);
    for (int passes = 1;; ++passes)
    {
        REQUIRE(passes < 10);
        t.reset_traversal();
        alia_kernel_context* ctx = alia_ctx_kernel(t.ctx);
        alia_substrate_begin_block(
            ctx, t.root_mount(), &system.root_slot, alia_substrate_site{});
        body(ctx);
        alia_substrate_end_block(ctx);
        alia_test_substrate_fixture_finish_traversal(t.fixture);
        if (!as_refresh_event(*ctx).incomplete)
        {
            alia_substrate_sweep_system(&system);
            return passes;
        }
    }
}

// Use the fields of content with `size` integers, which all count the passes
// that the content's block has lived through. Return the new count.
uint32_t
count_passes(alia_kernel_context* ctx, uint32_t size)
{
    auto* const counts = static_cast<uint32_t*>(
        alia_substrate_use_sized(
            ctx,
            &sized_state_type,
            size * sizeof(uint32_t),
            alia_substrate_site{})
            .ptr);
    for (uint32_t i = 0; i != size; ++i)
    {
        ++counts[i];
        CHECK(counts[i] == counts[0]);
    }
    return counts[0];
}

// Show `content` in the block for `key` and return its count of passes.
uint32_t
show_keyed_content(
    alia_kernel_context* ctx,
    alia_substrate_key_scope* scope,
    alia_id_view key,
    run_time_content& content)
{
    alia_substrate_begin_keyed_block(
        ctx, scope, key, content.type.slot(), alia_substrate_site{});
    uint32_t const count = count_passes(ctx, content.size);
    alia_substrate_end_keyed_block(ctx);
    return count;
}

// Show `content` as a case of a switch whose key is the content's ID, and
// return its count of passes.
uint32_t
show_switched_content(
    alia_kernel_context* ctx,
    alia_substrate_retention_policy policy,
    run_time_content& content)
{
    alia_substrate_switch sw;
    alia_substrate_begin_switch(ctx, &sw, policy, alia_substrate_site{});
    alia_substrate_enter_case(
        ctx,
        &sw,
        alia_id_make_i32(content.id),
        content.type.slot(),
        alia_substrate_site{});
    uint32_t const count = count_passes(ctx, content.size);
    alia_substrate_end_switch(ctx, &sw);
    return count;
}

} // namespace

TEST_CASE("the default memory ops are the ones that were set")
{
    alia_memory_ops const ops = alia_memory_default_ops();
    CHECK(ops.heap.alloc == counted_alloc);
    CHECK(ops.heap.free == counted_free);
    CHECK(ops.vm == alia_memory_ops_system().vm);
}

TEST_CASE("blocks that share a dynamic slot share its type")
{
    check_frees_its_types([] {
        substrate_fixture t;
        run_time_content row{.size = 3};
        int row_count = 3;
        uint32_t counts[3] = {};
        auto body = [&](alia_kernel_context* ctx) {
            alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
                ctx,
                ALIA_INSTANCE_ID_NONE,
                ALIA_SUBSTRATE_RETAIN_NONE,
                alia_substrate_site{});
            for (int i = 0; i != row_count; ++i)
            {
                counts[i]
                    = show_keyed_content(ctx, scope, alia_id_make_i32(i), row);
            }
            alia_substrate_end_key_scope(ctx, scope);
        };

        CHECK(alia_substrate_block_needs_discovery(row.type.slot()));
        refresh_until_complete(t, body);
        CHECK(!alia_substrate_block_needs_discovery(row.type.slot()));
        uint32_t const type_bits = row.type.slot()->type_bits;

        // Each row has its own state, and rows can come and go without
        // anything being discovered again.
        row_count = 1;
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(counts[0] == 2);
        row_count = 3;
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(counts[0] == 3);
        CHECK(counts[1] == 1);
        CHECK(counts[2] == 1);

        // The type outlives its blocks for as long as the slot does.
        row_count = 0;
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(row.type.slot()->type_bits == type_bits);
        row_count = 1;
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(counts[0] == 1);
    });
}

TEST_CASE("a dynamic type lives until its slot and its blocks are gone")
{
    substrate_fixture t;
    std::optional<run_time_content> content;
    auto body = [&](alia_kernel_context* ctx) {
        alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
            ctx,
            ALIA_INSTANCE_ID_NONE,
            ALIA_SUBSTRATE_RETAIN_NONE,
            alia_substrate_site{});
        if (content)
        {
            show_keyed_content(
                ctx, scope, alia_id_make_i32(content->id), *content);
        }
        alia_substrate_end_key_scope(ctx, scope);
    };
    refresh_until_complete(t, body);
    int64_t const before = live_type_bytes.load();

    uint32_t type_bits = 0;
    for (int i = 0; i != 10; ++i)
    {
        content.emplace(run_time_content{.id = i, .size = 4});
        refresh_until_complete(t, body);
        // The table reuses the index of the last type that it freed.
        if (i > 0)
            CHECK(content->type.slot()->type_bits == type_bits);
        type_bits = content->type.slot()->type_bits;

        // The block is still there after the slot is destroyed, so the type
        // is too. The next refresh stops visiting the block, and that frees
        // both.
        int64_t const with_type = live_type_bytes.load();
        content.reset();
        CHECK(live_type_bytes.load() == with_type);
        refresh_until_complete(t, body);
        CHECK(live_type_bytes.load() < with_type);
        if (i > 0)
            CHECK(live_type_bytes.load() == before);
    }
}

TEST_CASE("content that changes gets a new slot and a new key")
{
    for (auto policy : {ALIA_SUBSTRATE_RETAIN_NONE, ALIA_SUBSTRATE_RETAIN_ALL})
    {
        check_frees_its_types([&] {
            substrate_fixture t;
            run_time_content content{.id = 1, .size = 2};
            uint32_t counts[2] = {};
            auto body = [&](alia_kernel_context* ctx) {
                alia_substrate_key_scope* scope
                    = alia_substrate_begin_key_scope(
                        ctx,
                        ALIA_INSTANCE_ID_NONE,
                        policy,
                        alia_substrate_site{});
                for (int i = 0; i != 2; ++i)
                {
                    alia_id_pair pair;
                    alia_id_view const key = alia_id_make_pair(
                        &pair,
                        alia_id_make_i32(i),
                        alia_id_make_i32(content.id));
                    counts[i] = show_keyed_content(ctx, scope, key, content);
                }
                alia_substrate_end_key_scope(ctx, scope);
            };
            refresh_until_complete(t, body);
            refresh_until_complete(t, body);
            CHECK(counts[0] == 2);

            // Replacing the content destroys the old slot while there are
            // still blocks of its type, and the new one has different fields.
            content = run_time_content{.id = 2, .size = 5};
            refresh_until_complete(t, body);
            // The pass that discovered the type in the first block could
            // already create the second one.
            CHECK(counts[0] == 1);
            CHECK(counts[1] == 2);
            CHECK(refresh_until_complete(t, body) == 1);
            CHECK(counts[0] == 2);
        });
    }
}

TEST_CASE("a switch can show content that changes")
{
    check_frees_its_types([] {
        substrate_fixture t;
        run_time_content contents[]
            = {{.id = 0, .size = 1}, {.id = 1, .size = 6}};
        int current = 0;
        uint32_t count = 0;
        auto body = [&](alia_kernel_context* ctx) {
            count = show_switched_content(
                ctx, ALIA_SUBSTRATE_RETAIN_ALL, contents[current]);
        };
        refresh_until_complete(t, body);
        CHECK(count == 1);
        current = 1;
        refresh_until_complete(t, body);
        CHECK(count == 1);
        // The first case was retained.
        current = 0;
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(count == 2);
        // The case that's being retained can lose its slot.
        contents[1] = run_time_content{.id = 2, .size = 3};
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(count == 3);
        current = 1;
        refresh_until_complete(t, body);
        CHECK(count == 1);
    });
}

TEST_CASE("a conditional in a script has a dynamic slot for each branch")
{
    check_frees_its_types([] {
        substrate_fixture t;

        // This stands in for a script that's a lone if/else statement. It has
        // a slot for its own block and one for each branch, as the same code
        // in C++ would have statics for.
        struct script
        {
            int version;
            dynamic_block_type type{};
            run_time_content branches[2]{};
        };
        script current{.version = 1, .branches = {{.size = 1}, {.size = 6}}};
        uint16_t branch = 0;
        uint32_t count = 0;
        auto body = [&](alia_kernel_context* ctx) {
            alia_substrate_switch sw;
            alia_substrate_begin_switch(
                ctx, &sw, ALIA_SUBSTRATE_RETAIN_NONE, alia_substrate_site{});
            alia_substrate_enter_case(
                ctx,
                &sw,
                alia_id_make_i32(current.version),
                current.type.slot(),
                alia_substrate_site{});
            alia_substrate_conditional cond;
            alia_substrate_begin_conditional(
                ctx, &cond, ALIA_SUBSTRATE_RETAIN_ALL, alia_substrate_site{});
            run_time_content& content = current.branches[branch];
            alia_substrate_take_branch(
                ctx,
                &cond,
                branch,
                content.type.slot(),
                alia_substrate_site{});
            count = count_passes(ctx, content.size);
            alia_substrate_end_conditional(ctx, &cond);
            alia_substrate_end_switch(ctx, &sw);
        };

        // Each branch has its own state, which it keeps while it isn't taken.
        refresh_until_complete(t, body);
        CHECK(count == 1);
        branch = 1;
        refresh_until_complete(t, body);
        CHECK(count == 1);
        branch = 0;
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(count == 2);

        // Reloading the script replaces all of its slots, so everything in it
        // starts over, and the old types are freed.
        current = script{.version = 2, .branches = {{.size = 3}, {.size = 2}}};
        refresh_until_complete(t, body);
        CHECK(count == 1);
        branch = 1;
        refresh_until_complete(t, body);
        CHECK(count == 1);
    });
}

TEST_CASE("content with a dynamic slot can contain itself")
{
    check_frees_its_types([] {
        substrate_fixture t;
        run_time_content content{.size = 2};
        int visits = 0;
        auto show =
            [&](auto& self, alia_kernel_context* ctx, int remaining) -> void {
            alia_substrate_switch sw;
            alia_substrate_begin_switch(
                ctx, &sw, ALIA_SUBSTRATE_RETAIN_NONE, alia_substrate_site{});
            if (remaining != 0)
            {
                alia_substrate_enter_case(
                    ctx,
                    &sw,
                    alia_id_make_i32(0),
                    content.type.slot(),
                    alia_substrate_site{});
                count_passes(ctx, content.size);
                ++visits;
                self(self, ctx, remaining - 1);
            }
            alia_substrate_end_switch(ctx, &sw);
        };
        int depth = 3;
        auto body = [&](alia_kernel_context* ctx) { show(show, ctx, depth); };
        // Every level is discovered in one pass, and the first one that
        // finishes provides the type.
        refresh_until_complete(t, body);
        visits = 0;
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(visits == 3);
        depth = 1;
        CHECK(refresh_until_complete(t, body) == 1);
        depth = 4;
        CHECK(refresh_until_complete(t, body) == 1);
    });
}

TEST_CASE("a block can hold a dynamic slot for its own content")
{
    check_frees_its_types([] {
        substrate_fixture t;
        int version = 0;
        uint32_t count = 0;
        alia_substrate_block_type_slot case_slot;
        alia_substrate_init_dynamic_slot(&case_slot);
        auto body = [&](alia_kernel_context* ctx) {
            alia_substrate_switch sw;
            alia_substrate_begin_switch(
                ctx, &sw, ALIA_SUBSTRATE_RETAIN_NONE, alia_substrate_site{});
            alia_substrate_enter_case(
                ctx,
                &sw,
                alia_id_make_i32(version),
                &case_slot,
                alia_substrate_site{});
            alia_substrate_block_type_slot* slot
                = alia_substrate_use_dynamic_slot(ctx, alia_substrate_site{});
            alia_substrate_mount_point* mount
                = alia_substrate_use_mount_point(ctx, alia_substrate_site{});
            alia_substrate_begin_block(
                ctx, mount, slot, alia_substrate_site{});
            count = count_passes(ctx, uint32_t(version) + 1);
            alia_substrate_end_block(ctx);
            alia_substrate_end_switch(ctx, &sw);
        };
        refresh_until_complete(t, body);
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(count == 2);
        // A new version is a new case, so it has a new slot.
        version = 4;
        refresh_until_complete(t, body);
        CHECK(count == 1);
        CHECK(refresh_until_complete(t, body) == 1);
        CHECK(count == 2);
        alia_substrate_destroy_dynamic_slot(&case_slot);
    });
}

TEST_CASE("resetting a system lets its root have different contents")
{
    check_frees_its_types([] {
        substrate_fixture t;
        uint32_t count = 0;
        for (uint32_t size : {2u, 7u, 1u})
        {
            auto body = [&](alia_kernel_context* ctx) {
                count = count_passes(ctx, size);
            };
            refresh_until_complete(t, body);
            CHECK(refresh_until_complete(t, body) == 1);
            CHECK(count == 2);
            t.cleanup_root_block();
        }
    });
}

TEST_CASE("moving a dynamic block type moves its slot's type")
{
    check_frees_its_types([] {
        substrate_fixture t;
        std::vector<run_time_content> contents;
        auto body = [&](alia_kernel_context* ctx) {
            alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
                ctx,
                ALIA_INSTANCE_ID_NONE,
                ALIA_SUBSTRATE_RETAIN_NONE,
                alia_substrate_site{});
            for (run_time_content& content : contents)
            {
                show_keyed_content(
                    ctx, scope, alia_id_make_i32(content.id), content);
            }
            alia_substrate_end_key_scope(ctx, scope);
        };
        // Growing the vector moves the contents that are already there, but
        // nothing has to be discovered again for them.
        for (int i = 0; i != 10; ++i)
        {
            contents.push_back(
                run_time_content{.id = i, .size = uint32_t(i) + 1});
            refresh_until_complete(t, body);
            CHECK(refresh_until_complete(t, body) == 1);
        }
        contents.erase(contents.begin() + 2);
        CHECK(refresh_until_complete(t, body) == 1);
    });
}
