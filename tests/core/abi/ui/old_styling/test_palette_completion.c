#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/palette_generation.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <math.h>
#include <string.h>

static int
close_to(float a, float b)
{
    return fabsf(a - b) < 1e-5f;
}

static int
same_color(alia_oklch a, alia_oklch b)
{
    return close_to(a.l, b.l) && close_to(a.c, b.c) && close_to(a.h, b.h);
}

/* Return whether `a` and `b` have the same colors in every role. */
static int
same_palette(alia_palette const* a, alia_palette const* b)
{
    int i;
    for (i = 0; i < ALIA_STYLE_COLOR_COUNT; ++i)
    {
        if (!same_color(a->colors[i], b->colors[i]))
            return 0;
    }
    return 1;
}

/* Check that the accents of `palette` all have at least 3:1 contrast against
 * its surface. */
static void
check_accent_contrast(alia_palette const* palette)
{
    int const accents[]
        = {ALIA_STYLE_COLOR_PRIMARY,
           ALIA_STYLE_COLOR_SECONDARY,
           ALIA_STYLE_COLOR_TERTIARY,
           ALIA_STYLE_COLOR_DANGER};
    float const surface
        = alia_relative_luminance_srgb8(alia_srgb8_from_unclamped_oklch(
            palette->colors[ALIA_STYLE_COLOR_SURFACE]));
    int i;
    for (i = 0; i < 4; ++i)
    {
        float const accent = alia_relative_luminance_srgb8(
            alia_srgb8_from_unclamped_oklch(palette->colors[accents[i]]));
        TEST_CHECK(alia_relative_luminance_ratio(accent, surface) >= 3.f);
        TEST_MSG("accent %d", i);
    }
}

void
palette_completion_tests(void)
{
    /* An empty spec completes to the default palette, which is dark and has
     * no problems. A null spec is the same as an empty one. */
    {
        alia_palette_spec spec;
        alia_palette from_empty;
        alia_palette from_null;
        memset(&from_empty, 0, sizeof(from_empty));
        memset(&from_null, 0, sizeof(from_null));
        alia_palette_spec_init(&spec);
        TEST_CHECK(
            alia_palette_complete(&from_empty, &spec)
            == ALIA_PALETTE_PROBLEM_NONE);
        TEST_CHECK(
            alia_palette_lightness_mode(&from_empty) == ALIA_UI_DARK_MODE);
        TEST_CHECK(
            alia_palette_complete(&from_null, NULL)
            == ALIA_PALETTE_PROBLEM_NONE);
        TEST_CHECK(same_palette(&from_empty, &from_null));
        check_accent_contrast(&from_empty);
    }

    /* The default light palette has no problems either, and its accents still
     * have 3:1 contrast against its page. */
    {
        alia_palette_spec spec;
        alia_palette palette;
        memset(&palette, 0, sizeof(palette));
        alia_palette_spec_init(&spec);
        spec.lightness = ALIA_LIGHTNESS_HINT_LIGHT;
        TEST_CHECK(
            alia_palette_complete(&palette, &spec)
            == ALIA_PALETTE_PROBLEM_NONE);
        TEST_CHECK(
            alia_palette_lightness_mode(&palette) == ALIA_UI_LIGHT_MODE);
        check_accent_contrast(&palette);
    }

    /* Given colors are kept exactly, channel by channel, and the rest is
     * derived from them. */
    {
        alia_palette_spec spec;
        alia_palette palette;
        memset(&palette, 0, sizeof(palette));
        alia_oklch const surface = alia_oklch_make(0.2f, 0.01f, 1.f);
        alia_oklch const text = alia_oklch_make(0.9f, 0.01f, 1.f);
        alia_oklch accent_hue = alia_oklch_make(0.f, 0.f, 2.f);
        alia_palette_spec_init(&spec);
        alia_palette_spec_give(
            &spec, ALIA_STYLE_COLOR_SURFACE, surface, ALIA_PALETTE_GIVEN_ALL);
        alia_palette_spec_give(
            &spec, ALIA_STYLE_COLOR_TEXT, text, ALIA_PALETTE_GIVEN_ALL);
        alia_palette_spec_give(
            &spec, ALIA_STYLE_COLOR_PRIMARY, accent_hue, ALIA_PALETTE_GIVEN_H);
        TEST_CHECK(
            alia_palette_complete(&palette, &spec)
            == ALIA_PALETTE_PROBLEM_NONE);
        TEST_CHECK(
            same_color(palette.colors[ALIA_STYLE_COLOR_SURFACE], surface));
        TEST_CHECK(same_color(palette.colors[ALIA_STYLE_COLOR_TEXT], text));
        TEST_CHECK(close_to(palette.colors[ALIA_STYLE_COLOR_PRIMARY].h, 2.f));
        TEST_CHECK(palette.colors[ALIA_STYLE_COLOR_PRIMARY].c > 0.05f);
        /* The well sits between the page and the ink, in the page's tint. */
        TEST_CHECK(palette.colors[ALIA_STYLE_COLOR_WELL].l > surface.l);
        TEST_CHECK(palette.colors[ALIA_STYLE_COLOR_WELL].l < text.l);
        TEST_CHECK(close_to(palette.colors[ALIA_STYLE_COLOR_WELL].h, 1.f));
        /* The focus color follows the primary. */
        TEST_CHECK(same_color(
            palette.colors[ALIA_STYLE_COLOR_FOCUS],
            palette.colors[ALIA_STYLE_COLOR_PRIMARY]));
    }

    /* Given lightness decides the mode, and a hint that disagrees is
     * reported, but the given colors still win. */
    {
        alia_palette_spec spec;
        alia_palette palette;
        memset(&palette, 0, sizeof(palette));
        alia_palette_spec_init(&spec);
        alia_palette_spec_give(
            &spec,
            ALIA_STYLE_COLOR_SURFACE,
            alia_oklch_make(0.95f, 0.f, 0.f),
            ALIA_PALETTE_GIVEN_L);
        TEST_CHECK(
            alia_palette_complete(&palette, &spec)
            == ALIA_PALETTE_PROBLEM_NONE);
        TEST_CHECK(
            alia_palette_lightness_mode(&palette) == ALIA_UI_LIGHT_MODE);

        spec.lightness = ALIA_LIGHTNESS_HINT_DARK;
        TEST_CHECK(
            alia_palette_complete(&palette, &spec)
            == ALIA_PALETTE_PROBLEM_INVERTED);
        TEST_CHECK(
            alia_palette_lightness_mode(&palette) == ALIA_UI_LIGHT_MODE);
    }

    /* Text that's too close to the page is reported. */
    {
        alia_palette_spec spec;
        alia_palette palette;
        memset(&palette, 0, sizeof(palette));
        alia_palette_spec_init(&spec);
        alia_palette_spec_give(
            &spec,
            ALIA_STYLE_COLOR_SURFACE,
            alia_oklch_make(0.3f, 0.f, 0.f),
            ALIA_PALETTE_GIVEN_L);
        alia_palette_spec_give(
            &spec,
            ALIA_STYLE_COLOR_TEXT,
            alia_oklch_make(0.45f, 0.f, 0.f),
            ALIA_PALETTE_GIVEN_L);
        TEST_CHECK(
            alia_palette_complete(&palette, &spec)
            & ALIA_PALETTE_PROBLEM_LOW_TEXT_CONTRAST);
    }

    /* So is an accent that's too close to the page. */
    {
        alia_palette_spec spec;
        alia_palette palette;
        memset(&palette, 0, sizeof(palette));
        alia_palette_spec_init(&spec);
        alia_palette_spec_give(
            &spec,
            ALIA_STYLE_COLOR_PRIMARY,
            alia_oklch_make(0.27f, 0.1f, 4.5f),
            ALIA_PALETTE_GIVEN_ALL);
        TEST_CHECK(
            alia_palette_complete(&palette, &spec)
            == ALIA_PALETTE_PROBLEM_LOW_ACCENT_CONTRAST);
    }

    /* When only PRIMARY's hue and chroma are given, completion places the
     * accents so that they have 3:1 contrast against the page, whatever the
     * hue, chroma and mode. */
    {
        float const chromas[] = {0.05f, 0.125f, 0.2f};
        alia_lightness_hint const hints[]
            = {ALIA_LIGHTNESS_HINT_LIGHT, ALIA_LIGHTNESS_HINT_DARK};
        int hint_index;
        int chroma_index;
        int degrees;
        for (hint_index = 0; hint_index < 2; ++hint_index)
        {
            for (chroma_index = 0; chroma_index < 3; ++chroma_index)
            {
                for (degrees = 0; degrees < 360; degrees += 10)
                {
                    alia_palette_spec spec;
                    alia_palette palette;
                    memset(&palette, 0, sizeof(palette));
                    alia_palette_spec_init(&spec);
                    spec.lightness = hints[hint_index];
                    alia_palette_spec_give(
                        &spec,
                        ALIA_STYLE_COLOR_PRIMARY,
                        alia_oklch_make(
                            0.f,
                            chromas[chroma_index],
                            (float) degrees * 3.14159265f / 180.f),
                        ALIA_PALETTE_GIVEN_C | ALIA_PALETTE_GIVEN_H);
                    TEST_CHECK(
                        alia_palette_complete(&palette, &spec)
                        == ALIA_PALETTE_PROBLEM_NONE);
                    TEST_MSG(
                        "hint %d, chroma %g, hue %d degrees",
                        (int) hints[hint_index],
                        (double) chromas[chroma_index],
                        degrees);
                    check_accent_contrast(&palette);
                }
            }
        }
    }

    /* A given PRIMARY lightness is kept even when it's too close to the
     * page, and the problem is reported. */
    {
        alia_palette_spec spec;
        alia_palette palette;
        memset(&palette, 0, sizeof(palette));
        alia_palette_spec_init(&spec);
        spec.lightness = ALIA_LIGHTNESS_HINT_LIGHT;
        alia_palette_spec_give(
            &spec,
            ALIA_STYLE_COLOR_PRIMARY,
            alia_oklch_make(0.85f, 0.f, 0.f),
            ALIA_PALETTE_GIVEN_L);
        TEST_CHECK(
            alia_palette_complete(&palette, &spec)
            == ALIA_PALETTE_PROBLEM_LOW_ACCENT_CONTRAST);
        TEST_CHECK(
            close_to(palette.colors[ALIA_STYLE_COLOR_PRIMARY].l, 0.85f));
    }

    /* An sRGB color is given whole. */
    {
        alia_palette_spec spec;
        alia_palette palette;
        alia_srgb8 const page = alia_srgb8_make(0xf4, 0xf1, 0xea);
        memset(&palette, 0, sizeof(palette));
        alia_palette_spec_init(&spec);
        alia_palette_spec_give_srgb(&spec, ALIA_STYLE_COLOR_SURFACE, page);
        TEST_CHECK(
            spec.given[ALIA_STYLE_COLOR_SURFACE] == ALIA_PALETTE_GIVEN_ALL);
        TEST_CHECK(same_color(
            spec.colors[ALIA_STYLE_COLOR_SURFACE],
            alia_oklch_from_srgb8(page)));
        TEST_CHECK(
            alia_palette_complete(&palette, &spec)
            == ALIA_PALETTE_PROBLEM_NONE);
        TEST_CHECK(same_color(
            palette.colors[ALIA_STYLE_COLOR_SURFACE],
            alia_oklch_from_srgb8(page)));
        TEST_CHECK(
            alia_palette_lightness_mode(&palette) == ALIA_UI_LIGHT_MODE);
    }

    /* The app's own roles are left as they are. */
    {
        alia_palette palette;
        int const app_role = ALIA_STYLE_COLOR_APP_BEGIN;
        memset(&palette, 0, sizeof(palette));
        palette.colors[app_role] = alia_oklch_make(0.5f, 0.1f, 1.f);
        alia_palette_complete(&palette, NULL);
        TEST_CHECK(same_color(
            palette.colors[app_role], alia_oklch_make(0.5f, 0.1f, 1.f)));
    }
}
