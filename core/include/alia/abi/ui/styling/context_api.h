#ifndef ALIA_ABI_UI_STYLING_CONTEXT_API_H
#define ALIA_ABI_UI_STYLING_CONTEXT_API_H

#include <alia/abi/ui/context.h>
#include <alia/abi/ui/styling/color_program.h>
#include <alia/abi/ui/styling/environment.h>

ALIA_EXTERN_C_BEGIN

// Make `font` the active font until the matching pop.
void
alia_font_push(alia_ui_context* ctx, alia_resolved_font const* font);

// Restore the font from the matching push.
void
alia_font_pop(alia_ui_context* ctx);

// Return the active font.
// This requires that a font has already been set on the context.
static inline alia_resolved_font const*
alia_font_active(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx && alia_ctx_style(ctx)->text.font);
    return alia_ctx_style(ctx)->text.font;
}

// Make `color` the active text color until the matching pop.
void
alia_text_color_push(alia_ui_context* ctx, alia_srgba8 color);

// Restore the text color from the matching push.
void
alia_text_color_pop(alia_ui_context* ctx);

// Return the active text color.
static inline alia_srgba8
alia_text_color_active(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    return alia_ctx_style(ctx)->text.color;
}

// Make `selection` the active text selection setting until the matching
// pop. (See `alia_text_selection`.)
void
alia_text_selection_push(alia_ui_context* ctx, alia_text_selection selection);

// Restore the text selection setting from the matching push.
void
alia_text_selection_pop(alia_ui_context* ctx);

// Return the active text selection setting.
static inline alia_text_selection
alia_text_selection_active(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    return alia_ctx_style(ctx)->text.selection;
}

// Determine whether text with the style `style` is selectable. `style` may be
// NULL, in which case the active setting applies.
static inline bool
alia_text_is_selectable(alia_ui_context* ctx, alia_text_style const* style)
{
    alia_text_selection selection
        = style != NULL ? style->selection : ALIA_TEXT_SELECTION_AUTO;
    if (selection == ALIA_TEXT_SELECTION_AUTO)
        selection = alia_text_selection_active(ctx);
    return selection != ALIA_TEXT_SELECTION_NONE;
}

// Make `style` the active text style until the matching pop.
void
alia_text_style_push(alia_ui_context* ctx, alia_text_style style);

// Restore the text style from the matching push.
void
alia_text_style_pop(alia_ui_context* ctx);

// Return the active text style.
static inline alia_text_style
alia_text_style_active(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    return alia_ctx_style(ctx)->text;
}

// Make `spacing` the active spacing until the matching pop.
void
alia_spacing_push(alia_ui_context* ctx, float spacing);

// Restore the spacing from the matching push.
void
alia_spacing_pop(alia_ui_context* ctx);

// Return the active spacing, in logical px.
static inline float
alia_spacing_active(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    return alia_ctx_style(ctx)->spacing;
}

// Make `color` the active focus color until the matching pop.
void
alia_focus_color_push(alia_ui_context* ctx, alia_srgba8 color);

// Restore the focus color from the matching pop.
void
alia_focus_color_pop(alia_ui_context* ctx);

// Return the active focus color.
static inline alia_srgba8
alia_focus_color_active(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    return alia_ctx_style(ctx)->focus.color;
}

// Make `show` the active pointer-focus policy until the matching pop.
void
alia_focus_show_on_pointer_push(alia_ui_context* ctx, bool show);

// Restore the pointer-focus policy from the matching push.
void
alia_focus_show_on_pointer_pop(alia_ui_context* ctx);

// Return the active pointer-focus policy.
static inline bool
alia_focus_show_on_pointer_active(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    return alia_ctx_style(ctx)->focus.show_on_pointer;
}

// Make `ring` the active focus ring until the matching pop.
void
alia_focus_ring_push(alia_ui_context* ctx, alia_focus_ring ring);

// Restore the focus ring from the matching pop.
void
alia_focus_ring_pop(alia_ui_context* ctx);

// Return the active focus ring.
static inline alia_focus_ring
alia_focus_ring_active(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    return alia_ctx_style(ctx)->focus.ring;
}

// PALETTES
//
// The active palette is the one that color programs are resolved against
// within a pass. At the start of a pass, it's the root palette (the one in the
// style environment). Scoped palettes are pushed and popped like the other
// ambient style values.
//
// Each palette that's made active has a serial number that identifies its
// contents. Serial numbers come from a single counter in the UI system, so no
// two palettes share one. Checking whether the active palette has changed is
// therefore a single comparison. (See docs/design/style_environment.md.)
//
// Each palette scope (and style override) also has an environment serial
// number, which identifies everything that resolving a style reads (the
// palette, the style vars, the style defaults and the active overrides).
// Resolved styles are cached for each scope, and anything else that caches
// resolved colors can compare the environment serial number in the same way.
// (See docs/design/resolved_styles.md.)

// Make `palette` the active palette until the matching pop. `serial`
// identifies its contents. The palette isn't copied, so it must remain valid
// until the pop. This also resolves the active text and focus colors from the
// new palette. Note that this uses substrate memory (for the scope's
// environment serial number and resolved styles), so the usual substrate rules
// apply.
void
alia_palette_push(
    alia_ui_context* ctx, alia_palette const* palette, uint64_t serial);

// Restore the palette (and the text and focus colors) from the matching push.
void
alia_palette_pop(alia_ui_context* ctx);

// Return the active palette.
static inline alia_palette const*
alia_palette_active(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx && alia_ctx_style(ctx)->palette);
    return alia_ctx_style(ctx)->palette;
}

// Return the serial number of the active palette.
static inline uint64_t
alia_palette_active_serial(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    return alia_ctx_style(ctx)->palette_serial;
}

// Return the active environment serial number. This changes with each palette
// scope and style override.
static inline uint64_t
alia_style_environment_active_serial(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    return alia_ctx_style(ctx)->environment_serial;
}

// Return a new palette serial number. Call this whenever a palette that will
// be pushed changes. This is normally only done on refresh passes, since
// that's where derived palettes are updated.
uint64_t
alia_palette_new_serial(alia_ui_context* ctx);

// Make an elevated version of the active palette active until the matching
// `alia_palette_pop`. The elevated palette is made with `alia_palette_elevate`
// using `delta_l`. It's cached in the substrate and only recomputed (on
// refresh passes) when the active palette or `delta_l` changes.
void
alia_palette_push_elevated(alia_ui_context* ctx, float delta_l);

// Resolve the color program `ref` against the active palette and the style
// vars.
static inline alia_srgba8
alia_color_program_resolve_active(
    alia_ui_context* ctx,
    alia_color_program_step const* steps,
    alia_color_program_ref ref)
{
    alia_style_context const* style = alia_ctx_style(ctx);
    return alia_color_program_resolve(
        style->palette, style->environment->vars, steps, ref);
}

// Resolve the responsive color program `color` for `status` against the
// active palette and the style vars.
static inline alia_srgba8
alia_responsive_color_program_resolve_active(
    alia_ui_context* ctx,
    alia_color_program_step const* steps,
    alia_responsive_color_program const* color,
    uint8_t status)
{
    alia_style_context const* style = alia_ctx_style(ctx);
    return alia_responsive_color_program_resolve(
        style->palette, style->environment->vars, steps, color, status);
}

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_STYLING_CONTEXT_API_H */
