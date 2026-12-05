// This is the smallest complete Alia program. It opens a window (or, on the
// web, takes over the page) and shows a line of text.

#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/styling/palette_generation.h>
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
        .shell = {.draw_foundation_underlay = true},
        .frame
        = {[](void* app) {
               alia_app_shell_frame(alia_app_ui((alia_app*) app));
           },
           &app},
        .title = "Hello, world!",
        .window_state = alia_window_state_make(480, 240),
    };
    if (alia_app_init(&config, &app) != 0)
        return 1;
    if (!alia_app_setup_stock_text(&app))
        return 1;
    alia_palette_recipe const recipe = alia_palette_recipe_default();
    alia_palette palette
        = alia_ui_style_environment(alia_app_ui(&app))->palette;
    alia_palette_generate(&palette, &recipe, ALIA_UI_DARK_MODE);
    alia_ui_set_palette(alia_app_ui(&app), &palette);
    alia_app_run_loop(&config, &app);
#ifndef __EMSCRIPTEN__
    alia_app_destroy(&app);
#endif
    return 0;
}
