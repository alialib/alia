// This is the demo program for the blog's template post. It shows how a post
// embeds several entries from one build and pulls code from marked regions.

#include <alia/kernel/actions/operators.hpp>
#include <alia/kernel/format.hpp>
#include <alia/kernel/signals/state.hpp>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library.hpp>
#include <alia/ui/text.hpp>

#include "entries.hpp"

using namespace alia;
using namespace alia::operators;

/// [greeting]
void
greeting(ui_context ctx)
{
    text(ctx, "Hello from the first entry!");
}
/// [greeting]

/// [counter]
void
counter(ui_context ctx)
{
    auto clicks = use_state(ctx, 0);
    row(ctx, [&] {
        button(ctx, "Click me", ++clicks);
        text(ctx, format(ctx, "Clicks: {}", clicks));
    });
}
/// [counter]

// the same counter, written against the C ABI (in counter.c)
extern "C" void
counter_in_c(void* user_data, alia_ui_context* ctx);

void
c_counter(ui_context ctx)
{
    counter_in_c(nullptr, ctx);
}

int
main(int argc, char** argv)
{
    return blog::run_entries(
        argc,
        argv,
        {
            {"greeting", greeting, "Greeting"},
            {"counter", counter, "Counter"},
            {"counter-c", c_counter, "Counter (C)"},
            {.name = "counter-substrate",
             .component = BLOG_COMPONENT(counter),
             .title = "Counter, with its substrate",
             .substrate = true},
            {.name = "counter-c-substrate",
             .component = BLOG_COMPONENT(c_counter),
             .title = "Counter (C), with its substrate",
             .substrate = true},
        },
        {.title = "Template Post"});
}
