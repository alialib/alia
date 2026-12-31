// Styles written in C++ (see alia/impl/ui/styling/styles.hpp) - These tests
// check the data that they turn into. Many of them make their styles at run
// time on purpose, since that's what UI code does, and compilers don't always
// treat that the same way as a constant.

#include <alia/impl/ui/styling/symbols.hpp>

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstring>

namespace {

namespace style = alia::style;
using style::apply;
using style::button;
using style::carry;
using style::danger;
using style::expr;
using style::lowered_style;
using style::primary;
using style::reset;
using style::roundness;
using style::set;

// Check that `mod` sets `symbol` to the formula with these steps.
template<std::size_t N>
void
check_formula(
    alia_style_mod const& mod,
    alia_style_symbol const& symbol,
    std::array<alia_style_step, N> const& expected)
{
    CHECK(mod.symbol == &symbol);
    CHECK(mod.group == nullptr);
    REQUIRE(mod.definition.kind == ALIA_STYLE_FORMULA);
    REQUIRE(mod.definition.step_count == N);
    // Steps have no padding, so this also checks that what's unused is zeroed.
    CHECK(
        std::memcmp(
            mod.definition.data.steps,
            expected.data(),
            N * sizeof(alia_style_step))
        == 0);
}

// Check that `mod` sets `symbol` to the number `x`.
void
check_number(
    alia_style_mod const& mod, alia_style_symbol const& symbol, float x)
{
    CHECK(mod.symbol == &symbol);
    REQUIRE(mod.definition.kind == ALIA_STYLE_CONSTANT);
    CHECK(mod.definition.constant.type == ALIA_STYLE_NUMBER);
    CHECK(mod.definition.constant.number == x);
}

// Check that `mod` only refers to `symbol` and `group` (either of which can be
// null) and has a definition of the given kind.
void
check_reference(
    alia_style_mod const& mod,
    alia_style_definition_kind kind,
    alia_style_symbol const* symbol,
    alia_style_group const* group)
{
    CHECK(mod.definition.kind == kind);
    CHECK(mod.symbol == symbol);
    CHECK(mod.group == group);
}

// whether `T` is something that `s` can be set to
template<class S, class T>
concept can_set = requires(S const& s, T const& x) { set(s, x); };
template<class S>
concept can_apply = requires(S const& s) { apply(s); };

} // namespace

TEST_CASE("styles: inline formulas")
{
    // This has every kind of value that a step can hold, except for a
    // parameter (which can only be in a recipe).
    lowered_style const accent(set(
        button.accent,
        style::rgb(0xffa040)
            | style::when(style::hovered, style::lighten(0.1))));
    REQUIRE(accent.style.mod_count == 1);
    constexpr auto accent_steps = style::steps_of<style::color>([] {
        return style::rgb(0xffa040)
             | style::when(style::hovered, style::lighten(0.1));
    });
    check_formula(
        accent.style.mods[0], alia_style_button_accent, accent_steps);

    // a bare symbol
    lowered_style const bare(set(button.accent, danger));
    constexpr auto bare_steps
        = style::steps_of<style::color>([] { return danger; });
    check_formula(bare.style.mods[0], alia_style_button_accent, bare_steps);

    // a symbol that's also the name of a group, and an adjustment
    lowered_style const text(
        set(style::text, style::text | style::lighten(0.1)));
    constexpr auto text_steps = style::steps_of<style::color>([] {
        return style::text | style::lighten(0.1);
    });
    check_formula(text.style.mods[0], alia_style_text, text_steps);
}

TEST_CASE("styles: formulas written as lambdas")
{
    lowered_style const ghost(set(style::ghost, [](expr accent) {
        return style::ghost(accent) | style::with_border(accent);
    }));
    constexpr auto ghost_steps
        = style::steps_of<style::paint(style::color)>([](expr accent) {
              return style::ghost(accent) | style::with_border(accent);
          });
    check_formula(ghost.style.mods[0], alia_style_ghost, ghost_steps);

    // This is longer than an inline formula can be.
    lowered_style const accent(set(button.accent, [] {
        return primary | style::lighten(0.1) | style::darken(0.1)
             | style::lighten(0.1) | style::darken(0.1) | style::lighten(0.1)
             | style::darken(0.1);
    }));
    CHECK(
        accent.style.mods[0].definition.step_count > style::max_inline_steps);
}

TEST_CASE("styles: run-time values")
{
    float volatile x = 0.25f;
    lowered_style const number(set(roundness, x));
    check_number(number.style.mods[0], alia_style_roundness, 0.25f);
    // `dark` is a flag, so it can be set to a `bool`.
    bool volatile is_dark = true;
    lowered_style const flag(set(style::dark, is_dark));
    check_number(flag.style.mods[0], alia_style_dark, 1);

    alia_srgba8 const c{200, 100, 50, 51};
    lowered_style const color(set(primary, c));
    alia_style_definition const& d = color.style.mods[0].definition;
    REQUIRE(d.kind == ALIA_STYLE_CONSTANT);
    CHECK(d.constant.type == ALIA_STYLE_COLOR);
    CHECK(d.constant.number == doctest::Approx(0.2));
    alia_srgb8 const back = alia_srgb8_from_oklab(d.constant.color);
    CHECK(back.r == c.r);
    CHECK(back.g == c.g);
    CHECK(back.b == c.b);

    // Without an opacity, it's opaque.
    lowered_style const opaque(set(primary, alia_srgb8{200, 100, 50}));
    CHECK(opaque.style.mods[0].definition.constant.number == 1);
}

TEST_CASE("styles: joining modifications")
{
    lowered_style const s(
        apply(button.quiet) & set(button.accent, danger)
        & set(button.radius, 3) & set(button.paint, button.look));
    REQUIRE(s.style.mod_count == 4);
    alia_style_mod const* const mods = s.style.mods;
    check_reference(
        mods[0], ALIA_STYLE_APPLY, &alia_style_button_quiet, nullptr);
    constexpr auto accent
        = style::steps_of<style::color>([] { return danger; });
    check_formula(mods[1], alia_style_button_accent, accent);
    check_number(mods[2], alia_style_button_radius, 3);
    constexpr auto paint
        = style::steps_of<style::paint>([] { return button.look; });
    check_formula(mods[3], alia_style_button_paint, paint);
}

TEST_CASE("styles: reset")
{
    auto const check = [](auto const& s,
                          alia_style_symbol const* symbol,
                          alia_style_group const* group) {
        lowered_style const lowered(s);
        REQUIRE(lowered.style.mod_count == 1);
        check_reference(
            lowered.style.mods[0], ALIA_STYLE_RESET, symbol, group);
    };
    check(reset(button), nullptr, &alia_style_button_group);
    check(reset(button.accent), &alia_style_button_accent, nullptr);
    check(reset(button.quiet), &alia_style_button_quiet, nullptr);
    check(reset(primary), &alia_style_primary, nullptr);
    check(reset(style::ink), &alia_style_ink, nullptr);
    // `text` is both a symbol and a group. The group is what's reset.
    check(reset(style::text), nullptr, &alia_style_text_group);
}

TEST_CASE("styles: redefining a named style")
{
    float volatile x = 0.25f;
    lowered_style const s(set(
        button.quiet,
        apply(button.quiet) & set(button.radius, x)
            & set(button.accent, danger)));
    REQUIRE(s.style.mod_count == 1);
    alia_style_mod const& mod = s.style.mods[0];
    CHECK(mod.symbol == &alia_style_button_quiet);
    REQUIRE(mod.definition.kind == ALIA_STYLE_NESTED);

    alia_style const& nested = *mod.definition.data.style;
    REQUIRE(nested.mod_count == 3);
    check_reference(
        nested.mods[0], ALIA_STYLE_APPLY, &alia_style_button_quiet, nullptr);
    check_number(nested.mods[1], alia_style_button_radius, 0.25f);
    constexpr auto accent
        = style::steps_of<style::color>([] { return danger; });
    check_formula(nested.mods[2], alia_style_button_accent, accent);
}

TEST_CASE("styles: carry")
{
    lowered_style const s(
        carry(set(primary, danger) & set(roundness, 1)) & set(style::dark, 1));
    REQUIRE(s.style.mod_count == 3);
    CHECK(s.style.mods[0].flags == ALIA_STYLE_MOD_IS_CARRIED);
    CHECK(s.style.mods[1].flags == ALIA_STYLE_MOD_IS_CARRIED);
    CHECK(s.style.mods[2].flags == 0);
}

TEST_CASE("styles: a style as static data")
{
    static constexpr auto mods
        = set(button.quiet, apply(button.quiet) & set(button.accent, danger))
        & set(roundness, 1);
    static constexpr lowered_style s{mods};
    static_assert(s.style.mod_count == 2);
    alia_style const& nested = *s.style.mods[0].definition.data.style;
    REQUIRE(nested.mod_count == 2);
    constexpr auto accent
        = style::steps_of<style::color>([] { return danger; });
    check_formula(nested.mods[1], alia_style_button_accent, accent);
    check_number(s.style.mods[1], alia_style_roundness, 1);
}

TEST_CASE("styles: where they were written")
{
    lowered_style const s(set(button.accent, danger) & set(roundness, 1));
    unsigned const line = __LINE__ - 1;
    for (unsigned i = 0; i != 2; ++i)
    {
        alia_substrate_site const& site = s.style.mods[i].site;
#if ALIA_DEVELOPMENT
        REQUIRE(site.file != nullptr);
        CHECK(std::strstr(site.file, "test_styles.cpp") != nullptr);
        CHECK(site.line == line);
#else
        CHECK(site.file == nullptr);
        (void) line;
#endif
    }
}

// Most mistakes are errors in the middle of building a formula, so they can't
// be tested like this. These are the ones that can be.
static_assert(can_set<style::symbol<style::number>, float>);
static_assert(can_set<style::symbol<style::color>, alia_srgba8>);
static_assert(!can_set<style::named_style, float>);
static_assert(!can_set<style::named_style, style::symbol<style::color>>);
static_assert(can_apply<style::named_style>);
static_assert(!can_apply<style::symbol<style::color>>);
