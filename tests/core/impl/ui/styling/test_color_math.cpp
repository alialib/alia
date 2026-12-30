#include <alia/ui/styling/color_math.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

using namespace alia::style_math;

namespace {

style_color
from_hex(uint32_t hex)
{
    return from_srgba8(
        {uint8_t(hex >> 16), uint8_t(hex >> 8), uint8_t(hex), 255});
}

// Check that `c` is drawn as `hex`, give or take one level in each channel.
void
check_drawn(style_color const& c, uint32_t hex)
{
    alia_srgba8 const drawn = to_srgba8(c);
    CAPTURE(hex);
    CAPTURE(int(drawn.r));
    CAPTURE(int(drawn.g));
    CAPTURE(int(drawn.b));
    CHECK(std::abs(int(drawn.r) - int((hex >> 16) & 0xff)) <= 1);
    CHECK(std::abs(int(drawn.g) - int((hex >> 8) & 0xff)) <= 1);
    CHECK(std::abs(int(drawn.b) - int(hex & 0xff)) <= 1);
}

// Invoke `f` with colors from all over sRGB.
template<class F>
void
for_each_color(F&& f)
{
    for (uint32_t r = 0; r <= 255; r += 51)
    {
        for (uint32_t g = 0; g <= 255; g += 51)
        {
            for (uint32_t b = 0; b <= 255; b += 51)
                f(from_hex(r << 16 | g << 8 | b));
        }
    }
}

} // namespace

TEST_CASE("style color math: 8-bit colors survive a round trip")
{
    int wrong = 0;
    for (int r = 0; r <= 255; r += 5)
    {
        for (int g = 0; g <= 255; g += 5)
        {
            for (int b = 0; b <= 255; b += 5)
            {
                alia_srgba8 const c
                    = {uint8_t(r), uint8_t(g), uint8_t(b), uint8_t(r)};
                alia_srgba8 const back = to_srgba8(from_srgba8(c));
                if (back.r != c.r || back.g != c.g || back.b != c.b
                    || back.a != c.a)
                {
                    ++wrong;
                }
            }
        }
    }
    CHECK(wrong == 0);
}

TEST_CASE("style color math: lightness goes from black to white")
{
    CHECK(from_hex(0x000000).l == doctest::Approx(0.f));
    CHECK(from_hex(0xffffff).l == doctest::Approx(1.f));
    // A step near black is about as big as one near white.
    check_drawn({0.1f, 0.f, 0.f, 1.f}, 0x161616);
    check_drawn({0.9f, 0.f, 0.f, 1.f}, 0xe2e2e2);
}

TEST_CASE("style color math: colors from lightness, chroma and hue")
{
    check_drawn(from_lch(0.48f, 0.17f, 258.f), 0x276ed3);
    // This one isn't in sRGB.
    check_drawn(from_lch(0.8f, 0.4f, 150.f), 0x00ee6f);
    style_color const c = from_lch(0.5f, 0.1f, 300.f);
    CHECK(chroma_of(c) == doctest::Approx(0.1f));
    CHECK(hue_of(c) == doctest::Approx(300.f));
}

TEST_CASE("style color math: colors that aren't in sRGB keep their hue")
{
    // A pure blue stays one when it gets darker, even though its chroma is too
    // high then.
    style_color const blue = from_hex(0x0000ff);
    for (float l = blue.l; l > 0.f; l -= 0.02f)
    {
        alia_srgba8 const drawn = to_srgba8(with_lightness(blue, l));
        CHECK(drawn.r == 0);
        CHECK(drawn.g == 0);
    }
    // Black is black, whatever its chroma is.
    for (float hue = 0.f; hue < 360.f; hue += 10.f)
        check_drawn(from_lch(0.f, 0.3f, hue), 0x000000);
}

TEST_CASE("style color math: mixing and compositing")
{
    check_drawn(mix(from_hex(0x000000), from_hex(0xffffff), 0.5f), 0x777777);
    check_drawn(mix(from_hex(0x2060d0), from_hex(0xe0c000), 0.5f), 0x829999);

    style_color overlay = from_hex(0xffffff);
    overlay.opacity = 0.5f;
    style_color const result = composite(overlay, from_hex(0x000000));
    CHECK(result.opacity == 1.f);
    check_drawn(result, 0x777777);
    overlay.opacity = 0.f;
    check_drawn(composite(overlay, from_hex(0x2060d0)), 0x2060d0);
}

TEST_CASE("style color math: moving lightness away from another color")
{
    style_color const gray = {0.5f, 0.f, 0.f, 1.f};
    style_color const light = {0.9f, 0.05f, 0.f, 1.f};
    style_color const dark = {0.1f, 0.f, 0.05f, 1.f};

    CHECK(move_away(light, gray, 0.05f).l == doctest::Approx(0.95f));
    CHECK(move_away(dark, gray, 0.05f).l == doctest::Approx(0.05f));
    // There's no room for these, so they go the other way.
    CHECK(move_away(light, gray, 0.2f).l == doctest::Approx(0.7f));
    CHECK(move_away(dark, gray, 0.2f).l == doctest::Approx(0.3f));
    CHECK(move_away(light, gray, 0.2f).a == light.a);

    CHECK(separate(light, gray, 0.2f) == light);
    CHECK(separate(light, gray, 0.45f).l == doctest::Approx(0.95f));
    CHECK(separate(dark, gray, 0.45f).l == doctest::Approx(0.05f));
    CHECK(separate(light, gray, 0.6f).l == doctest::Approx(1.f));
    CHECK(separate(gray, light, 0.2f) == gray);
    CHECK(separate(light, light, 0.2f).l == doctest::Approx(0.7f));
}

TEST_CASE("style color math: tints")
{
    check_drawn(tint(from_hex(0xffffff), from_hex(0x2060d0), 0.18f), 0xd6e3f9);
    check_drawn(tint(from_hex(0x101418), from_hex(0xd03030), 0.18f), 0x3b1a19);
    check_drawn(tint(from_hex(0xeef2fa), from_hex(0xe0c000), 0.18f), 0xf3eabe);
    check_drawn(tint(from_hex(0x000000), from_hex(0x30a050), 0.18f), 0x0d1a0f);

    for_each_color([](style_color const& accent) {
        check_drawn(tint(from_hex(0x2060d0), accent, 0.f), 0x2060d0);
        alia_srgba8 const c = to_srgba8(accent);
        check_drawn(
            tint(from_hex(0x2060d0), accent, 1.f),
            uint32_t(c.r) << 16 | uint32_t(c.g) << 8 | uint32_t(c.b));
    });
}

TEST_CASE("style color math: contrast")
{
    auto const ensure = [](uint32_t c, uint32_t background, float ratio) {
        return ensure_contrast(from_hex(c), from_hex(background), ratio, 3.f);
    };
    check_drawn(ensure(0x808080, 0xffffff, 4.5f), 0x767676);
    check_drawn(ensure(0x3366cc, 0x101418, 4.5f), 0x457ae1);
    check_drawn(ensure(0xe0c000, 0xffffff, 4.5f), 0x8a7500);
    // White only has 4.48:1 here, but that's still more than the minimum.
    check_drawn(ensure(0x90a0ff, 0x777777, 4.5f), 0xffffff);
    // This can't get away from the background in the direction that it starts
    // in, so it goes the other way.
    check_drawn(ensure(0xf0f0f0, 0xe0e0e0, 4.5f), 0x636363);
}

TEST_CASE("style color math: the minimum decides when contrast crosses over")
{
    // White has 3.95:1 against this gray, and black has 5.32:1.
    style_color const background = from_hex(0x808080);
    style_color const light = from_hex(0xd0d0d0);
    // White is as light as this can get, and that's enough if 3:1 is.
    check_drawn(ensure_contrast(light, background, 4.5f, 3.f), 0xffffff);
    // If it isn't, then this has to go to the dark side.
    style_color const crossed = ensure_contrast(light, background, 4.5f, 4.f);
    CHECK(crossed.l < background.l);
    CHECK(contrast_between(crossed, background) >= 4.5f);
    // The minimum doesn't matter if the ratio is within reach.
    CHECK(
        ensure_contrast(light, background, 2.5f, 3.f)
        == ensure_contrast(light, background, 2.5f, 21.f));
}

TEST_CASE("style color math: contrast is enough, and no more than that")
{
    int short_of_ratio = 0;
    int too_far = 0;
    for_each_color([&](style_color const& c) {
        for_each_color([&](style_color const& background) {
            for (float const ratio : {1.5f, 3.f, 4.5f})
            {
                style_color const result
                    = ensure_contrast(c, background, ratio, 3.f);
                // Some ratios can't be reached. The result is black or white
                // then.
                bool const is_extreme = result == with_lightness(result, 0.f)
                                     || result == with_lightness(result, 1.f);
                if (!is_extreme
                    && contrast_between(result, background) < ratio)
                {
                    ++short_of_ratio;
                }
                // If it moved, then a bit closer to where it was isn't enough.
                float const back = c.l > result.l ? 0.01f : -0.01f;
                if (!is_extreme && std::abs(result.l - c.l) > 0.01f
                    && contrast_between(
                           with_lightness(result, result.l + back), background)
                           >= ratio)
                {
                    ++too_far;
                }
            }
        });
    });
    CHECK(short_of_ratio == 0);
    CHECK(too_far == 0);
}

TEST_CASE("style color math: text colors")
{
    check_drawn(text_color_on(from_hex(0x2060d0), 3.f), 0xffffff);
    check_drawn(text_color_on(from_hex(0x777777), 3.f), 0xffffff);
    check_drawn(text_color_on(from_hex(0xe0c000), 3.f), 0x120e01);
    check_drawn(text_color_on(from_hex(0xf0f0f0), 3.f), 0x0e0e0e);
    // White has 4.48:1 on this gray, so a higher threshold makes the
    // text near-black.
    check_drawn(text_color_on(from_hex(0x777777), 4.4f), 0xffffff);
    CHECK(text_color_on(from_hex(0x777777), 4.5f).l < 0.3f);
    for_each_color([](style_color const& c) {
        CHECK(contrast_between(text_color_on(c, 3.f), c) >= 3.f);
    });
}
