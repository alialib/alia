#pragma once

#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/palette_generation.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/context.hpp>
#include <alia/platform/app.h>
#include <alia/ui/layout/flags.hpp>

// SHARED DEMO HELPERS - pre-resolved stock typography plus a thin text emitter
// Call `demo_setup_fonts` after `alia_app_create` (which sets up the stock text).

struct demo_fonts
{
    alia_resolved_font body_14;
    alia_resolved_font heading_14;
    alia_resolved_font heading_18;
};

// Get the demo fonts for the kind of surface that `ctx` is currently on.
// (Each kind of surface has its own text engine, so it has its own fonts.)
demo_fonts const&
demo_get_fonts(alia::ui_context ctx);

// Resolve the demo fonts from the shell's stock typefaces (sans for the body
// and bold sans for headings) for every kind of surface that has them.
void
demo_setup_fonts(alia_app* app);

// Resolve the demo fonts for surfaces of `kind` from the given typefaces (for
// apps that switch among typefaces). The sizes are multiplied by `scale`.
// Passing an invalid body typeface leaves `kind` without demo fonts.
void
demo_set_typefaces(
    alia_app* app,
    alia_surface_kind kind,
    alia_typeface_id body,
    alia_typeface_id heading,
    float scale);

// relative ink weight against the TEXT role (theme-relative strengthen/weaken)
enum demo_ink_weight
{
    DEMO_INK_MUTED = 0,
    DEMO_INK_BODY,
    DEMO_INK_EMPHASIS,
    DEMO_INK_STRONG,
};

// Resolve demo ink against the active palette.
alia_srgba8
demo_ink(alia::ui_context ctx, demo_ink_weight weight);

// page / raised / accent-wash fills for demo panels (opaque sRGB)
alia_srgb8
demo_surface(alia::ui_context ctx);
alia_srgb8
demo_raised(alia::ui_context ctx);
alia_srgb8
demo_accent_wash(alia::ui_context ctx);
alia_srgba8
demo_on_accent_wash(alia::ui_context ctx);

// Emit text with an already-resolved font (NULL => inherit the active font).
void
demo_text(
    alia::ui_context ctx,
    char const* text,
    alia_resolved_font const* font,
    alia_srgba8 color,
    alia::layout_flag_set flags = alia::NO_FLAGS);

static inline void
demo_text(
    alia::ui_context ctx,
    char const* text,
    alia_resolved_font const* font,
    demo_ink_weight weight,
    alia::layout_flag_set flags = alia::NO_FLAGS)
{
    demo_text(ctx, text, font, demo_ink(ctx, weight), flags);
}
