#include <alia/kernel/format.hpp>
#include <alia/kernel/signals/adaptors.hpp>
#include <alia/kernel/signals/basic.hpp>
#include <alia/kernel/text_buffer.hpp>

#include <alia/abi/kernel/events.h>
#include <alia/test/kernel/substrate_fixture.hpp>

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>
#include <string>

using namespace alia;
using namespace alia::test;

namespace {

// fixture that runs single passes over a root block
struct format_fixture
{
    substrate_fixture t;
    alia_substrate_block_type_slot slot = layout_slot(4096u, 16u, 0);
    alia_event input_event = {.category = ALIA_CATEGORY_INPUT};

    ~format_fixture()
    {
        t.cleanup_root_block();
    }

    // Run one pass of `content`, which is a refresh pass if `refresh` is set.
    template<class Content>
    void
    pass(bool refresh, Content&& content)
    {
        t.reset_traversal();
        if (!refresh)
        {
            t.storage.kernel.events->event = &input_event;
            t.storage.kernel.refresh = false;
        }
        alia_substrate_begin_block(
            alia_ctx_kernel(t.ctx),
            t.root_anchor(),
            &slot,
            alia_substrate_site{});
        content(t.ctx);
        alia_substrate_end_block(alia_ctx_kernel(t.ctx));
        if (refresh)
            t.advance_refresh();
    }
};

std::string
text_of(alia_text_input_signal text)
{
    return std::string(text.text, text.length);
}

} // namespace

TEST_CASE("format formats plain arguments")
{
    format_fixture f;
    alia_text_input_signal text;
    auto run = [&](int n, bool refresh = true) {
        f.pass(refresh, [&](ui_context ctx) {
            text = format(ctx, "{} of {:.1f}", n, 2.5);
        });
        return text;
    };

    auto const first = run(3);
    CHECK(text_of(first) == "3 of 2.5");
    auto const same = run(3);
    CHECK(alia_id_view_equal(first.value_id, same.value_id));
    auto const changed = run(4);
    CHECK(text_of(changed) == "4 of 2.5");
    CHECK(!alia_id_view_equal(first.value_id, changed.value_id));

    // Other passes keep the text from the last refresh.
    auto const input = run(5, false);
    CHECK(text_of(input) == "4 of 2.5");
}

TEST_CASE("format only reads signals when their value IDs change")
{
    format_fixture f;
    std::string name = "alpha";
    unsigned revision = 1;
    alia_text_input_signal text;
    auto run = [&]() {
        f.pass(true, [&](ui_context ctx) {
            text = format(ctx, "name: {}", ref_with_revision(name, revision));
        });
        return text;
    };

    CHECK(text_of(run()) == "name: alpha");
    // The value changes without its value ID, so the text doesn't change.
    name = "beta";
    CHECK(text_of(run()) == "name: alpha");
    ++revision;
    CHECK(text_of(run()) == "name: beta");
}

TEST_CASE("format accepts string literals as signals")
{
    format_fixture f;
    alia_text_input_signal text;
    f.pass(true, [&](ui_context ctx) {
        text = format(ctx, "{} {}", value("hello"), 7);
    });
    CHECK(text_of(text) == "hello 7");
}

TEST_CASE("format produces empty text when a signal has no value")
{
    format_fixture f;
    alia_text_input_signal text;
    f.pass(true, [&](ui_context ctx) {
        text = format(ctx, "value: {}", empty<int>());
    });
    CHECK(text_of(text) == "");
}

TEST_CASE("format follows a signal that gains and loses its value")
{
    format_fixture f;
    bool available = false;
    alia_text_input_signal text;
    auto run = [&]() {
        f.pass(true, [&](ui_context ctx) {
            text = format(ctx, "n = {}", mask(value(3), available));
        });
        return text;
    };

    CHECK(text_of(run()) == "");
    available = true;
    CHECK(text_of(run()) == "n = 3");
    available = false;
    CHECK(text_of(run()) == "");
}

TEST_CASE("format respects its capacity")
{
    format_fixture f;
    alia_text_input_signal text;
    f.pass(true, [&](ui_context ctx) { text = format<64>(ctx, "{:>40}", 1); });
    CHECK(text.length == 40);
}

TEST_CASE("as_text converts numbers")
{
    format_fixture f;
    alia_text_input_signal a, b, c, d, e;
    f.pass(true, [&](ui_context ctx) {
        a = as_text(ctx, 42);
        b = as_text(ctx, -7ll);
        c = as_text(ctx, 0.1);
        d = as_text(ctx, std::numeric_limits<std::uint64_t>::max());
        e = as_text(ctx, -std::numeric_limits<double>::denorm_min());
    });
    CHECK(text_of(a) == "42");
    CHECK(text_of(b) == "-7");
    CHECK(text_of(c) == "0.1");
    CHECK(text_of(d) == "18446744073709551615");
    CHECK(text_of(e) == "-5e-324");
}

TEST_CASE("as_text only rewrites its text when its input changes")
{
    format_fixture f;
    int n = 1;
    alia_text_input_signal text;
    auto run = [&](bool refresh = true) {
        f.pass(refresh, [&](ui_context ctx) { text = as_text(ctx, n); });
        return text;
    };

    auto const first = run();
    CHECK(text_of(first) == "1");
    CHECK(alia_id_view_equal(first.value_id, run().value_id));
    n = 2;
    // Other passes keep the text from the last refresh.
    CHECK(text_of(run(false)) == "1");
    auto const changed = run();
    CHECK(text_of(changed) == "2");
    CHECK(!alia_id_view_equal(first.value_id, changed.value_id));
}

TEST_CASE("as_text only reads signals when their value IDs change")
{
    format_fixture f;
    double x = 1.5;
    unsigned revision = 1;
    alia_text_input_signal text;
    auto run = [&]() {
        f.pass(true, [&](ui_context ctx) {
            text = as_text(ctx, ref_with_revision(x, revision));
        });
        return text;
    };

    CHECK(text_of(run()) == "1.5");
    x = 2.5;
    CHECK(text_of(run()) == "1.5");
    ++revision;
    CHECK(text_of(run()) == "2.5");
}

TEST_CASE("as_text distinguishes negative zero")
{
    format_fixture f;
    double x = 0.0;
    alia_text_input_signal text;
    auto run = [&]() {
        f.pass(true, [&](ui_context ctx) { text = as_text(ctx, x); });
        return text;
    };

    CHECK(text_of(run()) == "0");
    x = -0.0;
    CHECK(text_of(run()) == "-0");
}

TEST_CASE("as_text produces empty text when a signal has no value")
{
    format_fixture f;
    alia_text_input_signal text;
    f.pass(true, [&](ui_context ctx) { text = as_text(ctx, empty<int>()); });
    CHECK(text_of(text) == "");
}
