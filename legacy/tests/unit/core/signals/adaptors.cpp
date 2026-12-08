#include <alia/core/signals/adaptors.hpp>

#include <map>
#include <type_traits>

#include <alia/core/actions/operators.hpp>
#include <alia/core/signals/basic.hpp>
#include <alia/core/signals/lambdas.hpp>
#include <alia/core/signals/operators.hpp>
#include <alia/core/signals/state.hpp>

#include <flow/testing.hpp>
#include <move_testing.hpp>
#include <traversal.hpp>

using namespace alia;

TEST_CASE("minimize_id_changes", "[signals][adaptors]")
{
    alia::test_system sys;
    initialize_test_system(sys, [](core_context) {});

    std::map<int, std::string> container;

    auto make_controller = [&](auto&& test_code) {
        return [&](core_context ctx) {
            auto unwrapped = direct(container)[value(2)];
            auto signal = minimize_id_changes(ctx, unwrapped);

            // Test various properties of the signal that should always be
            // true.
            typedef decltype(signal) signal_t;
            REQUIRE((std::is_same<signal_t::value_type, std::string>::value));
            REQUIRE(signal_is_readable<signal_t>::value);
            REQUIRE(signal_is_writable<signal_t>::value);
            REQUIRE(signal_has_value(signal));
            REQUIRE(signal_ready_to_write(signal));

            // Do custom tests for this pass.
            test_code(signal);
        };
    };

    captured_id signal_id;

    // Set an initial container value and check that our signal works.
    container = {{2, "a"}, {0, "b"}};
    do_traversal(sys, make_controller([&](auto signal) {
                     signal_id.capture(signal.value_id());
                     REQUIRE(read_signal(signal) == "a");
                 }));

    // If we update the outer container but don't touch the entry for the
    // signal that we're looking at, it shouldn't change the ID.
    container = {{2, "a"}, {0, "c"}};
    do_traversal(sys, make_controller([&](auto signal) {
                     REQUIRE(signal_id.matches(signal.value_id()));
                     REQUIRE(read_signal(signal) == "a");
                 }));

    // If we update the outer container but DO touch the entry for the
    // signal that we're looking at, it SHOULD change the ID.
    container = {{2, "b"}, {0, "c"}};
    do_traversal(sys, make_controller([&](auto signal) {
                     REQUIRE(!signal_id.matches(signal.value_id()));
                     signal_id.capture(signal.value_id());
                     REQUIRE(read_signal(signal) == "b");
                 }));

    // Test that we can successfully back through our signal.
    do_traversal(
        sys, make_controller([&](auto signal) { write_signal(signal, "d"); }));
    REQUIRE(container == (std::map<int, std::string>{{2, "d"}, {0, "c"}}));

    // Test that we observe our writes on the next pass.
    do_traversal(sys, make_controller([&](auto signal) {
                     REQUIRE(!signal_id.matches(signal.value_id()));
                     signal_id.capture(signal.value_id());
                     REQUIRE(read_signal(signal) == "d");
                 }));
}
