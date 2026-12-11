// This is the smallest complete Alia program, written in C. It opens a window
// (or, on the web, takes over the page) and shows a line of text.

#include <alia/abi/ui/text.h>
#include <alia/platform/app.h>

// Specify the UI. Alia calls this whenever it needs to know what the UI
// consists of.
static void
hello_world(void* user_data, alia_ui_context* ctx)
{
    (void) user_data;
    alia_text(
        ctx, ALIA_DEFAULT_LAYOUT, alia_text_literal("Hello, World!"), NULL);
}

int
main(void)
{
    alia_app_config config = {
        .inner = {.fn = hello_world},
        .title = "Hello World",
        .window_state = alia_window_state_make(480, 240),
    };
    return alia_app_run(&config);
}
