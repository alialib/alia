#include <alia/abi/kernel/substrate.h>
#include <alia/kernel/substrate.h>

#include <alia/test/kernel/substrate_fixture.hpp>

#include <doctest/doctest.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

using namespace alia;
using namespace alia::test;

namespace {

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
