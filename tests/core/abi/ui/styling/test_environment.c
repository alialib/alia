#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/styling/palette_generation.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <string.h>

void
environment_tests(void)
{
    /* Generated palettes report the mode that they were generated for. */
    {
        alia_palette palette;
        alia_palette_generate(&palette, NULL, ALIA_UI_LIGHT_MODE);
        TEST_CHECK(
            alia_palette_lightness_mode(&palette) == ALIA_UI_LIGHT_MODE);
        alia_palette_generate(&palette, NULL, ALIA_UI_DARK_MODE);
        TEST_CHECK(alia_palette_lightness_mode(&palette) == ALIA_UI_DARK_MODE);
    }

    /* So do palettes made from swatches. */
    {
        alia_srgb8 const swatches[] = {
            alia_srgb8_make(0xa5, 0x2e, 0x45),
            alia_srgb8_make(0xc9, 0x7b, 0x63),
            alia_srgb8_make(0xe8, 0xb8, 0x6d),
            alia_srgb8_make(0x2b, 0x1d, 0x1f),
            alia_srgb8_make(0xf5, 0xeb, 0xe0),
        };
        alia_palette palette;
        alia_palette_from_swatches(
            &palette, swatches, 5, ALIA_UI_LIGHT_MODE, NULL);
        TEST_CHECK(
            alia_palette_lightness_mode(&palette) == ALIA_UI_LIGHT_MODE);
        alia_palette_from_swatches(
            &palette, swatches, 5, ALIA_UI_DARK_MODE, NULL);
        TEST_CHECK(alia_palette_lightness_mode(&palette) == ALIA_UI_DARK_MODE);
    }

    /* The mode follows the colors, so swapping the surface and the text (as
     * an inverse section would) flips it. */
    {
        alia_style_environment env;
        memset(&env, 0, sizeof(env));
        alia_palette_generate(&env.palette, NULL, ALIA_UI_LIGHT_MODE);
        TEST_CHECK(alia_style_lightness_mode(&env) == ALIA_UI_LIGHT_MODE);
        alia_oklch const surface
            = env.palette.colors[ALIA_STYLE_COLOR_SURFACE];
        env.palette.colors[ALIA_STYLE_COLOR_SURFACE]
            = env.palette.colors[ALIA_STYLE_COLOR_TEXT];
        env.palette.colors[ALIA_STYLE_COLOR_TEXT] = surface;
        TEST_CHECK(alia_style_lightness_mode(&env) == ALIA_UI_DARK_MODE);
    }
}
