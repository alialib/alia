#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/palette_generation.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

static inline float
alia_deg_to_rad(float degrees)
{
    return degrees * std::numbers::pi_v<float> / 180.0f;
}

static inline float
clamp01(float x)
{
    if (x < 0.f)
        return 0.f;
    if (x > 1.f)
        return 1.f;
    return x;
}

static inline float
lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

static inline float
shortest_hue_delta(float a, float b)
{
    float const pi = std::numbers::pi_v<float>;
    float delta = b - a;
    if (delta > pi)
        delta -= 2.f * pi;
    else if (delta < -pi)
        delta += 2.f * pi;
    return delta;
}

// Return true when chroma is low relative to typical accents.
static inline bool
is_neutralish(alia_oklch c)
{
    return c.c < 0.045f;
}

// Return the WCAG contrast ratio between `a` and `b` (as they're displayed,
// i.e., clipped to sRGB).
static float
contrast_ratio(alia_oklch a, alia_oklch b)
{
    return alia_relative_luminance_ratio(
        alia_relative_luminance_srgb8(alia_srgb8_from_unclamped_oklch(a)),
        alia_relative_luminance_srgb8(alia_srgb8_from_unclamped_oklch(b)));
}

namespace {

// the defaults that completion falls back on when a spec doesn't give a color
// that they affect

// accent hue (degrees) and chroma
constexpr float k_default_hue = 262.f;
constexpr float k_default_chroma = 0.125f;

// lightness poles of the page and the ink in each mode - The default page sits
// `k_page_position` of the way from mid-gray to its pole, and the default ink
// sits `k_ink_position` of the way from the page to its pole. The dark page
// pole is further from black than the light one is from white, so that the
// default page sits about as far below a typical web page in dark mode as it
// does in light mode.
constexpr float k_dark_page_pole = 0.23f;
constexpr float k_light_page_pole = 0.98f;
constexpr float k_dark_ink_pole = 0.96f;
constexpr float k_light_ink_pole = 0.12f;
constexpr float k_page_position = 0.92f;
constexpr float k_ink_position = 0.85f;

// hue offset (degrees) of the secondary and tertiary accents from the primary
constexpr float k_accent_hue_spacing = 35.f;

// hue (degrees) of the red that DANGER defaults to and that guessing prefers
// for it
constexpr float k_danger_hue = 25.f;

// the thresholds behind `ALIA_PALETTE_PROBLEM_*` - These are WCAG's minimums
// for body text (4.5:1) and for the parts of controls (including focus
// indicators) that identify them (3:1).
constexpr float k_min_text_contrast = 4.5f;
constexpr float k_min_accent_contrast = 3.f;

// margin that completion adds to `k_min_accent_contrast` when it moves an
// accent to meet it - This keeps floating-point noise from failing the check.
constexpr float k_accent_contrast_margin = 0.01f;

// Return whether `spec` gives all of `channels` for `role`.
bool
gives(alia_palette_spec const& spec, int role, alia_palette_channels channels)
{
    return (spec.given[role] & channels) == channels;
}

// Return `fallback` with the channels that `spec` gives for `role` replaced.
alia_oklch
with_given(alia_palette_spec const& spec, int role, alia_oklch fallback)
{
    alia_palette_channels const given = spec.given[role];
    alia_oklch const& color = spec.colors[role];
    if (given & ALIA_PALETTE_GIVEN_L)
        fallback.l = color.l;
    if (given & ALIA_PALETTE_GIVEN_C)
        fallback.c = color.c;
    if (given & ALIA_PALETTE_GIVEN_H)
        fallback.h = color.h;
    return fallback;
}

// Return `color` with its lightness moved toward `text_l` far enough that it
// has the contrast that accents need against `surface`. If it already has
// that contrast, return it unchanged. If even `text_l` doesn't give it that
// contrast, return it at `text_l`.
alia_oklch
hold_accent_contrast(alia_oklch color, alia_oklch surface, float text_l)
{
    if (contrast_ratio(color, surface) >= k_min_accent_contrast)
        return color;
    float const target = k_min_accent_contrast + k_accent_contrast_margin;
    // Bisect between the current lightness (which fails) and the text's
    // lightness, keeping `passing` on the side that passes.
    float failing = color.l;
    float passing = text_l;
    for (int i = 0; i < 24; ++i)
    {
        float const mid = (failing + passing) * 0.5f;
        alia_oklch probe = color;
        probe.l = mid;
        if (contrast_ratio(probe, surface) >= target)
            passing = mid;
        else
            failing = mid;
    }
    color.l = passing;
    return color;
}

// Decide whether the palette that `spec` describes is dark, and report a
// conflict with its hint in `problems`. The lightness of SURFACE and TEXT
// decide it when they're given (both, or either one relative to mid-gray).
// Otherwise, the hint decides it, and without a hint, it's dark.
bool
decide_dark(alia_palette_spec const& spec, alia_palette_problems& problems)
{
    bool const surface_given
        = gives(spec, ALIA_STYLE_COLOR_SURFACE, ALIA_PALETTE_GIVEN_L);
    bool const text_given
        = gives(spec, ALIA_STYLE_COLOR_TEXT, ALIA_PALETTE_GIVEN_L);
    float const surface_l = spec.colors[ALIA_STYLE_COLOR_SURFACE].l;
    float const text_l = spec.colors[ALIA_STYLE_COLOR_TEXT].l;

    if (!surface_given && !text_given)
        return spec.lightness != ALIA_LIGHTNESS_HINT_LIGHT;

    bool dark;
    if (surface_given && text_given)
        dark = text_l > surface_l;
    else if (surface_given)
        dark = surface_l < 0.5f;
    else
        dark = text_l > 0.5f;

    if ((spec.lightness == ALIA_LIGHTNESS_HINT_LIGHT && dark)
        || (spec.lightness == ALIA_LIGHTNESS_HINT_DARK && !dark))
    {
        problems |= ALIA_PALETTE_PROBLEM_INVERTED;
    }
    return dark;
}

} // namespace

extern "C" {

void
alia_palette_spec_init(alia_palette_spec* spec)
{
    ALIA_ASSERT(spec);
    std::memset(spec, 0, sizeof(*spec));
}

void
alia_palette_spec_give(
    alia_palette_spec* spec,
    alia_style_color_slot role,
    alia_oklch color,
    alia_palette_channels channels)
{
    ALIA_ASSERT(spec);
    ALIA_ASSERT(role < ALIA_STYLE_COLOR_CORE_COUNT);
    alia_oklch& stored = spec->colors[role];
    if (channels & ALIA_PALETTE_GIVEN_L)
        stored.l = color.l;
    if (channels & ALIA_PALETTE_GIVEN_C)
        stored.c = color.c;
    if (channels & ALIA_PALETTE_GIVEN_H)
        stored.h = color.h;
    spec->given[role] |= channels & ALIA_PALETTE_GIVEN_ALL;
}

void
alia_palette_spec_give_srgb(
    alia_palette_spec* spec, alia_style_color_slot role, alia_srgb8 color)
{
    alia_palette_spec_give(
        spec, role, alia_oklch_from_srgb8(color), ALIA_PALETTE_GIVEN_ALL);
}

void
alia_palette_spec_guess_roles(
    alia_palette_spec* spec, alia_srgb8 const* colors, int count)
{
    ALIA_ASSERT(spec);
    ALIA_ASSERT(colors || count <= 0);
    if (count <= 0)
        return;

    constexpr int k_max = 8;
    if (count > k_max)
        count = k_max;

    alia_oklch accents[k_max];
    int n_accent = 0;
    alia_oklch neutrals[k_max];
    int n_neutral = 0;
    for (int i = 0; i < count; ++i)
    {
        alia_oklch const color = alia_oklch_from_srgb8(colors[i]);
        if (is_neutralish(color))
            neutrals[n_neutral++] = color;
        else
            accents[n_accent++] = color;
    }
    // Colors with equal chroma keep the order they were given in.
    std::stable_sort(
        accents,
        accents + n_accent,
        [](alia_oklch const& a, alia_oklch const& b) { return a.c > b.c; });

    // If everything is near-gray, the one closest to mid-gray becomes a quiet
    // primary.
    if (n_accent == 0)
    {
        accents[0] = neutrals[0];
        for (int i = 1; i < n_neutral; ++i)
        {
            if (std::fabs(neutrals[i].l - 0.5f)
                < std::fabs(accents[0].l - 0.5f))
            {
                accents[0] = neutrals[i];
            }
        }
        n_accent = 1;
    }

    alia_palette_spec_give(
        spec, ALIA_STYLE_COLOR_PRIMARY, accents[0], ALIA_PALETTE_GIVEN_ALL);
    if (n_accent >= 2)
    {
        alia_palette_spec_give(
            spec,
            ALIA_STYLE_COLOR_SECONDARY,
            accents[1],
            ALIA_PALETTE_GIVEN_ALL);
    }
    if (n_accent >= 3)
    {
        alia_palette_spec_give(
            spec,
            ALIA_STYLE_COLOR_TERTIARY,
            accents[2],
            ALIA_PALETTE_GIVEN_ALL);
    }

    // A leftover accent becomes DANGER, preferring one that's near red. With
    // none left, completion makes one.
    if (n_accent >= 4)
    {
        float const red = alia_deg_to_rad(k_danger_hue);
        int danger = 3;
        for (int i = 3; i < n_accent; ++i)
        {
            if (std::fabs(shortest_hue_delta(accents[i].h, red))
                < alia_deg_to_rad(35.f))
            {
                danger = i;
                break;
            }
        }
        alia_palette_spec_give(
            spec,
            ALIA_STYLE_COLOR_DANGER,
            accents[danger],
            ALIA_PALETTE_GIVEN_ALL);
    }

    bool const dark = spec->lightness != ALIA_LIGHTNESS_HINT_LIGHT;
    if (n_neutral >= 2)
    {
        // The darkest and lightest grays become the page and the ink.
        alia_oklch darkest = neutrals[0];
        alia_oklch lightest = neutrals[0];
        for (int i = 1; i < n_neutral; ++i)
        {
            if (neutrals[i].l < darkest.l)
                darkest = neutrals[i];
            if (neutrals[i].l > lightest.l)
                lightest = neutrals[i];
        }
        alia_palette_spec_give(
            spec,
            ALIA_STYLE_COLOR_SURFACE,
            dark ? darkest : lightest,
            ALIA_PALETTE_GIVEN_ALL);
        alia_palette_spec_give(
            spec,
            ALIA_STYLE_COLOR_TEXT,
            dark ? lightest : darkest,
            ALIA_PALETTE_GIVEN_ALL);
    }
    else if (n_neutral == 1)
    {
        // A single gray tints the page and the ink, and it sets the page's
        // lightness if it's on the page's side of mid-gray.
        alia_oklch const gray = neutrals[0];
        alia_palette_channels const tint
            = ALIA_PALETTE_GIVEN_C | ALIA_PALETTE_GIVEN_H;
        bool const page_side = dark ? gray.l < 0.5f : gray.l > 0.5f;
        alia_palette_spec_give(
            spec,
            ALIA_STYLE_COLOR_SURFACE,
            gray,
            page_side ? ALIA_PALETTE_GIVEN_ALL : tint);
        alia_palette_spec_give(spec, ALIA_STYLE_COLOR_TEXT, gray, tint);
    }
}

alia_palette_problems
alia_palette_complete(alia_palette* out, alia_palette_spec const* spec)
{
    ALIA_ASSERT(out);
    alia_palette_spec empty;
    if (!spec)
    {
        alia_palette_spec_init(&empty);
        spec = &empty;
    }
    alia_palette_spec const& s = *spec;

    alia_palette_problems problems = ALIA_PALETTE_PROBLEM_NONE;
    bool const dark = decide_dark(s, problems);

    // The accent's hue and chroma are the primary's.
    alia_oklch const accent = with_given(
        s,
        ALIA_STYLE_COLOR_PRIMARY,
        {0.f, k_default_chroma, alia_deg_to_rad(k_default_hue)});
    float const h = accent.h;
    float const c = accent.c < 0.f ? 0.f : accent.c;

    // The grays (the surface, the well, the neutral and the text) all carry
    // the same faint tint, which is the surface's if it's given and a trace
    // of the accent otherwise.
    alia_oklch const tint
        = with_given(s, ALIA_STYLE_COLOR_SURFACE, {0.f, c * 0.08f, h});

    float const page_pole = dark ? k_dark_page_pole : k_light_page_pole;
    float const ink_pole = dark ? k_dark_ink_pole : k_light_ink_pole;
    alia_oklch const surface = with_given(
        s,
        ALIA_STYLE_COLOR_SURFACE,
        {lerp(0.5f, page_pole, k_page_position), tint.c, tint.h});
    alia_oklch const text = with_given(
        s,
        ALIA_STYLE_COLOR_TEXT,
        {lerp(surface.l, ink_pole, k_ink_position), tint.c, tint.h});

    // Everything else sits somewhere between the page and the ink.
    auto between = [&](float t) { return lerp(surface.l, text.l, t); };
    auto complete = [&](int role, alia_oklch fallback) {
        out->colors[role] = with_given(s, role, fallback);
    };
    // An accent whose lightness isn't given starts at its default position
    // and moves toward the text if it needs to in order to have 3:1 contrast
    // against the page. (The default positions already have it for the
    // default hue and chroma, but not for every hue and chroma.) An accent
    // whose lightness is given keeps it, and if that's PRIMARY's, the problem
    // is reported below.
    auto complete_accent = [&](int role, alia_oklch fallback) {
        complete(role, fallback);
        if (!gives(s, role, ALIA_PALETTE_GIVEN_L))
        {
            out->colors[role]
                = hold_accent_contrast(out->colors[role], surface, text.l);
        }
    };
    float const spacing = alia_deg_to_rad(k_accent_hue_spacing);
    out->colors[ALIA_STYLE_COLOR_SURFACE] = surface;
    out->colors[ALIA_STYLE_COLOR_TEXT] = text;
    complete(ALIA_STYLE_COLOR_WELL, {between(0.12f), tint.c, tint.h});
    complete(ALIA_STYLE_COLOR_NEUTRAL, {between(0.35f), tint.c, tint.h});
    // In light mode, the primary's default position is far enough toward the
    // text to have 3:1 contrast against the default page (with a little
    // margin) for the default hue and chroma.
    complete_accent(
        ALIA_STYLE_COLOR_PRIMARY, {between(dark ? 0.72f : 0.46f), c, h});
    complete(ALIA_STYLE_COLOR_FOCUS, out->colors[ALIA_STYLE_COLOR_PRIMARY]);
    // The secondary and tertiary have less chroma than the primary. In dark
    // mode, they also sit a little closer to the page, but in light mode, that
    // would take them below 3:1, so they sit a little past the primary.
    complete_accent(
        ALIA_STYLE_COLOR_SECONDARY,
        {between(dark ? 0.65f : 0.50f), c * 0.65f, h + spacing});
    complete_accent(
        ALIA_STYLE_COLOR_TERTIARY,
        {between(dark ? 0.60f : 0.50f), c * 0.70f, h - spacing});
    complete_accent(
        ALIA_STYLE_COLOR_DANGER,
        {between(dark ? 0.68f : 0.45f),
         c < 0.18f ? 0.18f : c,
         alia_deg_to_rad(k_danger_hue)});

    // The colors that completion chooses don't cause these problems on their
    // own (and it moves the accents if it has to), so only given colors can
    // cause them.
    if (contrast_ratio(text, surface) < k_min_text_contrast)
        problems |= ALIA_PALETTE_PROBLEM_LOW_TEXT_CONTRAST;
    if (contrast_ratio(out->colors[ALIA_STYLE_COLOR_PRIMARY], surface)
        < k_min_accent_contrast)
    {
        problems |= ALIA_PALETTE_PROBLEM_LOW_ACCENT_CONTRAST;
    }
    return problems;
}

void
alia_palette_elevate(alia_palette* out, alia_palette const* in, float delta_l)
{
    ALIA_ASSERT(out);
    ALIA_ASSERT(in);
    *out = *in;

    alia_oklch const old_surface = in->colors[ALIA_STYLE_COLOR_SURFACE];
    alia_oklch const text = in->colors[ALIA_STYLE_COLOR_TEXT];
    float const well_delta
        = in->colors[ALIA_STYLE_COLOR_WELL].l - old_surface.l;
    float const neutral_delta
        = in->colors[ALIA_STYLE_COLOR_NEUTRAL].l - old_surface.l;

    float const toward_text = text.l >= old_surface.l ? 1.f : -1.f;
    alia_oklch surface = old_surface;
    surface.l = clamp01(surface.l + toward_text * delta_l);
    out->colors[ALIA_STYLE_COLOR_SURFACE] = surface;

    alia_oklch well = in->colors[ALIA_STYLE_COLOR_WELL];
    well.l = clamp01(surface.l + well_delta);
    out->colors[ALIA_STYLE_COLOR_WELL] = well;

    alia_oklch neutral = in->colors[ALIA_STYLE_COLOR_NEUTRAL];
    neutral.l = clamp01(surface.l + neutral_delta);
    out->colors[ALIA_STYLE_COLOR_NEUTRAL] = neutral;
}

} // extern "C"
