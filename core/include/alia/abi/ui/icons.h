#ifndef ALIA_ABI_UI_ICONS_H
#define ALIA_ABI_UI_ICONS_H

#include <alia/abi/base/color.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/surface.h>
#include <alia/abi/ui/drawing/ids.h>
#include <alia/abi/ui/text.h>

#include <stdbool.h>
#include <stdint.h>

ALIA_EXTERN_C_BEGIN

// Icons are glyphs in icon typefaces, drawn through whichever text engine
// serves the surface that they land on.
//
// An icon typeface is one whose glyphs are designed on a square em (as in
// Material Symbols, Font Awesome, etc.), so an icon is drawn by filling a
// square with a glyph's em square. The size of the square is the font size,
// and no measurement is needed.

// glyph in an icon typeface
typedef struct alia_icon
{
    // typeface that contains the glyph
    alia_typeface_id typeface;
    // codepoint of the glyph within the typeface
    uint32_t codepoint;
} alia_icon;

// Draw `icon` so that its em square fills `box` (which should be square). The
// text engine uses the single draw part `id`. The icon's typeface must be
// served by an engine that serves the current kind of surface.
void
alia_draw_icon(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_icon icon,
    alia_box box,
    alia_srgba8 color);

// STANDARD ICONS
//
// The standard icons are the icons that the core's widgets use (e.g., the
// checkmark in a checkbox). They're identified by their meaning, and the app
// (or shell) maps each one to a glyph for each kind of surface, since each
// kind of surface is generally served by a different text engine. Widgets
// draw the glyph for the kind of surface that they're on.

// meanings of the standard icons
typedef uint32_t alia_standard_icon;
enum
{
    ALIA_STANDARD_ICON_CHECK = 0,
    ALIA_STANDARD_ICON_COUNT
};

// Set the glyph for the standard icon `which` on surfaces of `kind`. The
// glyph's typeface must be served by an engine that serves `kind`.
void
alia_standard_icon_set(
    alia_ui_system* ui,
    alia_surface_kind kind,
    alia_standard_icon which,
    alia_icon icon);

// Clear the glyph for the standard icon `which` on surfaces of `kind`.
void
alia_standard_icon_clear(
    alia_ui_system* ui, alia_surface_kind kind, alia_standard_icon which);

// Write the glyph for the standard icon `which` on surfaces of `kind` into
// `out`. Return false if there isn't one.
bool
alia_standard_icon_get(
    alia_ui_system const* ui,
    alia_surface_kind kind,
    alia_standard_icon which,
    alia_icon* out);

// Draw the glyph for the standard icon `which` on the current kind of surface
// (as `alia_draw_icon` does). Draw nothing if there isn't one.
void
alia_draw_standard_icon(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_standard_icon which,
    alia_box box,
    alia_srgba8 color);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_ICONS_H */
