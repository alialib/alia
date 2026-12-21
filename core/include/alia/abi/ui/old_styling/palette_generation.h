#ifndef ALIA_ABI_UI_OLD_STYLING_PALETTE_GENERATION_H
#define ALIA_ABI_UI_OLD_STYLING_PALETTE_GENERATION_H

#include <alia/abi/base/color.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/old_styling/environment.h>

ALIA_EXTERN_C_BEGIN

// PALETTE SPECS
//
// A palette spec says what's known about a palette: any subset of its roles,
// each given whole or channel by channel, and the lightness mode that it
// should have. Completion (`alia_palette_complete`) fills in the rest. An
// empty spec completes to the default palette. (See "Palette specs" in
// docs/design/style_environment.md.)

// which OKLCH channels of a role a palette spec gives (ALIA_PALETTE_GIVEN_*)
typedef uint8_t alia_palette_channels;
enum
{
    ALIA_PALETTE_GIVEN_NONE = 0,
    ALIA_PALETTE_GIVEN_L = 1,
    ALIA_PALETTE_GIVEN_C = 2,
    ALIA_PALETTE_GIVEN_H = 4,
    ALIA_PALETTE_GIVEN_ALL = 7
};

// lightness mode that a palette spec asks for (ALIA_LIGHTNESS_HINT_*)
typedef uint8_t alia_lightness_hint;
enum
{
    // The mode comes from the given colors or, failing that, the default
    // (dark).
    ALIA_LIGHTNESS_HINT_NONE = 0,
    ALIA_LIGHTNESS_HINT_LIGHT = 1,
    ALIA_LIGHTNESS_HINT_DARK = 2
};

// `alia_palette_spec` describes a palette to complete. Initialize it with
// `alia_palette_spec_init`, then give it colors. It only covers the roles
// that Alia defines. An app sets its own roles on the palette itself.
typedef struct alia_palette_spec
{
    // colors given for each role - Only the channels in `given` are read.
    // Hue is in radians, as in `alia_oklch`.
    alia_oklch colors[ALIA_STYLE_COLOR_CORE_COUNT];
    // channels given for each role
    alia_palette_channels given[ALIA_STYLE_COLOR_CORE_COUNT];
    // lightness mode to use if the given colors don't decide it - If they do
    // and this disagrees, the colors win (and completion reports the palette
    // as inverted).
    alia_lightness_hint lightness;
} alia_palette_spec;

// problems that completion found in a palette spec (ALIA_PALETTE_PROBLEM_*)
//
// Only the given colors can cause these. The colors that completion chooses
// don't cause them on their own (and it moves an accent toward TEXT if it has
// to in order to give it 3:1 contrast). Completion always fills in every
// role, so a palette with problems is still usable, but a build step that
// bakes palettes should treat any problem as an error.
//
typedef uint8_t alia_palette_problems;
enum
{
    ALIA_PALETTE_PROBLEM_NONE = 0,
    // The given colors decide the lightness mode, and the hint disagrees.
    ALIA_PALETTE_PROBLEM_INVERTED = 1,
    // TEXT has less contrast against SURFACE than body text needs (4.5:1).
    ALIA_PALETTE_PROBLEM_LOW_TEXT_CONTRAST = 2,
    // PRIMARY has less contrast against SURFACE than the parts of controls
    // that identify them (e.g., focus rings) need (3:1).
    ALIA_PALETTE_PROBLEM_LOW_ACCENT_CONTRAST = 4
};

// Reset `spec` to give nothing.
void
alia_palette_spec_init(alia_palette_spec* spec);

// Give the channels `channels` of `color` for `role` in `spec`. Channels of
// `role` that were given before and aren't in `channels` stay given. `role`
// must be one that Alia defines (below `ALIA_STYLE_COLOR_CORE_COUNT`).
void
alia_palette_spec_give(
    alia_palette_spec* spec,
    alia_style_color_slot role,
    alia_oklch color,
    alia_palette_channels channels);

// Give all channels of `color` for `role` in `spec`.
void
alia_palette_spec_give_srgb(
    alia_palette_spec* spec, alia_style_color_slot role, alia_srgb8 color);

// Give roles in `spec` from a list of `count` colors whose roles aren't known
// (e.g., a row of colors copied from a palette tool). This guesses: the most
// chromatic colors become the accents (in order of chroma), and near-grays
// become SURFACE and TEXT. Which of two grays is the surface depends on
// `spec->lightness` (with no hint, the darker one is). Up to 8 colors are
// read.
void
alia_palette_spec_guess_roles(
    alia_palette_spec* spec, alia_srgb8 const* colors, int count);

// Complete the palette that `spec` describes into `out`, and return the
// problems found in `spec`. `spec` may be null, which is the same as an empty
// spec. Only the roles that Alia defines are written, so the app's own roles
// in `out` are left as they are.
alia_palette_problems
alia_palette_complete(alia_palette* out, alia_palette_spec const* spec);

// Shift SURFACE toward TEXT by `delta_l` (positive raises the surface). WELL
// and NEUTRAL keep their lightness offset from SURFACE. Accents and text
// stay absolute. Pass a negative `delta_l` to sink.
void
alia_palette_elevate(alia_palette* out, alia_palette const* in, float delta_l);

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_OLD_STYLING_PALETTE_GENERATION_H
