// This is the smallest complete Alia program. It opens a window (or, on the
// web, takes over the page) and shows a line of text.

#include <alia/shell/app.h>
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
    static alia_app app;
    alia_app_config const config = {
        .inner
        = {[](void*, alia_ui_context* ctx) { hello_world(ui_context{ctx}); },
           nullptr},
        .title = "Hello, world!",
        .window_state = alia_window_state_make(480, 240),
    };
    return alia_app_run(&config, &app);
}
