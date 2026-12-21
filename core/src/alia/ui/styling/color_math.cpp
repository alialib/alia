#include <alia/ui/styling/color_math.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace alia { namespace style_math {

namespace {

// lowest contrast ratio that still counts as readable
float const readable_ratio = 3.f;

float
clamp01(float x)
{
    return std::clamp(x, 0.f, 1.f);
}

// Convert a lightness from Oklab to its corrected form. This is the "toe"
// function from Ottosson's post (see `style_color`).
float
corrected_lightness(float l)
{
    float const k1 = 0.206f;
    float const k2 = 0.03f;
    float const k3 = (1.f + k1) / (1.f + k2);
    float const x = k3 * l - k1;
    return 0.5f * (x + std::sqrt(x * x + 4.f * k2 * k3 * l));
}

// Do the reverse of `corrected_lightness`.
float
uncorrected_lightness(float l)
{
    float const k1 = 0.206f;
    float const k2 = 0.03f;
    float const k3 = (1.f + k1) / (1.f + k2);
    return l * (l + k1) / (k3 * (l + k2));
}

// Return `c` in Oklab, without its opacity.
alia_oklab
to_oklab(style_color const& c)
{
    return {uncorrected_lightness(clamp01(c.l)), c.a, c.b};
}

// Return the luminance of `c` as it's drawn (i.e., rounded to 8 bits).
float
drawn_luminance(style_color const& c)
{
    return alia_relative_luminance_srgb8(
        alia_srgb8_from_oklab(alia_oklab_clip_chroma_to_srgb(to_oklab(c))));
}

// Return how much of the chroma that fits in sRGB `c` has, from 0 to 1.
float
saturation_of(style_color const& c)
{
    float const chroma = chroma_of(c);
    if (chroma < 1e-6f)
        return 0.f;
    // No color in sRGB has a chroma this high.
    float const limit = 0.4f;
    float const available = chroma
                          * alia_oklab_srgb_chroma_scale(
                                to_oklab(c), std::max(limit / chroma, 1.f));
    // Hardly any chroma fits near black and white, so a trace of color there
    // doesn't count as saturated.
    return clamp01(chroma / std::max(available, 0.02f));
}

// Find the lightness (in Oklab) between `low` and `high` that gives a color
// the luminance `goal` if its other channels are `a` and `b`. There has to be
// one.
float
find_lightness(float goal, float a, float b, float low, float high)
{
    // The luminance of a gray is the cube of its lightness, and other colors
    // aren't far off. So start with that, and keep correcting it by how far
    // off it is.
    float l = std::clamp(std::cbrt(goal), low, high);
    for (int i = 0; i != 12; ++i)
    {
        alia_rgb const rgb
            = alia_rgb_from_oklab(alia_oklab_clip_chroma_to_srgb({l, a, b}));
        float const error = alia_relative_luminance_rgb(rgb) - goal;
        // This is well below what rounding to 8 bits does.
        if (std::abs(error) <= 0.0005f * goal + 1e-6f)
            break;
        (error > 0.f ? high : low) = l;
        float const next = l - error / (3.f * std::max(l * l, 1e-4f));
        l = next > low && next < high ? next : (low + high) / 2.f;
    }
    return l;
}

// Move `c` toward white (or black) until its contrast ratio against the
// luminance `background` is `ratio`. Return false if it can't be reached.
// `c` must not have enough contrast to begin with.
bool
reach_contrast(
    style_color& c, float background, float ratio, bool toward_white)
{
    float const goal = toward_white ? (background + 0.05f) * ratio - 0.05f
                                    : (background + 0.05f) / ratio - 0.05f;
    if (goal < 0.f || goal > 1.f)
        return false;
    float const start = uncorrected_lightness(clamp01(c.l));
    style_color result = with_lightness(
        c,
        corrected_lightness(
            toward_white ? find_lightness(goal, c.a, c.b, start, 1.f)
                         : find_lightness(goal, c.a, c.b, 0.f, start)));
    // Rounding to 8 bits can fall a little short, so go on in small steps
    // (of about a third of a level) until it's enough.
    for (int i = 0; i != 12; ++i)
    {
        if (alia_relative_luminance_ratio(drawn_luminance(result), background)
            >= ratio)
        {
            c = result;
            return true;
        }
        result = with_lightness(
            c, result.l + (toward_white ? 0.0012f : -0.0012f));
    }
    c = with_lightness(c, toward_white ? 1.f : 0.f);
    return true;
}

} // namespace

style_color
from_srgba8(alia_srgba8 c)
{
    alia_oklab const lab
        = alia_oklab_from_rgb(alia_rgb_from_srgb8({c.r, c.g, c.b}));
    return {corrected_lightness(lab.l), lab.a, lab.b, float(c.a) / 255.f};
}

style_color
from_lch(float lightness, float chroma, float hue)
{
    float const radians = hue * (std::numbers::pi_v<float> / 180.f);
    return {
        lightness,
        chroma * std::cos(radians),
        chroma * std::sin(radians),
        1.f};
}

alia_srgba8
to_srgba8(style_color const& c)
{
    return alia_srgba8_from_srgb8_alpha(
        alia_srgb8_from_oklab(alia_oklab_clip_chroma_to_srgb(to_oklab(c))),
        uint8_t(std::lround(clamp01(c.opacity) * 255.f)));
}

float
chroma_of(style_color const& c)
{
    return std::sqrt(c.a * c.a + c.b * c.b);
}

float
hue_of(style_color const& c)
{
    float const hue
        = std::atan2(c.b, c.a) * (180.f / std::numbers::pi_v<float>);
    return hue < 0.f ? hue + 360.f : hue;
}

float
contrast_between(style_color const& x, style_color const& y)
{
    return alia_relative_luminance_ratio(
        drawn_luminance(x), drawn_luminance(y));
}

style_color
mix(style_color const& x, style_color const& y, float t)
{
    return {
        x.l + (y.l - x.l) * t,
        x.a + (y.a - x.a) * t,
        x.b + (y.b - x.b) * t,
        x.opacity + (y.opacity - x.opacity) * t};
}

style_color
composite(style_color const& x, style_color const& background)
{
    style_color result = mix(background, x, clamp01(x.opacity));
    result.opacity = 1.f;
    return result;
}

style_color
with_lightness(style_color const& c, float l)
{
    return {clamp01(l), c.a, c.b, c.opacity};
}

style_color
move_away(style_color const& c, style_color const& from, float amount)
{
    float const step = c.l >= from.l ? amount : -amount;
    float const l = c.l + step;
    return with_lightness(c, l >= 0.f && l <= 1.f ? l : c.l - step);
}

style_color
separate(style_color const& c, style_color const& from, float distance)
{
    if (std::abs(c.l - from.l) >= distance - 1e-6f)
        return c;
    float const above = from.l + distance;
    float const below = from.l - distance;
    bool const goes_up = (c.l >= from.l && above <= 1.f) || below < 0.f;
    return with_lightness(c, goes_up ? above : below);
}

style_color
tint(style_color const& surface, style_color const& accent, float t)
{
    t = clamp01(t);
    float const rest = 1.f - t;
    float const rest2 = rest * rest;
    // a and b go by `1 - rest ^ 2.5`, and the lightness by `t`.
    float const color_t = 1.f - rest2 * std::sqrt(rest);
    style_color result = mix(surface, accent, color_t);
    result.l = surface.l + (accent.l - surface.l) * t;
    result.opacity = 1.f;

    float const limit = std::max(
        saturation_of(surface) * rest,
        saturation_of(accent) * (1.f - rest2 * rest2));
    float const saturation = saturation_of(result);
    if (saturation > limit)
    {
        result.a *= limit / saturation;
        result.b *= limit / saturation;
    }
    return result;
}

style_color
ensure_contrast(
    style_color const& c, style_color const& background, float ratio)
{
    float const background_luminance = drawn_luminance(background);
    auto const contrast_of = [&](style_color const& x) {
        return alia_relative_luminance_ratio(
            drawn_luminance(x), background_luminance);
    };
    if (contrast_of(c) >= ratio)
        return c;

    bool const is_lighter = c.l >= background.l;
    style_color result = c;
    if (reach_contrast(result, background_luminance, ratio, is_lighter))
        return result;
    style_color const extreme = with_lightness(c, is_lighter ? 1.f : 0.f);
    if (contrast_of(extreme) >= readable_ratio)
        return extreme;

    if (reach_contrast(result, background_luminance, ratio, !is_lighter))
        return result;
    // Neither side can reach it, so take the better one.
    style_color const opposite = with_lightness(c, is_lighter ? 0.f : 1.f);
    return contrast_of(opposite) > contrast_of(extreme) ? opposite : extreme;
}

style_color
text_color_on(style_color const& c)
{
    style_color const white = {1.f, 0.f, 0.f, 1.f};
    if (contrast_between(white, c) >= readable_ratio)
        return white;
    float const chroma = chroma_of(c);
    float const scale = chroma > 0.15f ? 0.03f / chroma : 0.2f;
    return {0.07f, c.a * scale, c.b * scale, 1.f};
}

}} // namespace alia::style_math
