#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/palette_generation.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <string.h>

void
environment_tests(void)
{
    /* Completed palettes have the mode that their spec asks for. */
    {
        alia_palette_spec spec;
        alia_palette palette;
        alia_palette_spec_init(&spec);
        spec.lightness = ALIA_LIGHTNESS_HINT_LIGHT;
        alia_palette_complete(&palette, &spec);
        TEST_CHECK(
            alia_palette_lightness_mode(&palette) == ALIA_UI_LIGHT_MODE);
        spec.lightness = ALIA_LIGHTNESS_HINT_DARK;
        alia_palette_complete(&palette, &spec);
        TEST_CHECK(alia_palette_lightness_mode(&palette) == ALIA_UI_DARK_MODE);
    }

    /* So do palettes whose roles are guessed from a list of colors. */
    {
        alia_srgb8 const colors[] = {
            alia_srgb8_make(0xa5, 0x2e, 0x45),
            alia_srgb8_make(0xc9, 0x7b, 0x63),
            alia_srgb8_make(0xe8, 0xb8, 0x6d),
            alia_srgb8_make(0x2b, 0x1d, 0x1f),
            alia_srgb8_make(0xf5, 0xeb, 0xe0),
        };
        alia_palette_spec spec;
        alia_palette palette;
        alia_palette_spec_init(&spec);
        spec.lightness = ALIA_LIGHTNESS_HINT_LIGHT;
        alia_palette_spec_guess_roles(&spec, colors, 5);
        alia_palette_complete(&palette, &spec);
        TEST_CHECK(
            alia_palette_lightness_mode(&palette) == ALIA_UI_LIGHT_MODE);
        alia_palette_spec_init(&spec);
        spec.lightness = ALIA_LIGHTNESS_HINT_DARK;
        alia_palette_spec_guess_roles(&spec, colors, 5);
        alia_palette_complete(&palette, &spec);
        TEST_CHECK(alia_palette_lightness_mode(&palette) == ALIA_UI_DARK_MODE);
    }

    /* The mode follows the colors, so swapping the surface and the text (as
     * an inverse section would) flips it. */
    {
        alia_style_environment env;
        memset(&env, 0, sizeof(env));
        alia_palette_spec spec;
        alia_palette_spec_init(&spec);
        spec.lightness = ALIA_LIGHTNESS_HINT_LIGHT;
        alia_palette_complete(&env.palette, &spec);
        TEST_CHECK(alia_style_lightness_mode(&env) == ALIA_UI_LIGHT_MODE);
        alia_oklch const surface
            = env.palette.colors[ALIA_STYLE_COLOR_SURFACE];
        env.palette.colors[ALIA_STYLE_COLOR_SURFACE]
            = env.palette.colors[ALIA_STYLE_COLOR_TEXT];
        env.palette.colors[ALIA_STYLE_COLOR_TEXT] = surface;
        TEST_CHECK(alia_style_lightness_mode(&env) == ALIA_UI_DARK_MODE);
    }
}
