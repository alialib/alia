// This is a program that uses a font of its own. It shows some text in that
// font, along with a widget that uses one of Alia's icons.

#include <alia/kernel/signals/state.hpp>
#include <alia/platform/app.hpp>
#include <alia/ui/library.hpp>
#include <alia/ui/text.hpp>

// This is generated from the project's font manifests.
#include "example_fonts.h"

using namespace alia;

void
custom_fonts(ui_context ctx)
{
    text(ctx, "This text is in Source Sans 3.");

    auto checked = use_state(ctx, true);
    checkbox(ctx, checked, "The check mark is one of Alia's icons.");
}

int
main()
{
    return run_app(
        custom_fonts,
        {.fonts = &example_fonts,
         .title = "Custom Fonts",
         .window_state = alia_window_state_make(480, 240)});
}
