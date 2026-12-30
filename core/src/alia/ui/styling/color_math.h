#pragma once

// This is the color math that formulas are made of (see "Formula steps" in
// docs/design/style_model.md).

#include <alia/abi/base/color.h>

namespace alia { namespace style_math {

// `style_color` is a color in the form that formulas work with, which is Oklab
// with its lightness corrected near black. Oklab's own lightness is nearly
// flat there, so a step that's clear elsewhere would be invisible on a black
// surface. The correction is the `L_r` from Bjorn Ottosson's "Two new color
// spaces for color picking - Okhsv and Okhsl" (2021), and the result is
// sometimes called Oklrab.
struct style_color
{
    // corrected lightness, from 0 to 1
    float l;
    // position on the green-red and blue-yellow axes, as in Oklab - These can
    // be out of sRGB's reach. The chroma is only reduced when the color is
    // converted.
    float a;
    float b;
    float opacity;
};

inline bool
operator==(style_color const& x, style_color const& y)
{
    return x.l == y.l && x.a == y.a && x.b == y.b && x.opacity == y.opacity;
}

// CONVERSIONS

style_color
from_srgba8(alia_srgba8 c);

// Make an opaque color. `hue` is in degrees.
style_color
from_lch(float lightness, float chroma, float hue);

// Return `c` as it's drawn. If it isn't within the sRGB gamut, its chroma is
// reduced until it is.
alia_srgba8
to_srgba8(style_color const& c);

float
chroma_of(style_color const& c);

// Return the hue of `c` in degrees (from 0 to 360).
float
hue_of(style_color const& c);

// Return the contrast ratio (from 1 to 21) between `x` and `y` as they're
// drawn, ignoring their opacities.
float
contrast_between(style_color const& x, style_color const& y);

// OPERATIONS

// Move from `x` to `y` by the fraction `t`.
style_color
mix(style_color const& x, style_color const& y, float t);

// Return the color that `x` gives on top of `background`, which is opaque.
style_color
composite(style_color const& x, style_color const& background);

// Replace the lightness of `c`. (It's clamped.)
style_color
with_lightness(style_color const& c, float l);

// Move the lightness of `c` by `amount`, away from that of `from`. If there
// isn't enough room, move it the other way.
style_color
move_away(style_color const& c, style_color const& from, float amount);

// Move the lightness of `c` as far as it takes for it to be at least
// `distance` from that of `from`.
style_color
separate(style_color const& c, style_color const& from, float distance);

// Color `surface` with `accent`, where `t` is how far to go. This is a mix in
// Oklab in which the chromatic components (a and b) move faster than the
// lightness, so that small values of `t` already show the accent's hue. The
// result isn't more saturated than what it's made of (relative to what sRGB
// allows), so light and dark tints look equally strong.
style_color
tint(style_color const& surface, style_color const& accent, float t);

// Move the lightness of `c` as little as it takes for it to have a contrast
// ratio of at least `ratio` against `background`.
//
// This moves away from the background. If the ratio is out of reach on that
// side, the result is as far as it goes there, as long as that has a contrast
// ratio of at least `minimum`. Otherwise, this tries the other side.
//
style_color
ensure_contrast(
    style_color const& c,
    style_color const& background,
    float ratio,
    float minimum);

// Return the color for text on top of `c`. This is white if that has a
// contrast ratio of at least `threshold` against `c`. Otherwise, it's a
// near-black with a hint of the hue of `c`.
style_color
text_color_on(style_color const& c, float threshold);

}} // namespace alia::style_math
