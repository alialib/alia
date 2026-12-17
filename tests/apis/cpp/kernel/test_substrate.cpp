#include <alia/kernel/macros.hpp>
#include <alia/kernel/signals/operators.hpp>
#include <alia/kernel/signals/state.hpp>
#include <alia/kernel/substrate.hpp>

#include <alia/impl/events.hpp>
#include <alia/test/kernel/substrate_fixture.hpp>

#include <doctest/doctest.h>

#include <optional>
#include <source_location>

#include <string>
#include <vector>

using namespace alia;
using namespace alia::test;

// an int that opts into discovery, so that its uses tell the passes that
// discovery discards from the ones that it keeps
struct discoverable_int
{
    static constexpr alia_substrate_field_flags_t alia_field_flags
        = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_DISCOVERY
        | ALIA_SUBSTRATE_ROLE_STATE;
    int value = 0;
};

// an object with a cache that opts into discovery (as `discoverable_int`
// does)
struct discoverable_with_cache
{
    static constexpr alia_substrate_field_flags_t alia_field_flags
        = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_DISCOVERY
        | ALIA_SUBSTRATE_ROLE_STATE;

    int persist = 0;
    int cached = 0;

    void
    alia_cache_cleared()
    {
        cached = 0;
    }
};

// Is `use` the first use of a field that the pass keeps (rather than one that
// discovery discards)? The field's type must opt into discovery.
template<class T>
bool
is_initial_use(field_use<T> const& use)
{
    return use.is_new() && !use.reports(ALIA_SUBSTRATE_DISCOVERY);
}

// Is `use` in a pass that keeps its field (rather than one that discovery
// discards)? The field's type must opt into discovery.
template<class T>
bool
is_kept(field_use<T> const& use)
{
    return !use.reports(ALIA_SUBSTRATE_DISCOVERY);
}

// Run `content` until refresh is complete, and then sweep. A discovery pass
// marks refresh incomplete so the system re-traverses for the initial uses.
template<class Content>
void
traverse_until_complete(
    substrate_fixture& t,
    alia_substrate_block_type_slot& root_slot,
    Content&& content)
{
    for (;;)
    {
        t.reset_traversal();
        ui_context ctx = t.ctx;
        alia_substrate_begin_block(
            alia_ctx_kernel(ctx),
            t.root_mount(),
            &root_slot,
            alia_substrate_site{});
        content(ctx);
        alia_substrate_end_block(alia_ctx_kernel(ctx));
        alia_test_substrate_fixture_finish_traversal(t.fixture);
        if (!as_refresh_event(*ctx).incomplete)
            break;
    }
    alia_substrate_sweep_system(alia_test_substrate_fixture_system(t.fixture));
}

TEST_CASE("use_object persists across traversals")
{
    substrate_fixture t;
    // The passes are written out separately, so they pass the same site for
    // each use.
    auto const site = std::source_location::current();

    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);

    struct counted
    {
        int n = 0;
    };

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), t.root_mount(), &slot, alia_substrate_site{});
    {
        auto obj = use_object<counted>(t.ctx, site);
        // An object has the block lifetime by default.
        CHECK(obj.flags == ALIA_SUBSTRATE_LIFETIME_BLOCK);
        CHECK(obj.is_new());
        CHECK(obj->n == 0);
        obj->n = 11;
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), t.root_mount(), &slot, alia_substrate_site{});
    {
        auto obj = use_object<counted>(t.ctx, site);
        CHECK_FALSE(obj.is_new());
        CHECK(obj.flags == 0);
        CHECK(obj->n == 11);
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.cleanup_root_block();
}

TEST_CASE("use_memory persists across traversals")
{
    substrate_fixture t;
    // The passes are written out separately, so they pass the same site for
    // each use.
    auto const site = std::source_location::current();

    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), t.root_mount(), &slot, alia_substrate_site{});
    {
        // Memory is plain, so it's never reported as new, and it starts out
        // zeroed.
        auto mem = use_memory<int>(t.ctx, site);
        CHECK_FALSE(mem.is_new());
        CHECK(*mem == 0);
        *mem = 7;
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), t.root_mount(), &slot, alia_substrate_site{});
    {
        auto mem = use_memory<int>(t.ctx, site);
        CHECK_FALSE(mem.is_new());
        CHECK(*mem == 7);
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.cleanup_root_block();
}

TEST_CASE("use_object clear_cache is a no-op without the member")
{
    substrate_fixture t;
    // The passes are written out separately, so they pass the same site for
    // each use.
    auto const site = std::source_location::current();

    alia_substrate_block_type_slot root_slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);

    struct persist_only
    {
        int n = 0;
    };

    alia_substrate_mount_point* child = nullptr;

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx),
        t.root_mount(),
        &root_slot,
        alia_substrate_site{});
    child = use_mount_point(t.ctx, site);
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), child, &child_slot, alia_substrate_site{});
    {
        auto obj = use_object<persist_only>(t.ctx, site);
        CHECK(obj.is_new());
        obj->n = 42;
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    alia_substrate_deactivate_mount_point(
        alia_test_substrate_fixture_system(t.fixture), child);

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx),
        t.root_mount(),
        &root_slot,
        alia_substrate_site{});
    CHECK(use_mount_point(t.ctx, site) == child);
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), child, &child_slot, alia_substrate_site{});
    {
        auto obj = use_object<persist_only>(t.ctx, site);
        CHECK_FALSE(obj.is_new());
        CHECK(obj->n == 42);
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.cleanup_root_block();
}

TEST_CASE("use_object clear_cache runs the member")
{
    substrate_fixture t;
    // The passes are written out separately, so they pass the same site for
    // each use.
    auto const site = std::source_location::current();

    alia_substrate_block_type_slot root_slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);

    struct with_cache
    {
        int persist = 0;
        int cached = 0;

        void
        alia_cache_cleared()
        {
            cached = 0;
        }
    };

    alia_substrate_mount_point* child = nullptr;

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx),
        t.root_mount(),
        &root_slot,
        alia_substrate_site{});
    child = use_mount_point(t.ctx, site);
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), child, &child_slot, alia_substrate_site{});
    {
        auto obj = use_object<with_cache>(t.ctx, site);
        obj->persist = 7;
        obj->cached = 99;
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    alia_substrate_deactivate_mount_point(
        alia_test_substrate_fixture_system(t.fixture), child);

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx),
        t.root_mount(),
        &root_slot,
        alia_substrate_site{});
    CHECK(use_mount_point(t.ctx, site) == child);
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), child, &child_slot, alia_substrate_site{});
    {
        auto obj = use_object<with_cache>(t.ctx, site);
        CHECK_FALSE(obj.is_new());
        CHECK(obj->persist == 7);
        CHECK(obj->cached == 0);
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.cleanup_root_block();
}

TEST_CASE("use_object calls hooks on cache clears and deactivations")
{
    substrate_fixture t;
    // The passes are written out separately, so they pass the same site for
    // each use.
    auto const site = std::source_location::current();
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    alia_substrate_block_type_slot root_slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);

    // This records the order in which its hooks are called, as a string of
    // 'c' (for `alia_cache_cleared`) and 'd' (for
    // `alia_deactivated`).
    struct with_both
    {
        char calls[8] = {};
        int call_count = 0;

        void
        alia_cache_cleared()
        {
            calls[call_count++] = 'c';
        }

        bool
        alia_deactivated()
        {
            calls[call_count++] = 'd';
            return false;
        }
    };

    alia_substrate_mount_point* child = nullptr;
    with_both* obj = nullptr;

    auto traverse = [&]() {
        t.reset_traversal();
        alia_substrate_begin_block(
            alia_ctx_kernel(t.ctx),
            t.root_mount(),
            &root_slot,
            alia_substrate_site{});
        child = use_mount_point(t.ctx, site);
        alia_substrate_begin_block(
            alia_ctx_kernel(t.ctx), child, &child_slot, alia_substrate_site{});
        obj = &*use_object<with_both>(t.ctx, site);
        alia_substrate_end_block(alia_ctx_kernel(t.ctx));
        alia_substrate_end_block(alia_ctx_kernel(t.ctx));
    };

    traverse();
    CHECK(obj->call_count == 0);

    alia_substrate_clear_caches(system);
    CHECK(std::string(obj->calls) == "c");

    alia_substrate_deactivate_mount_point(system, child);
    CHECK(std::string(obj->calls) == "ccd");

    traverse();
    CHECK(std::string(obj->calls) == "ccd");

    t.cleanup_root_block();
}

TEST_CASE("use_cache recreates after deactivate")
{
    substrate_fixture t;
    // The passes are written out separately, so they pass the same site for
    // each use.
    auto const site = std::source_location::current();

    alia_substrate_block_type_slot root_slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);

    struct cached_value
    {
        int n = 0;
    };

    alia_substrate_mount_point* child = nullptr;

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx),
        t.root_mount(),
        &root_slot,
        alia_substrate_site{});
    child = use_mount_point(t.ctx, site);
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), child, &child_slot, alia_substrate_site{});
    {
        auto cache = use_cache<cached_value>(t.ctx, site);
        CHECK(cache.is_new());
        cache->n = 5;
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    alia_substrate_deactivate_mount_point(
        alia_test_substrate_fixture_system(t.fixture), child);

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx),
        t.root_mount(),
        &root_slot,
        alia_substrate_site{});
    CHECK(use_mount_point(t.ctx, site) == child);
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), child, &child_slot, alia_substrate_site{});
    {
        auto cache = use_cache<cached_value>(t.ctx, site);
        CHECK(cache.is_new());
        CHECK(cache->n == 0);
        cache->n = 8;
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx),
        t.root_mount(),
        &root_slot,
        alia_substrate_site{});
    CHECK(use_mount_point(t.ctx, site) == child);
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), child, &child_slot, alia_substrate_site{});
    {
        auto cache = use_cache<cached_value>(t.ctx, site);
        CHECK_FALSE(cache.is_new());
        CHECK(cache->n == 8);
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.cleanup_root_block();
}

// an object that opts into reactivation, so that it can tell when its block
// reappears
struct reactivation_watcher
{
    static constexpr alia_substrate_field_flags_t alia_field_flags
        = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_REACTIVATED
        | ALIA_SUBSTRATE_ROLE_STATE;
    int n = 0;
};

TEST_CASE("typed uses return the IDs of their fields")
{
    substrate_fixture t;
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), t.root_mount(), &slot, alia_substrate_site{});
    alia_instance_id const first = use_id(t.ctx);
    CHECK(alia_instance_id_equal(
        use_object<int>(t.ctx).id, alia_instance_id_at(first, 1)));
    CHECK(alia_instance_id_equal(
        use_memory<int>(t.ctx).id, alia_instance_id_at(first, 2)));
    CHECK(alia_instance_id_equal(
        use_cache<int>(t.ctx).id, alia_instance_id_at(first, 3)));
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.cleanup_root_block();
}

TEST_CASE("use_object reports the lifecycle bits that its type opts into")
{
    substrate_fixture t;
    // The passes are written out separately, so they pass the same site for
    // each use.
    auto const site = std::source_location::current();
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    alia_substrate_block_type_slot root_slot = layout_slot(1024u, 16u);
    alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);
    alia_substrate_mount_point* child = nullptr;

    auto traverse = [&]() {
        t.reset_traversal();
        alia_substrate_begin_block(
            alia_ctx_kernel(t.ctx),
            t.root_mount(),
            &root_slot,
            alia_substrate_site{});
        child = use_mount_point(t.ctx, site);
        alia_substrate_begin_block(
            alia_ctx_kernel(t.ctx), child, &child_slot, alia_substrate_site{});
        auto obj = use_object<reactivation_watcher>(t.ctx, site);
        alia_substrate_end_block(alia_ctx_kernel(t.ctx));
        alia_substrate_end_block(alia_ctx_kernel(t.ctx));
        alia_test_substrate_fixture_finish_traversal(t.fixture);
        return obj;
    };

    auto obj = traverse();
    CHECK(obj.is_new());
    CHECK_FALSE(obj.reports(ALIA_SUBSTRATE_REACTIVATED));
    obj->n = 3;

    // The object is state, so reactivation doesn't reset it, but it's told.
    alia_substrate_deactivate_mount_point(system, child);
    obj = traverse();
    CHECK_FALSE(obj.is_new());
    CHECK(obj.reports(ALIA_SUBSTRATE_REACTIVATED));
    CHECK(obj->n == 3);

    obj = traverse();
    CHECK(obj.flags == 0);

    t.cleanup_root_block();
}

TEST_CASE("alia_if/alia_else preserves persist and clears cache")
{
    substrate_fixture t;

    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    using with_cache = discoverable_with_cache;

    int then_visits = 0;
    int then_cached = -1;
    int then_persist_field = -1;
    int else_visits = 0;

    auto run = [&](bool take_then) {
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            alia_if (take_then)
            {
                auto visits = use_memory<int>(ctx);
                auto obj = use_object<with_cache>(ctx);
                if (is_initial_use(obj))
                {
                    *visits = 1;
                    obj->persist = 1;
                    obj->cached = 10;
                }
                else if (!obj.is_new())
                {
                    CHECK(obj->persist == 1);
                    ++*visits;
                    ++obj->cached;
                }
                if (is_kept(obj))
                {
                    then_visits = *visits;
                    then_cached = obj->cached;
                    then_persist_field = obj->persist;
                }
            }
            alia_else
            {
                auto visits = use_memory<int>(ctx);
                auto obj = use_object<with_cache>(ctx);
                if (is_initial_use(obj))
                {
                    *visits = 1;
                    obj->persist = 2;
                    obj->cached = 20;
                }
                else if (!obj.is_new())
                {
                    CHECK(obj->persist == 2);
                    ++*visits;
                    ++obj->cached;
                }
                if (is_kept(obj))
                    else_visits = *visits;
            }
        });
    };

    run(true);
    CHECK(then_visits == 1);
    CHECK(then_cached == 10);
    CHECK(then_persist_field == 1);

    run(true);
    CHECK(then_visits == 2);
    CHECK(then_cached == 11);

    run(false);
    CHECK(else_visits == 1);

    run(false);
    CHECK(else_visits == 2);

    // Confirm that returning to the then-branch keeps the visit counter and
    // persist field, while cached state was cleared while inactive and then
    // incremented once on this visit.
    run(true);
    CHECK(then_visits == 3);
    CHECK(then_persist_field == 1);
    CHECK(then_cached == 1);

    t.cleanup_root_block();
}

// Development builds report a pass other than a refresh that doesn't take
// the branch that the last refresh took (which the ABI's tests cover), so
// this only checks other builds.
#if !ALIA_DEVELOPMENT

TEST_CASE("alia_if only changes its branch on refresh passes")
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot = layout_slot(256u, 16u);
    alia_substrate_system* const system
        = alia_test_substrate_fixture_system(t.fixture);
    // Deactivations are observed through the log, which only records blocks
    // that have instance IDs.
    alia_substrate_set_deactivation_log_capacity(system, 16);

    bool condition = true;
    auto content = [&](ui_context ctx) {
        alia_if (condition)
        {
            use_id(ctx);
        }
    };

    traverse_until_complete(t, root_slot, content);
    uint32_t const log_end = alia_substrate_deactivation_log_end(system);

    // An input pass that sees the condition change leaves the branch as the
    // last refresh decided.
    condition = false;
    {
        t.reset_traversal(false);
        ui_context ctx = t.ctx;
        alia_substrate_begin_block(
            alia_ctx_kernel(ctx),
            t.root_mount(),
            &root_slot,
            alia_substrate_site{});
        content(ctx);
        alia_substrate_end_block(alia_ctx_kernel(ctx));
    }
    CHECK(alia_substrate_deactivation_log_end(system) == log_end);

    // The next refresh deactivates it.
    traverse_until_complete(t, root_slot, content);
    CHECK(alia_substrate_deactivation_log_end(system) == log_end + 1);

    t.cleanup_root_block();
}

#endif

TEST_CASE("alia_if chains are C++ if statements")
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    std::vector<int> taken;
    auto content = [&](ui_context ctx) {
        taken.clear();
        for (int i = 0; i != 6; ++i)
        {
            // A branch can leave the loop or go on to its next iteration,
            // and branches don't need braces (as long as a nested chain
            // isn't followed by another branch of the outer one).
            alia_if (i == 3)
            {
                auto n = use_memory<int>(ctx);
                ++*n;
                taken.push_back(*n);
                break;
            }
            alia_else_if (i % 2 == 0)
            {
                alia_if (i == 2)
                    taken.push_back(-2);
                alia_else
                    taken.push_back(-1);
            }
            alia_else
                continue;
        }
    };

    // The loop stops at the branch that counts its visits.
    traverse_until_complete(t, root_slot, content);
    CHECK(taken == std::vector<int>{-1, -2, 1});
    traverse_until_complete(t, root_slot, content);
    CHECK(taken == std::vector<int>{-1, -2, 2});

    t.cleanup_root_block();
}

TEST_CASE("alia_if/alia_else_if/alia_else share one chain")
{
    substrate_fixture t;

    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    int visited = -1;
    int branch_value = -1;

    auto run = [&](int which) {
        visited = -1;
        branch_value = -1;
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            alia_if (which == 0)
            {
                auto n = use_object<discoverable_int>(ctx);
                if (is_initial_use(n))
                    n->value = 100;
                if (is_kept(n))
                {
                    visited = 0;
                    branch_value = n->value;
                    CHECK(n->value == 100);
                }
            }
            alia_else_if (which == 1)
            {
                auto n = use_object<discoverable_int>(ctx);
                if (is_initial_use(n))
                    n->value = 200;
                if (is_kept(n))
                {
                    visited = 1;
                    branch_value = n->value;
                    CHECK(n->value == 200);
                }
            }
            alia_else
            {
                auto n = use_object<discoverable_int>(ctx);
                if (is_initial_use(n))
                    n->value = 300;
                if (is_kept(n))
                {
                    visited = 2;
                    branch_value = n->value;
                    CHECK(n->value == 300);
                }
            }
        });
    };

    run(0);
    CHECK(visited == 0);
    CHECK(branch_value == 100);
    run(1);
    CHECK(visited == 1);
    CHECK(branch_value == 200);
    run(2);
    CHECK(visited == 2);
    CHECK(branch_value == 300);
    run(0);
    CHECK(visited == 0);
    CHECK(branch_value == 100);
    run(1);
    CHECK(visited == 1);
    CHECK(branch_value == 200);

    t.cleanup_root_block();
}

TEST_CASE("alia_if/alia_else_if/alia_else take signal conditions")
{
    substrate_fixture t;

    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    int visited = -1;

    // Run a chain on `x`, which is empty when `x` has no value.
    auto run = [&](std::optional<int> x) {
        visited = -1;
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            auto x_signal = mask(value(x.value_or(0)), x.has_value());
            alia_if (x_signal > 0)
            {
                visited = 0;
            }
            alia_else_if (x_signal < 0)
            {
                visited = 1;
            }
            alia_else
            {
                visited = 2;
            }
        });
    };

    run(1);
    CHECK(visited == 0);
    run(-1);
    CHECK(visited == 1);
    run(0);
    CHECK(visited == 2);
    // A condition without a value is neither true nor false, so no branch is
    // taken, not even the else.
    run(std::nullopt);
    CHECK(visited == -1);
    run(1);
    CHECK(visited == 0);

    t.cleanup_root_block();
}

TEST_CASE("a signal condition without a value ends an alia_if chain")
{
    substrate_fixture t;

    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    int visited = -1;

    // Run a chain whose first condition is a raw value and whose second is a
    // signal that only has a value when `has_value` is set.
    auto run = [&](bool first, bool has_value) {
        visited = -1;
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            alia_if (first)
            {
                visited = 0;
            }
            alia_else_if (mask(value(true), has_value))
            {
                visited = 1;
            }
            alia_else
            {
                visited = 2;
            }
        });
    };

    // An empty condition after a taken branch doesn't matter.
    run(true, false);
    CHECK(visited == 0);
    run(false, true);
    CHECK(visited == 1);
    run(false, false);
    CHECK(visited == -1);

    t.cleanup_root_block();
}

TEST_CASE("alia_if takes a condition on a state signal")
{
    substrate_fixture t;

    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    int visited = -1;

    auto run = [&](int initial) {
        visited = -1;
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            auto clicks = use_state(ctx, initial);
            alia_if (clicks > 0)
            {
                visited = 0;
            }
            alia_else
            {
                visited = 1;
            }
        });
    };

    // The state keeps the initial value from its first traversal.
    run(0);
    CHECK(visited == 1);
    run(1);
    CHECK(visited == 1);

    t.cleanup_root_block();
}

TEST_CASE("alia_switch keeps the state of each case")
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    // Each visit is recorded as `100 * tag` plus the number of times that
    // its field has been visited.
    std::vector<int> visits;
    auto visit = [&](ui_context ctx, int tag) {
        auto count = use_memory<int>(ctx);
        ++*count;
        visits.push_back(100 * tag + *count);
    };

    int n = 0;
    auto content = [&](ui_context ctx) {
        visits.clear();
        alia_switch(n)
        {
            alia_case(0):
                visit(ctx, 0);
                break;
            alia_case(1):
                visit(ctx, 1);
            alia_case(2):
            alia_case(3):
                visit(ctx, 2);
                break;
            alia_default:
                visit(ctx, 9);
        }
    };

    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{1});
    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{2});

    // Falling through from case 1 stays in case 1, so the code after the
    // next labels has state of its own there.
    n = 1;
    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{101, 201});

    // Stacked labels are separate cases, each with its own state.
    n = 2;
    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{201});
    n = 3;
    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{201});

    // Every case keeps its state while it isn't entered.
    n = 1;
    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{102, 202});
    n = 2;
    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{202});
    n = 0;
    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{3});

    // Every value without a label of its own goes to the one default case.
    n = 7;
    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{901});
    n = 8;
    traverse_until_complete(t, root_slot, content);
    CHECK(visits == std::vector<int>{902});

    t.cleanup_root_block();
}

namespace {

enum class switch_mode
{
    view,
    edit,
    create
};

} // namespace

TEST_CASE("alia_switch takes enum values and signals")
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    int visited = -1;

    // Run a switch on `mode`, which is empty when `mode` has no value.
    auto run = [&](std::optional<switch_mode> mode) {
        visited = -1;
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            auto mode_signal = mask(
                value(mode.value_or(switch_mode::view)), mode.has_value());
            alia_switch(mode_signal)
            {
                alia_case(switch_mode::view):
                    visited = 0;
                    break;
                alia_case(switch_mode::edit):
                    visited = 1;
                    break;
                alia_default:
                    visited = 2;
            }
        });
    };

    run(switch_mode::view);
    CHECK(visited == 0);
    run(switch_mode::edit);
    CHECK(visited == 1);
    run(switch_mode::create);
    CHECK(visited == 2);
    // A signal without a value enters no case, not even the default.
    run(std::nullopt);
    CHECK(visited == -1);
    run(switch_mode::edit);
    CHECK(visited == 1);

    t.cleanup_root_block();
}

namespace {

struct named_thing
{
    int value = 0;
};

// Describe the field of type `type` that holds `value`, and return its own
// value as text (or the first problem with what it reported).
template<class T>
std::string
describe_with(alia_substrate_field_type const& type, T const& value)
{
    REQUIRE(type.describe);
    std::string text = "(nothing reported)";
    alia_value_sink const sink{
        .report =
            [](void* user_data, char const* name, alia_value const* v) {
                auto& text = *static_cast<std::string*>(user_data);
                if (name)
                    return;
                switch (v->kind)
                {
                    case ALIA_VALUE_BOOL:
                        text = v->data.b ? "true" : "false";
                        break;
                    case ALIA_VALUE_INT:
                        text = std::to_string(v->data.i);
                        break;
                    case ALIA_VALUE_UINT:
                        text = std::to_string(v->data.u);
                        break;
                    case ALIA_VALUE_SYMBOL:
                        text = "("
                             + std::string(
                                   v->data.text.chars, v->data.text.length)
                             + ")";
                        break;
                    case ALIA_VALUE_STRING:
                        text = "\""
                             + std::string(
                                   v->data.text.chars, v->data.text.length)
                             + "\"";
                        break;
                    default:
                        text = "(unexpected kind)";
                        break;
                }
            },
        .user_data = &text};
    type.describe(&value, &sink);
    return text;
}

} // namespace

// an object that gives all of its fields' flags and has a hook
struct flagged_object
{
    static constexpr alia_substrate_field_flags_t alia_field_flags
        = ALIA_SUBSTRATE_LIFETIME_ACTIVATION | ALIA_SUBSTRATE_REACTIVATED
        | ALIA_SUBSTRATE_ROLE_PRESENTATION | ALIA_SUBSTRATE_USES_ID;

    void
    alia_cache_cleared()
    {
    }
};

// what a traversal saw in a block of `visit_movable_content`
struct movable_content_visit
{
    int persist = 0;
    int cached = 0;
    alia_instance_id id{};
};

// Use an object with persistent and cached values, and report what they were.
// Then set them both to `value`.
static void
visit_movable_content(ui_context ctx, movable_content_visit& visit, int value)
{
    auto obj = use_object<discoverable_with_cache>(ctx);
    visit = {.persist = obj->persist, .cached = obj->cached, .id = obj.id};
    obj->persist = value;
    obj->cached = value;
}

TEST_CASE("keyed content moves between conditionals intact")
{
    // The content moves between two places, each in a conditional of its own.
    // Whichever way it moves, it has to survive the conditional that stops
    // taking its branch, whatever that conditional's policy is. The first time
    // that the content moves to a place, the place's branch is discovered, so
    // the refresh takes more than one pass.
    for (alia_substrate_retention_policy policy :
         {ALIA_SUBSTRATE_RETAIN_NONE,
          ALIA_SUBSTRATE_RETAIN_MODIFIED,
          ALIA_SUBSTRATE_RETAIN_ALL})
    {
        for (int first_place : {0, 1})
        {
            CAPTURE(int(policy));
            CAPTURE(first_place);

            substrate_fixture t;
            alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);
            alia_substrate_block_type_slot branch_slots[2] = {};
            alia_substrate_block_type_slot content_slot = {};
            movable_content_visit visit;

            auto run = [&](int place, int value) {
                traverse_until_complete(t, root_slot, [&](ui_context ctx) {
                    alia_kernel_context* kernel = alia_ctx_kernel(ctx);
                    alia_instance_id const space = use_id(ctx);
                    for (int i = 0; i != 2; ++i)
                    {
                        alia_substrate_conditional cond;
                        alia_substrate_begin_conditional(
                            kernel, &cond, policy, alia_substrate_site{});
                        if (place == i)
                        {
                            alia_substrate_take_branch(
                                kernel,
                                &cond,
                                0,
                                &branch_slots[i],
                                alia_substrate_site{});
                            key_scope(
                                ctx,
                                space,
                                ALIA_SUBSTRATE_RETAIN_NONE,
                                [&](auto* scope) {
                                    keyed_block(
                                        ctx,
                                        scope,
                                        alia_id_make_u32(1),
                                        &content_slot,
                                        [&] {
                                            visit_movable_content(
                                                ctx, visit, value);
                                        });
                                });
                        }
                        alia_substrate_end_conditional(kernel, &cond);
                    }
                });
            };

            run(first_place, 1);
            run(first_place, 2);
            CHECK(visit.persist == 1);
            alia_instance_id const id = visit.id;
            int place = first_place;
            for (int i = 2; i != 6; ++i)
            {
                place = 1 - place;
                run(place, i + 1);
                CHECK(visit.persist == i);
                CHECK(visit.cached == i);
                CHECK(visit.id.value == id.value);
            }

            t.cleanup_root_block();
        }
    }
}

TEST_CASE("keyed content moves between branches and cases intact")
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);
    alia_substrate_block_type_slot content_slot = {};
    movable_content_visit visit;

    // The content is in one of the branches of a chain or one of the cases of
    // a switch.
    auto run = [&](int place, int value) {
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            alia_instance_id const space = use_id(ctx);
            auto content = [&] {
                key_scope(
                    ctx, space, ALIA_SUBSTRATE_RETAIN_NONE, [&](auto* scope) {
                        keyed_block(
                            ctx,
                            scope,
                            alia_id_make_u32(1),
                            &content_slot,
                            [&] { visit_movable_content(ctx, visit, value); });
                    });
            };
            alia_if (place == 0)
            {
                content();
            }
            alia_else_if (place == 1)
            {
                content();
            }
            alia_switch(place)
            {
                alia_case(2):
                    content();
                    break;
                alia_case(3):
                    content();
                    break;
            }
        });
    };

    run(0, 1);
    int value = 1;
    for (int place : {1, 0, 2, 3, 2, 1, 3, 0})
    {
        CAPTURE(place);
        run(place, value + 1);
        CHECK(visit.persist == value);
        CHECK(visit.cached == value);
        ++value;
    }

    t.cleanup_root_block();
}

// Use one field, as a page of a router.
static void
small_page(ui_context ctx, int& visits)
{
    visits = ++*use_memory<int>(ctx);
}

// Use more fields than `small_page`, as another page of the same router.
static void
large_page(ui_context ctx, int& visits)
{
    use_id(ctx);
    use_memory<double>(ctx);
    visits = ++*use_memory<int>(ctx);
}

TEST_CASE("keyed_block takes a slot for content that's chosen at run time")
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    // Both pages go through the same call, and they have the same type, so
    // each one brings its own slot.
    struct page
    {
        void (*content)(ui_context, int&);
        alia_substrate_block_type_slot slot;
    };
    page pages[] = {{small_page, {}}, {large_page, {}}};
    int visits = 0;
    auto run = [&](int index) {
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            key_scope(
                ctx,
                ALIA_INSTANCE_ID_NONE,
                ALIA_SUBSTRATE_RETAIN_ALL,
                [&](auto* scope) {
                    page& p = pages[index];
                    keyed_block(
                        ctx, scope, alia_id_make_i32(index), &p.slot, [&] {
                            p.content(ctx, visits);
                        });
                });
        });
    };

    run(0);
    CHECK(visits == 1);
    run(1);
    CHECK(visits == 1);
    run(0);
    CHECK(visits == 2);
    run(1);
    CHECK(visits == 2);

    t.cleanup_root_block();
}

TEST_CASE("keyed_block takes a dynamic_block_type's slot")
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    // This stands in for a template that's loaded from data. Each field is
    // an integer, and the fields depend on the data.
    struct item_template
    {
        int version;
        std::vector<int> defaults;
        dynamic_block_type type{};
    };
    item_template current{.version = 1, .defaults = {1, 2}};

    std::vector<int> totals(3);
    auto run = [&] {
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            key_scope(
                ctx,
                ALIA_INSTANCE_ID_NONE,
                ALIA_SUBSTRATE_RETAIN_NONE,
                [&](auto* scope) {
                    for (int i = 0; i != int(totals.size()); ++i)
                    {
                        // The key includes the version, so that a new version
                        // gets new blocks.
                        alia_id_pair pair;
                        alia_id_view const key = alia_id_make_pair(
                            &pair,
                            alia_id_make_i32(i),
                            alia_id_make_i32(current.version));
                        keyed_block(ctx, scope, key, current.type.slot(), [&] {
                            totals[i] = 0;
                            for (int initial : current.defaults)
                            {
                                auto value = use_object<discoverable_int>(ctx);
                                if (value.is_new())
                                    value->value = initial + i;
                                totals[i] += value->value;
                            }
                        });
                    }
                });
        });
    };

    run();
    CHECK(totals == std::vector<int>{3, 5, 7});

    // Reloading the template replaces it (and its slot).
    current = item_template{.version = 2, .defaults = {10, 20, 30}};
    run();
    CHECK(totals == std::vector<int>{60, 63, 66});

    t.cleanup_root_block();
}

TEST_CASE("a block can hold a dynamic_block_type for its own content")
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);

    // The content's fields depend on the version, so each version gets a block
    // of its own, which holds the type that the content uses.
    int version = 1;
    int total = 0;
    auto show_content = [&](ui_context ctx) {
        total = 0;
        for (int i = 0; i != version; ++i)
            total += ++use_object<discoverable_int>(ctx)->value;
    };
    auto with_key_scope = [](ui_context ctx, int key, auto&& content) {
        key_scope(
            ctx,
            ALIA_INSTANCE_ID_NONE,
            ALIA_SUBSTRATE_RETAIN_NONE,
            [&](auto* scope) { content(scope, alia_id_make_i32(key)); });
    };
    auto run = [&] {
        traverse_until_complete(t, root_slot, [&](ui_context ctx) {
            with_key_scope(ctx, version, [&](auto* scope, alia_id_view key) {
                keyed_block(ctx, scope, key, [&] {
                    auto type = use_object<dynamic_block_type>(ctx);
                    with_key_scope(
                        ctx, 0, [&](auto* inner_scope, alia_id_view inner) {
                            keyed_block(
                                ctx, inner_scope, inner, type->slot(), [&] {
                                    show_content(ctx);
                                });
                        });
                });
            });
        });
    };
    run();
    CHECK(total == 1);
    run();
    CHECK(total == 2);
    version = 3;
    run();
    CHECK(total == 3);

    t.cleanup_root_block();
}

// Development builds report a key that's visited twice in one pass (which the
// ABI's tests cover), so this only checks other builds.
#if !ALIA_DEVELOPMENT

TEST_CASE("repeated keys get blocks of their own")
{
    substrate_fixture t;
    alia_substrate_block_type_slot root_slot = layout_slot(2048u, 16u);
    alia_general_allocator const allocator{
        .alloc = test_block_alloc,
        .free = test_block_free,
        .user_data = nullptr};

    // Each scope has a list of keys. Each visit reports the number of times
    // that its block has been visited.
    std::vector<int> visits;
    std::vector<alia_captured_id> paths;
    int deleted = -1;
    auto run_pass = [&](std::vector<std::vector<int>> const& lists,
                        bool refresh) {
        visits.clear();
        for (alia_captured_id& path : paths)
            alia_captured_id_release(&path, &allocator);
        paths.clear();
        t.reset_traversal(refresh);
        ui_context ctx = t.ctx;
        alia_kernel_context* kernel = alia_ctx_kernel(ctx);
        alia_substrate_begin_block(
            kernel, t.root_mount(), &root_slot, alia_substrate_site{});
        alia_instance_id const space = use_id(ctx);
        for (int i = 0; i != 2; ++i)
        {
            key_scope(ctx, space, ALIA_SUBSTRATE_RETAIN_ALL, [&](auto* scope) {
                for (int key : lists[i])
                {
                    keyed_block(ctx, scope, alia_id_make_i32(key), [&] {
                        auto count = use_memory<int>(ctx);
                        visits.push_back(++*count);
                        alia_captured_id path = alia_captured_id_null();
                        alia_captured_id_capture(
                            &path,
                            alia_substrate_path_for_object(kernel, &*count),
                            &allocator);
                        paths.push_back(path);
                    });
                }
            });
        }
        if (deleted >= 0)
        {
            alia_substrate_delete_key(
                kernel, space, alia_id_make_i32(deleted));
        }
        alia_substrate_end_block(kernel);
        alia_test_substrate_fixture_finish_traversal(t.fixture);
        bool const complete = !refresh || !as_refresh_event(*ctx).incomplete;
        if (refresh && complete)
        {
            alia_substrate_sweep_system(
                alia_test_substrate_fixture_system(t.fixture));
        }
        return complete;
    };
    auto run = [&](std::vector<std::vector<int>> const& lists) {
        while (!run_pass(lists, true))
            ;
    };
    using counts = std::vector<int>;

    // Discover the block's type first, so that the passes below don't have to
    // be repeated.
    run({{9}, {}});

    // Every visit has a block that lasts from pass to pass.
    run({{1, 2, 1, 1}, {1}});
    CHECK(visits == counts{1, 1, 1, 1, 1});
    run({{1, 2, 1, 1}, {1}});
    CHECK(visits == counts{2, 2, 2, 2, 2});
    run_pass({{1, 2, 1, 1}, {1}}, false);
    CHECK(visits == counts{3, 3, 3, 3, 3});

    // The blocks have different paths.
    for (size_t i = 0; i != paths.size(); ++i)
    {
        for (size_t j = 0; j != i; ++j)
            CHECK_FALSE(alia_id_equal(paths[i].view, paths[j].view));
    }

    // Visiting the key fewer times leaves blocks over, which are retained.
    run({{1, 2}, {}});
    CHECK(visits == counts{4, 4});
    run({{1, 2, 1}, {}});
    CHECK(visits == counts{5, 5, 4});

    // New occurrences start out fresh, and existing ones can be reordered.
    run({{2, 3, 3}, {1, 1}});
    CHECK(visits == counts{6, 1, 1, 6, 5});

    // Deleting a key covers all of its occurrences.
    deleted = 3;
    run({{2, 3, 3}, {1, 1}});
    CHECK(visits == counts{7, 2, 2, 7, 6});
    deleted = -1;
    run({{2}, {1, 1}});
    run({{2, 3, 3}, {1, 1}});
    CHECK(visits == counts{9, 1, 1, 9, 8});

    for (alia_captured_id& path : paths)
        alia_captured_id_release(&path, &allocator);
    t.cleanup_root_block();
}

#endif

TEST_CASE("C++ objects give the flags of their field types")
{
    // Hooks add their own lifecycle bits.
    CHECK(
        detail::object_field_type<flagged_object>.flags
        == (ALIA_SUBSTRATE_LIFETIME_ACTIVATION | ALIA_SUBSTRATE_REACTIVATED
            | ALIA_SUBSTRATE_CACHE_CLEARED | ALIA_SUBSTRATE_ROLE_PRESENTATION
            | ALIA_SUBSTRATE_USES_ID));

    // `use_cache` only replaces the lifetime and the role.
    CHECK(
        detail::cache_flags<flagged_object>()
        == (ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_REACTIVATED
            | ALIA_SUBSTRATE_ROLE_CACHE | ALIA_SUBSTRATE_USES_ID));

    // State with the block lifetime is the default.
    CHECK(
        detail::object_field_type<int>.flags
        == (ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_STATE));
}

TEST_CASE("C++ field types are named and described")
{
    CHECK(std::string(type_name<int>()) == "int");
    // The keywords that some compilers add before class names are left out.
    CHECK(std::string(type_name<named_thing>()).ends_with("named_thing"));
    CHECK(
        std::string(type_name<named_thing>()).find("struct")
        == std::string::npos);
    // Alia's own prefixes are left out, including in template arguments.
    CHECK(std::string(type_name<detail::state<int>>()) == "state<int>");
    CHECK(
        std::string(type_name<detail::state<alia_instance_id>>())
        == "state<instance_id>");
    // A type belongs to the module of its outermost type, so Alia's templates
    // are Alia's whatever they hold, and other types are the application's.
    CHECK(type_module<detail::state<int>>() == &alia_core_module);
    CHECK(type_module<detail::state<named_thing>>() == &alia_core_module);
    CHECK(type_module<alia_instance_id>() == &alia_core_module);
    CHECK(type_module<int>() == nullptr);
    CHECK(type_module<named_thing>() == nullptr);
    CHECK(
        detail::object_field_type<detail::state<int>>.module
        == &alia_core_module);
    CHECK(detail::object_field_type<int>.module == nullptr);

    // Objects of describable types are described.
    auto const& int_type = detail::object_field_type<int>;
    CHECK(std::string(int_type.name) == "int");
    CHECK(describe_with(int_type, 42) == "42");
    CHECK(describe_with(detail::object_field_type<bool>, true) == "true");
    CHECK(detail::object_field_type<named_thing>.describe == nullptr);

    // State describes its value, or that it has none.
    auto const& state_type = detail::object_field_type<detail::state<int>>;
    detail::state<int> state;
    CHECK(describe_with(state_type, state) == "(empty)");
    state.value = 7;
    state.revision = detail::state_has_value_bit;
    CHECK(describe_with(state_type, state) == "7");
    // State reports whether it's modified, so it hears about deactivation.
    CHECK(
        state_type.flags
        == (ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_DEACTIVATED
            | ALIA_SUBSTRATE_ROLE_STATE));

    // A cache is an object with the cache lifetime and role, which is
    // described as its value is.
    auto const& cache_type
        = detail::object_field_type<int, detail::cache_flags<int>()>;
    CHECK(std::string(cache_type.name) == "int");
    CHECK(describe_with(cache_type, 5) == "5");
    CHECK(
        cache_type.flags
        == (ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_ROLE_CACHE));

    // Raw memory is named but not described.
    CHECK(std::string(detail::memory_field_type<int>.name) == "int");
    CHECK(detail::memory_field_type<int>.describe == nullptr);
}
