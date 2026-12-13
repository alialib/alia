#include <alia/kernel/signals/operators.hpp>

#include <alia/kernel/signals/basic.hpp>
#include <alia/kernel/signals/state.hpp>

#include <alia/test/kernel/effect_fixture.hpp>

#include <doctest/doctest.h>

#include <map>
#include <stdint.h>
#include <string>
#include <vector>

using namespace alia;
using namespace alia::test;
using namespace alia::operators;

namespace {

struct counting_bool
    : signal<counting_bool, bool, view_caps<signal_readable>, bool>
{
    counting_bool(int* count, bool value) : count_(count), value_(value)
    {
    }
    bool
    has_value() const override
    {
        return true;
    }
    bool const&
    read() const override
    {
        ++*count_;
        return value_;
    }
    void
    read_into(bool* dst) const override
    {
        ++*count_;
        *dst = value_;
    }
    bool
    value_id() const
    {
        return value_;
    }

 private:
    int* count_;
    bool value_;
};

} // namespace

TEST_CASE("basic signal operators")
{
    CHECK(signal_is_true(value(2) == value(2)));
    CHECK(signal_is_false(value(6) == value(2)));
    CHECK(signal_is_true(value(6) != value(2)));
    CHECK(signal_is_false(value(2) != value(2)));
    CHECK(signal_is_true(value(6) > value(2)));
    CHECK(signal_is_false(value(6) < value(2)));
    CHECK(signal_is_true(value(6) >= value(2)));
    CHECK(signal_is_true(value(2) >= value(2)));
    CHECK(signal_is_false(value(2) >= value(6)));
    CHECK(signal_is_true(value(2) < value(6)));
    CHECK(signal_is_false(value(6) < value(2)));
    CHECK(signal_is_true(value(2) <= value(6)));
    CHECK(signal_is_true(value(2) <= value(2)));
    CHECK(signal_is_false(value(6) <= value(2)));

    CHECK(signal_is_true(value(6) + value(2) == value(8)));
    CHECK(signal_is_true(value(6) - value(2) == value(4)));
    CHECK(signal_is_true(value(6) * value(2) == value(12)));
    CHECK(signal_is_true(value(6) / value(2) == value(3)));
    CHECK(signal_is_true(value(6) % value(2) == value(0)));
    CHECK(signal_is_true((value(6) ^ value(2)) == value(4)));
    CHECK(signal_is_true((value(6) & value(2)) == value(2)));
    CHECK(signal_is_true((value(6) | value(2)) == value(6)));
    CHECK(signal_is_true(value(6) << value(2) == value(24)));
    CHECK(signal_is_true(value(6) >> value(2) == value(1)));

    CHECK(signal_is_true(value(6) + 2 == value(8)));
    CHECK(signal_is_true(6 + value(2) == value(8)));
    CHECK(signal_is_true(value(6) + value(2) == 8));

    CHECK(signal_is_true(-value(2) == value(-2)));
    CHECK(signal_is_false(!(value(2) == value(2))));
}

TEST_CASE("signal &&")
{
    CHECK(signal_is_true(value(true) && value(true)));
    CHECK(signal_is_false(value(true) && value(false)));
    CHECK(signal_is_false(value(false) && value(true)));
    CHECK(signal_is_false(value(false) && value(false)));

    CHECK_FALSE(signal_has_value(empty<bool>() && empty<bool>()));
    CHECK_FALSE(signal_has_value(value(true) && empty<bool>()));
    CHECK_FALSE(signal_has_value(empty<bool>() && value(true)));
    CHECK(signal_is_false(value(false) && empty<bool>()));
    CHECK(signal_is_false(empty<bool>() && value(false)));

    int access_count = 0;
    CHECK(signal_is_false(value(false) && counting_bool(&access_count, true)));
    CHECK(access_count == 0);

    CHECK(
        ((value(true) && value(false)).value_id()
         != (value(true) && value(true)).value_id()));

    CHECK(signal_is_true(true && value(true)));
    CHECK(signal_is_true(value(true) && true));
    CHECK(signal_is_false(true && value(false)));
    CHECK(signal_is_false(value(false) && true));
}

TEST_CASE("signal ||")
{
    CHECK(signal_is_true(value(true) || value(true)));
    CHECK(signal_is_true(value(true) || value(false)));
    CHECK(signal_is_true(value(false) || value(true)));
    CHECK(signal_is_false(value(false) || value(false)));

    CHECK_FALSE(signal_has_value(empty<bool>() || empty<bool>()));
    CHECK_FALSE(signal_has_value(value(false) || empty<bool>()));
    CHECK_FALSE(signal_has_value(empty<bool>() || value(false)));
    CHECK(signal_is_true(value(true) || empty<bool>()));
    CHECK(signal_is_true(empty<bool>() || value(true)));

    int access_count = 0;
    CHECK(signal_is_true(value(true) || counting_bool(&access_count, false)));
    CHECK(access_count == 0);

    CHECK(
        ((value(false) || value(false)).value_id()
         != (value(true) || value(false)).value_id()));

    CHECK(signal_is_true(true || value(false)));
    CHECK(signal_is_true(value(false) || true));
    CHECK(signal_is_false(false || value(false)));
    CHECK(signal_is_false(value(false) || false));
}

TEST_CASE("conditional")
{
    bool condition = false;
    auto s = conditional(ref(condition), value(1), value(2));

    static_assert(view_signal<decltype(s)>);
    static_assert(!sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 2);
    condition = true;
    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 1);

    CHECK(
        (conditional(value(false), value(2), value(2)).value_id()
         == conditional(value(true), value(2), value(2)).value_id()));
}

TEST_CASE("non-boolean conditional")
{
    CHECK(
        signal_is_true(conditional(value(2), value(1), value(0)) == value(1)));
    CHECK(
        signal_is_true(conditional(value(0), value(1), value(0)) == value(0)));
}

TEST_CASE("conditional with different capabilities")
{
    bool condition = false;
    auto s = conditional(ref(condition), empty<int>(), value(2));

    static_assert(view_signal<decltype(s)>);
    static_assert(!sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 2);
    condition = true;
    CHECK_FALSE(signal_has_value(s));
}

TEST_CASE("conditional with empty condition")
{
    int x = 0, y = 1;
    auto s = conditional(empty<bool>(), ref(x), ref(y));
    CHECK_FALSE(signal_has_value(s));
    CHECK(
        (static_cast<untyped_signal_base const&>(s).value_id_erased()
         == null_id()));
    CHECK_FALSE(signal_ready_to_write(s));
}

TEST_CASE("writable conditional")
{
    effect_fixture fx;
    bool condition = false;
    int x = 1;
    int y = 2;
    auto s = conditional(ref(condition), ref(x), ref(y));

    static_assert(view_signal<decltype(s)>);
    static_assert(sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 2);
    condition = true;
    CHECK(read_signal(s) == 1);
    write_signal(fx.ctx, s, 4);
    fx.run();
    CHECK(x == 4);
    CHECK(y == 2);
    CHECK(read_signal(s) == 4);
    condition = false;
    write_signal(fx.ctx, s, 3);
    fx.run();
    CHECK(x == 4);
    CHECK(y == 3);
    CHECK(read_signal(s) == 3);
}

TEST_CASE("field signal")
{
    effect_fixture fx;
    struct foo
    {
        int x;
        std::string y;
    };

    state_storage<foo> storage;

    auto f_signal = make_state_binding(storage, fx.ctx);
    write_signal(fx.ctx, f_signal, foo{2, "1.5"});
    fx.run();

    auto x_signal = f_signal->*&foo::x;

    static_assert(std::same_as<decltype(x_signal)::value_type, int>);
    static_assert(view_signal<decltype(x_signal)>);
    static_assert(sink_signal<decltype(x_signal)>);

    CHECK(signal_has_value(x_signal));
    CHECK(read_signal(x_signal) == 2);
    CHECK(signal_ready_to_write(x_signal));
    auto original_x_id = x_signal.value_id();
    write_signal(fx.ctx, x_signal, 1);
    fx.run();
    CHECK(storage.value.x == 1);
    CHECK(read_signal(x_signal) == 1);
    CHECK((x_signal.value_id() != original_x_id));

    auto y_signal = alia_field(f_signal, y);

    static_assert(std::same_as<decltype(y_signal)::value_type, std::string>);
    static_assert(view_signal<decltype(y_signal)>);
    static_assert(sink_signal<decltype(y_signal)>);

    CHECK(
        (to_id_view(y_signal.value_id()) != to_id_view(x_signal.value_id())));
    CHECK(signal_has_value(y_signal));
    CHECK(read_signal(y_signal) == "1.5");
    CHECK(signal_ready_to_write(y_signal));
    write_signal(fx.ctx, y_signal, "0.5");
    fx.run();
    CHECK(storage.value.y == "0.5");
    CHECK(read_signal(y_signal) == "0.5");
}

TEST_CASE("read-only field signal")
{
    struct point
    {
        int x;
        int y;
    };

    auto s = value(point{3, 4})->*&point::x;

    static_assert(view_signal<decltype(s)>);
    static_assert(!sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 3);
}

TEST_CASE("empty field signal")
{
    struct foo
    {
        int x;
        std::string y;
    };

    auto s = empty<foo>()->*&foo::x;
    CHECK_FALSE(signal_has_value(s));
    CHECK(
        (static_cast<untyped_signal_base const&>(s).value_id_erased()
         == null_id()));
    CHECK_FALSE(signal_ready_to_write(s));
}

TEST_CASE("field signal with non-identifiable field")
{
    effect_fixture fx;
    struct inner
    {
        std::string name;
        int n;
    };
    struct outer
    {
        inner first;
        inner second;
    };

    static_assert(!identifiable<inner>);

    state_storage<outer> storage;

    auto s = make_state_binding(storage, fx.ctx);
    write_signal(fx.ctx, s, outer{{"a", 1}, {"b", 2}});
    fx.run();

    auto first = s->*&outer::first;
    auto second = alia_field(s, second);

    CHECK(signal_has_value(first));
    CHECK(read_signal(first).n == 1);
    CHECK((first.value_id() != second.value_id()));

    write_signal(fx.ctx, first, inner{"c", 3});
    fx.run();
    CHECK(storage.value.first.name == "c");
    CHECK(storage.value.first.n == 3);
    CHECK(read_signal(second).n == 2);
}

struct my_array
{
    int x[3] = {1, 2, 3};
    int&
    operator[](int i)
    {
        return x[i];
    }
    int const&
    operator[](int i) const
    {
        return x[i];
    }
};

struct my_const_array
{
    int x[3] = {1, 2, 3};
    int
    operator[](int i) const
    {
        return x[i];
    }
};

TEST_CASE("subscript metafunctions")
{
    static_assert(has_at_indexer<std::vector<int>, int>);
    static_assert(has_at_indexer<std::map<int, int>, int>);
    static_assert(has_at_indexer<std::vector<bool>, int>);
    static_assert(!has_at_indexer<my_array, int>);
    static_assert(!has_at_indexer<my_const_array, int>);

    static_assert(std::same_as<
                  subscript_result_type<std::vector<float>, int>::type,
                  float>);
    static_assert(std::same_as<
                  subscript_result_type<std::map<int, float>, int>::type,
                  float>);
    static_assert(std::same_as<
                  subscript_result_type<std::vector<bool>, int>::type,
                  bool>);
    static_assert(
        std::same_as<subscript_result_type<my_array, int>::type, int>);
    static_assert(
        std::same_as<subscript_result_type<my_const_array, int>::type, int>);

    static_assert(const_subscript_returns_reference<std::vector<int>, int>);
    static_assert(const_subscript_returns_reference<std::map<int, int>, int>);
    static_assert(!const_subscript_returns_reference<std::vector<bool>, int>);
    static_assert(const_subscript_returns_reference<my_array, int>);
    static_assert(!const_subscript_returns_reference<my_const_array, int>);
}

TEST_CASE("vector subscript")
{
    effect_fixture fx;
    std::vector<int> c{2, 0, 3};
    uint32_t revision = 0;
    auto c_signal = ref_with_revision(c, revision);
    auto s = c_signal[value(1)];

    static_assert(std::same_as<decltype(s)::value_type, int>);
    static_assert(view_signal<decltype(s)>);
    static_assert(sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 0);
    CHECK(signal_ready_to_write(s));
    auto original_id = s.value_id();
    write_signal(fx.ctx, s, 1);
    fx.run();
    CHECK((c == std::vector<int>{2, 1, 3}));
    CHECK((s.value_id() != original_id));

    auto t = c_signal[value(0)];
    CHECK((t.value_id() != s.value_id()));
}

TEST_CASE("read-only subscript")
{
    std::vector<int> const c{2, 0, 3};
    uint32_t const revision = 1;
    auto s = ref_with_revision(c, revision)[value(1)];

    static_assert(std::same_as<decltype(s)::value_type, int>);
    static_assert(view_signal<decltype(s)>);
    static_assert(!sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 0);
}

TEST_CASE("subscript with raw index")
{
    std::vector<int> const c{2, 0, 3};
    uint32_t const revision = 1;
    auto s = ref_with_revision(c, revision)[1];

    static_assert(std::same_as<decltype(s)::value_type, int>);
    static_assert(view_signal<decltype(s)>);
    static_assert(!sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 0);
}

TEST_CASE("vector<bool> subscript")
{
    effect_fixture fx;
    std::vector<bool> c{true, false, false};
    uint32_t revision = 0;
    auto s = ref_with_revision(c, revision)[value(1)];

    static_assert(std::same_as<decltype(s)::value_type, bool>);
    static_assert(view_signal<decltype(s)>);
    static_assert(sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == false);
    CHECK(signal_ready_to_write(s));
    write_signal(fx.ctx, s, true);
    fx.run();
    CHECK((c == std::vector<bool>{true, true, false}));
}

TEST_CASE("map subscript")
{
    effect_fixture fx;
    std::map<int, int> c{{2, 1}, {0, 3}};
    uint32_t revision = 0;
    auto s = ref_with_revision(c, revision)[value(2)];

    static_assert(std::same_as<decltype(s)::value_type, int>);
    static_assert(view_signal<decltype(s)>);
    static_assert(sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 1);
    CHECK(signal_ready_to_write(s));
    write_signal(fx.ctx, s, 7);
    fx.run();
    CHECK((c == std::map<int, int>{{2, 7}, {0, 3}}));
}

TEST_CASE("custom ref subscript")
{
    effect_fixture fx;
    my_array c;
    uint32_t revision = 0;
    auto s = ref_with_revision(c, revision)[value(2)];

    static_assert(std::same_as<decltype(s)::value_type, int>);
    static_assert(view_signal<decltype(s)>);
    static_assert(sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 3);
    CHECK(signal_ready_to_write(s));
    write_signal(fx.ctx, s, 4);
    fx.run();
    CHECK(c[2] == 4);
}

TEST_CASE("custom by-value subscript")
{
    my_const_array const c;
    uint32_t const revision = 1;
    auto s = ref_with_revision(c, revision)[value(2)];

    static_assert(std::same_as<decltype(s)::value_type, int>);
    static_assert(view_signal<decltype(s)>);
    static_assert(!sink_signal<decltype(s)>);

    CHECK(signal_has_value(s));
    CHECK(read_signal(s) == 3);
}

TEST_CASE("empty subscript")
{
    auto s = empty<std::map<int, int>>()[value(2)];
    CHECK_FALSE(signal_has_value(s));
    CHECK(
        (static_cast<untyped_signal_base const&>(s).value_id_erased()
         == null_id()));
}

TEST_CASE("subscript with non-identifiable element")
{
    effect_fixture fx;
    struct inner
    {
        std::string name;
        int n;
    };

    static_assert(!identifiable<inner>);

    std::vector<inner> c{{"a", 1}, {"b", 2}};
    uint32_t revision = 0;
    auto container = ref_with_revision(c, revision);
    auto first = container[0];
    auto second = container[1];

    CHECK(signal_has_value(first));
    CHECK(read_signal(first).n == 1);
    CHECK((first.value_id() != second.value_id()));

    write_signal(fx.ctx, first, inner{"c", 3});
    fx.run();
    CHECK(c[0].name == "c");
    CHECK(c[0].n == 3);
    CHECK(read_signal(second).n == 2);
}
