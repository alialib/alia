#include <alia/kernel/signals/operators.hpp>
#include <alia/kernel/signals/state.hpp>

#include <alia/test/kernel/substrate_fixture.hpp>

#include <alia/test/kernel/effect_fixture.hpp>

#include <doctest/doctest.h>

#include <source_location>

using namespace alia;
using namespace alia::operators;
using namespace alia::test;

TEST_CASE("state_binding write and clear")
{
    effect_fixture fx;
    state_storage<int> storage;

    auto s = make_state_binding(storage, fx.ctx);

    CHECK_FALSE(signal_has_value(s));
    CHECK(
        (static_cast<untyped_signal_base const&>(s).value_id_erased()
         == null_id()));

    write_signal(fx.ctx, s, 7);
    fx.run();
    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 7);
    CHECK(s.value_id() == storage.revision);
    CHECK(storage.revision == 3u);

    write_signal(fx.ctx, s, 9);
    fx.run();
    CHECK(read_signal(s) == 9);
    CHECK(storage.revision == 5u);

    clear_signal(fx.ctx, s);
    fx.run();
    CHECK_FALSE(signal_has_value(s));
    CHECK((storage.revision & 1u) == 0u);
}

TEST_CASE(
    "state_binding durable_ref is pure; post_mutation_commit tracks changes")
{
    effect_fixture fx;
    state_storage<int> storage;

    auto s = make_state_binding(storage, fx.ctx);
    write_signal(fx.ctx, s, 4);
    fx.run();

    uint32_t const before = storage.revision;
    int& ref = s.durable_ref();
    CHECK(storage.revision == before);
    ref = 5;
    auto id = commit_signal_mutation(fx.ctx, s);
    CHECK(id);
    CHECK(*id == before + 2u);
    fx.run();
    CHECK(storage.revision == before + 2u);
    CHECK(read_signal(s) == 5);
}

TEST_CASE("state field write mutates in place")
{
    effect_fixture fx;
    struct point
    {
        int x;
        int y;
    };
    state_storage<point> storage;
    auto s = make_state_binding(storage, fx.ctx);
    write_signal(fx.ctx, s, point{1, 2});
    fx.run();

    auto x = s->*&point::x;
    static_assert(signal_with<decltype(x), view_caps<signal_durable>>);
    static_assert(!signal_with<decltype(x), view_caps<signal_movable>>);

    point const* original = &storage.value;
    write_signal(fx.ctx, x, 9);
    fx.run();
    CHECK(&storage.value == original);
    CHECK(storage.value.x == 9);
    CHECK(storage.value.y == 2);
}

TEST_CASE("use_state persists across traversals")
{
    substrate_fixture t;
    // The passes are written out separately, so they pass the same site for
    // each use.
    auto const site = std::source_location::current();

    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), t.root_anchor(), &slot, alia_substrate_site{});
    {
        auto s = use_state(t.ctx, 42, site);
        CHECK(signal_has_value(s));
        CHECK(read_signal(s) == 42);
        write_signal(t.ctx, s, 100);
        t.run_effects();
        CHECK(read_signal(s) == 100);
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.advance_refresh();
    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), t.root_anchor(), &slot, alia_substrate_site{});
    {
        auto s = use_state(t.ctx, 42, site);
        CHECK(signal_has_value(s));
        CHECK(read_signal(s) == 100);
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.cleanup_root_block();
}

TEST_CASE("state is modified by changes, not by initialization")
{
    effect_fixture fx;
    state_storage<int> storage;
    auto const cleanup = detail::object_cleanup<state_storage<int>>;

    storage.initial_value_ref() = 4;
    CHECK(storage.has_value());
    CHECK_FALSE(storage.is_modified());
    CHECK_FALSE(cleanup(nullptr, &storage, ALIA_SUBSTRATE_DEACTIVATE));

    auto s = make_state_binding(storage, fx.ctx);
    write_signal(fx.ctx, s, 4);
    fx.run();
    // Writing counts as a change, even if it writes the same value.
    CHECK(storage.is_modified());
    CHECK(cleanup(nullptr, &storage, ALIA_SUBSTRATE_DEACTIVATE));
    // Only deactivation reports it.
    CHECK_FALSE(cleanup(nullptr, &storage, ALIA_SUBSTRATE_CLEAR_CACHE));
}

TEST_CASE("use_state reports modified state when its block is deactivated")
{
    substrate_fixture t;
    auto const site = std::source_location::current();
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    // Run a pass whose block holds a state, and return its binding.
    auto run_pass = [&]() {
        t.advance_refresh();
        t.reset_traversal();
        alia_substrate_begin_block(
            alia_ctx_kernel(t.ctx),
            t.root_anchor(),
            &slot,
            alia_substrate_site{});
        auto s = use_state(t.ctx, 42, site);
        alia_substrate_end_block(alia_ctx_kernel(t.ctx));
        return s;
    };
    auto deactivated_block_is_modified = [&]() {
        alia_test_substrate_fixture_finish_traversal(t.fixture);
        alia_substrate_deactivate_anchor(system, t.root_anchor());
        alia_substrate_block_info info;
        alia_substrate_get_block_info(system, t.root_anchor()->block, &info);
        return info.modified;
    };

    // Initializing the state doesn't modify it.
    run_pass();
    CHECK_FALSE(deactivated_block_is_modified());

    // Writing it does.
    auto s = run_pass();
    write_signal(t.ctx, s, 100);
    t.run_effects();
    CHECK(deactivated_block_is_modified());

    t.cleanup_root_block();
}
