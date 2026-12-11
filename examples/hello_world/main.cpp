// This is the smallest complete Alia program. It opens a window (or, on the
// web, takes over the page) and shows a line of text.

#include <alia/platform/app.hpp>
#include <alia/ui/text.hpp>

using namespace alia;

// Specify the UI. Alia calls this whenever it needs to know what the UI
// consists of.
void
hello_world(ui_context ctx)
{
    text(ctx, "Hello, world!");
}

int
main()
{
    return run_app(
        hello_world,
        {.title = "Hello, world!",
         .window_state = alia_window_state_make(480, 240)});
}
