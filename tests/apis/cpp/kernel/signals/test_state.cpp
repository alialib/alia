#include <alia/kernel/signals/operators.hpp>
#include <alia/kernel/signals/state.hpp>

#include <alia/test/kernel/substrate_fixture.hpp>

#include <alia/test/kernel/effect_fixture.hpp>

#include <doctest/doctest.h>

#include <optional>
#include <source_location>

using namespace alia;
using namespace alia::operators;
using namespace alia::test;

TEST_CASE("state_binding write and clear")
{
    effect_fixture fx;
    detail::state<int> storage;

    auto s = state_binding(&storage);

    CHECK_FALSE(signal_has_value(s));
    CHECK(
        (static_cast<untyped_signal_base const&>(s).value_id_erased()
         == null_id()));

    write_signal(fx.ctx, s, 7);
    fx.run();
    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 7);
    CHECK(s.value_id() == storage.revision);
    uint32_t const first_id = s.value_id();

    write_signal(fx.ctx, s, 9);
    fx.run();
    CHECK(read_signal(s) == 9);
    uint32_t const second_id = s.value_id();
    CHECK(second_id != first_id);

    clear_signal(fx.ctx, s);
    fx.run();
    CHECK_FALSE(signal_has_value(s));
    // Each change gives the state a revision that it hasn't had before.
    CHECK(s.value_id() != first_id);
    CHECK(s.value_id() != second_id);
}

TEST_CASE(
    "state_binding durable_ref is pure; post_mutation_commit tracks changes")
{
    effect_fixture fx;
    detail::state<int> storage;

    auto s = state_binding(&storage);
    write_signal(fx.ctx, s, 4);
    fx.run();

    uint32_t const before = storage.revision;
    int& ref = s.durable_ref();
    CHECK(storage.revision == before);
    ref = 5;
    auto id = commit_signal_mutation(fx.ctx, s);
    CHECK(id);
    CHECK(*id != before);
    fx.run();
    CHECK(storage.revision == *id);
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
    detail::state<point> storage;
    auto s = state_binding(&storage);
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
        alia_ctx_kernel(t.ctx), t.root_mount(), &slot, alia_substrate_site{});
    {
        auto s = use_state(t.ctx, 42, site);
        CHECK(signal_has_value(s));
        CHECK(read_signal(s) == 42);
        write_signal(t.ctx, s, 100);
        t.run_effects();
        CHECK(read_signal(s) == 100);
    }
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));

    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), t.root_mount(), &slot, alia_substrate_site{});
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
    detail::state<int> storage;
    auto const cleanup = detail::object_cleanup<detail::state<int>>;

    // The state starts out waiting for its initial value.
    CHECK_FALSE(storage.has_value());
    CHECK_FALSE(storage.is_initialized());
    CHECK_FALSE(storage.is_modified());

    // Apply it, as `use_state` does.
    storage.value = 4;
    storage.revision |= detail::state_has_value_bit;
    CHECK(storage.has_value());
    CHECK(storage.is_initialized());
    CHECK_FALSE(storage.is_modified());
    CHECK_FALSE(cleanup(nullptr, &storage, ALIA_SUBSTRATE_DEACTIVATED));

    auto s = state_binding(&storage);
    write_signal(fx.ctx, s, 4);
    fx.run();
    // Writing counts as a change, even if it writes the same value.
    CHECK(storage.is_modified());
    CHECK(cleanup(nullptr, &storage, ALIA_SUBSTRATE_DEACTIVATED));
    // Only deactivation reports it.
    CHECK_FALSE(cleanup(nullptr, &storage, ALIA_SUBSTRATE_CACHE_CLEARED));

    // Clearing counts too, and it leaves the state initialized.
    clear_signal(fx.ctx, s);
    fx.run();
    CHECK_FALSE(storage.has_value());
    CHECK(storage.is_initialized());
    CHECK(storage.is_modified());
}

TEST_CASE("transient state goes back to waiting for its initial value")
{
    effect_fixture fx;
    detail::transient_state<int> storage;
    auto const cleanup = detail::object_cleanup<detail::transient_state<int>>;
    auto s = state_binding<int>(&storage);
    auto check_reset = [&] {
        uint32_t const before = storage.revision;
        CHECK_FALSE(cleanup(nullptr, &storage, ALIA_SUBSTRATE_DEACTIVATED));
        CHECK_FALSE(storage.has_value());
        CHECK_FALSE(storage.is_initialized());
        CHECK_FALSE(storage.is_modified());
        CHECK(storage.value == 0);
        // The count goes on from where it was.
        CHECK(storage.revision > before);
    };

    write_signal(fx.ctx, s, 4);
    fx.run();
    check_reset();

    clear_signal(fx.ctx, s);
    fx.run();
    check_reset();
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
        t.reset_traversal();
        alia_substrate_begin_block(
            alia_ctx_kernel(t.ctx),
            t.root_mount(),
            &slot,
            alia_substrate_site{});
        auto s = use_state(t.ctx, 42, site);
        alia_substrate_end_block(alia_ctx_kernel(t.ctx));
        return s;
    };
    auto deactivated_block_is_modified = [&]() {
        alia_test_substrate_fixture_finish_traversal(t.fixture);
        alia_substrate_deactivate_mount_point(system, t.root_mount());
        alia_substrate_block_info info;
        alia_substrate_get_block_info(system, t.root_mount()->block, &info);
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

TEST_CASE("use_transient_state starts over when its block is deactivated")
{
    substrate_fixture t;
    auto const site = std::source_location::current();
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    // Run a pass whose block holds a transient state, and return its value.
    // This records its value ID.
    uint32_t id = 0;
    auto run_pass = [&](std::optional<int> write = std::nullopt) {
        t.reset_traversal();
        alia_substrate_begin_block(
            alia_ctx_kernel(t.ctx),
            t.root_mount(),
            &slot,
            alia_substrate_site{});
        auto s = use_transient_state(t.ctx, 42, site);
        int const value = read_signal(s);
        id = s.value_id();
        if (write)
            write_signal(t.ctx, s, *write);
        alia_substrate_end_block(alia_ctx_kernel(t.ctx));
        alia_test_substrate_fixture_finish_traversal(t.fixture);
        t.run_effects();
        return value;
    };

    CHECK(run_pass(100) == 42);
    uint32_t const first_id = id;
    CHECK(run_pass() == 100);
    uint32_t const written_id = id;
    CHECK(written_id != first_id);

    // Deactivation resets the state, which doesn't count as modified, and the
    // next pass applies its initial value again.
    alia_substrate_deactivate_mount_point(system, t.root_mount());
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, t.root_mount()->block, &info);
    CHECK_FALSE(info.modified);
    CHECK(run_pass() == 42);
    // Its value ID is still one that it hasn't had before.
    CHECK(id != first_id);
    CHECK(id != written_id);

    t.cleanup_root_block();
}

// Run a pass whose block holds a state whose initial value is `initial` (or
// missing, if that's null), and return the state's value (or null if it has
// none). `use` is `use_state` or `use_transient_state`, and `act` is called
// with the state's binding.
template<class Use, class Act>
static std::optional<int>
run_initial_value_pass(
    substrate_fixture& t,
    alia_substrate_block_type_slot& slot,
    std::optional<int> initial,
    Use&& use,
    Act&& act)
{
    t.reset_traversal();
    alia_substrate_begin_block(
        alia_ctx_kernel(t.ctx), t.root_mount(), &slot, alia_substrate_site{});
    auto s = use(
        t.ctx,
        conditional(
            value(initial.has_value()),
            value(initial.value_or(0)),
            empty<int>()));
    std::optional<int> result;
    if (signal_has_value(s))
        result = read_signal(s);
    act(s);
    alia_substrate_end_block(alia_ctx_kernel(t.ctx));
    alia_test_substrate_fixture_finish_traversal(t.fixture);
    t.run_effects();
    return result;
}

TEST_CASE("use_state applies an initial value that arrives late")
{
    auto const use = [](kernel_context ctx, auto initial) {
        return use_state(ctx, initial);
    };
    auto const nothing = [](auto const&) {};

    // The state has no value until its initial value does, and later changes
    // to the initial value are ignored.
    {
        substrate_fixture t;
        alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
        auto run = [&](std::optional<int> initial) {
            return run_initial_value_pass(t, slot, initial, use, nothing);
        };
        CHECK(run(std::nullopt) == std::nullopt);
        CHECK(run(std::nullopt) == std::nullopt);
        CHECK(run(7) == 7);
        CHECK(run(8) == 7);
        CHECK(run(std::nullopt) == 7);

        // Getting its initial value late doesn't make the state modified.
        alia_substrate_system* system
            = alia_test_substrate_fixture_system(t.fixture);
        alia_substrate_deactivate_mount_point(system, t.root_mount());
        alia_substrate_block_info info;
        alia_substrate_get_block_info(system, t.root_mount()->block, &info);
        CHECK_FALSE(info.modified);
        t.cleanup_root_block();
    }

    // A write that comes first wins.
    {
        substrate_fixture t;
        alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
        run_initial_value_pass(t, slot, std::nullopt, use, [&](auto const& s) {
            write_signal(t.ctx, s, 3);
        });
        CHECK(run_initial_value_pass(t, slot, 7, use, nothing) == 3);
        t.cleanup_root_block();
    }

    // A state that's explicitly cleared stays empty.
    {
        substrate_fixture t;
        alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
        auto const clear = [&](auto const& s) { clear_signal(t.ctx, s); };
        CHECK(run_initial_value_pass(t, slot, 7, use, clear) == 7);
        CHECK(
            run_initial_value_pass(t, slot, 7, use, nothing) == std::nullopt);
        CHECK(
            run_initial_value_pass(t, slot, 7, use, nothing) == std::nullopt);
        t.cleanup_root_block();
    }
}

TEST_CASE("use_transient_state applies an initial value that arrives late")
{
    substrate_fixture t;
    alia_substrate_block_type_slot slot = layout_slot(1024u, 16u);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    auto const use = [](kernel_context ctx, auto initial) {
        return use_transient_state(ctx, initial);
    };
    auto const nothing = [](auto const&) {};
    auto const clear = [&](auto const& s) { clear_signal(t.ctx, s); };
    auto run = [&](std::optional<int> initial) {
        return run_initial_value_pass(t, slot, initial, use, nothing);
    };

    CHECK(run(std::nullopt) == std::nullopt);
    CHECK(run(7) == 7);
    CHECK(run(8) == 7);

    // After a deactivation, the state waits for its initial value again.
    alia_substrate_deactivate_mount_point(system, t.root_mount());
    CHECK(run(std::nullopt) == std::nullopt);
    CHECK(run(8) == 8);

    // An explicit clear lasts until the next deactivation.
    CHECK(run_initial_value_pass(t, slot, 8, use, clear) == 8);
    CHECK(run(9) == std::nullopt);
    alia_substrate_deactivate_mount_point(system, t.root_mount());
    CHECK(run(9) == 9);

    t.cleanup_root_block();
}
