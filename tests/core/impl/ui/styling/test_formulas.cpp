// Formulas written in C++ (see alia/impl/ui/styling/formulas.hpp), checked
// against the same formulas written with the C macros. The two differ in two
// ways that are expected: C++ marks the steps that were written after a `|`,
// and it fills in each step's count of steps, which is 0 from C.

#include <alia/impl/ui/styling/formulas.hpp>

#include <doctest/doctest.h>

#include <cstddef>

namespace {

namespace style = alia::style;
using style::color;
using style::expr;
using style::number;
using style::paint;

// STAND-INS FOR WHAT ALIA WOULD DECLARE

#define STAND_IN(id, type_)                                                   \
    alia_style_symbol_slot id##_slot;                                         \
    alia_style_symbol const id##_declaration                                  \
        = {.slot = &id##_slot, .name = #id, .type = type_};

STAND_IN(surface, ALIA_STYLE_COLOR)
STAND_IN(text, ALIA_STYLE_COLOR)
STAND_IN(primary, ALIA_STYLE_COLOR)
STAND_IN(border, ALIA_STYLE_COLOR)
STAND_IN(border_strong, ALIA_STYLE_COLOR)
STAND_IN(roundness, ALIA_STYLE_NUMBER)
STAND_IN(interaction, ALIA_STYLE_COLOR)
STAND_IN(soft, ALIA_STYLE_PAINT)
STAND_IN(look, ALIA_STYLE_PAINT)

#undef STAND_IN

constexpr style::symbol<color> surface{&surface_declaration};
constexpr style::symbol<color> text{&text_declaration};
constexpr style::symbol<color> primary{&primary_declaration};
constexpr style::symbol<color> border{&border_declaration};
constexpr style::symbol<color> border_strong{&border_strong_declaration};
constexpr style::symbol<number> roundness{&roundness_declaration};
constexpr style::recipe<color(color)> interaction{&interaction_declaration};
constexpr style::recipe<paint(color)> soft{&soft_declaration};
constexpr style::symbol<paint> look{&look_declaration};

// the component's own state
constexpr style::state pinned{ALIA_STYLE_OWN_STATE};

// Give the number of steps in the step at `i` and its operands.
std::size_t
skip_step(alia_style_step const* steps, std::size_t i)
{
    std::size_t next = i + 1;
    for (unsigned k = 0; k != steps[i].operand_count; ++k)
        next = skip_step(steps, next);
    return next;
}

// Check that `actual` is `expected`, except for the flags that are in
// `piped` (which has a bit for each step) and the subtree sizes, which are
// checked against the steps themselves.
template<std::size_t N>
void
check_steps(
    std::array<alia_style_step, N> const& actual,
    alia_style_step const (&expected)[N],
    std::uint64_t piped)
{
    for (std::size_t i = 0; i != N; ++i)
    {
        CAPTURE(i);
        alia_style_step const& a = actual[i];
        alia_style_step const& e = expected[i];
        CHECK(a.op == e.op);
        CHECK(a.operand_count == e.operand_count);
        CHECK(a.part == e.part);
        CHECK(a.symbol == e.symbol);
        CHECK(
            a.flags
            == ((piped >> i) & 1 ? ALIA_STYLE_STEP_PIPED : uint8_t(0)));
        if (a.operand_count != 0)
        {
            CHECK(a.value.subtree_size == skip_step(actual.data(), i) - i);
        }
        else
        {
            switch (a.op)
            {
                case ALIA_STYLE_OP_NUMBER:
                    CHECK(a.value.number == e.value.number);
                    break;
                case ALIA_STYLE_OP_STATE:
                    CHECK(a.value.state == e.value.state);
                    break;
                case ALIA_STYLE_OP_PARAMETER:
                    CHECK(a.value.index == e.value.index);
                    break;
                default:
                    break;
            }
        }
    }
}

} // namespace

TEST_CASE("a recipe's formula")
{
    // soft(accent) = paint(tint(surface, accent, 0.15))
    constexpr auto actual = style::steps_of<paint(color)>([](expr accent) {
        return style::paint(style::tint(surface, accent, 0.15));
    });
    // clang-format off
    static alia_style_step const expected[] = {
        ALIA_STYLE_DO_1(PAINT,
            ALIA_STYLE_DO_3(TINT,
                ALIA_STYLE_SYM(surface_declaration),
                ALIA_STYLE_PARAM(0),
                ALIA_STYLE_NUM(0.15f)))};
    // clang-format on
    check_steps(actual, expected, 0);
}

TEST_CASE("the spot card's paint")
{
    // This is the paint in test_declarations.c. With `|`, the steps that were
    // written after one are marked. `paint(fill, text)` is
    // `paint(fill) | with_text(text)`.
    constexpr auto actual = style::steps_of<paint>([] {
        return style::paint(surface | interaction, text)
             | style::with_border(border)
             | style::when(style::selected, soft(primary))
             | style::when(pinned, style::with_border(border_strong));
    });
    // clang-format off
    static alia_style_step const expected[] = {
        ALIA_STYLE_DO_3(WHEN,
            ALIA_STYLE_DO_3(WHEN,
                ALIA_STYLE_DO_2(WITH_BORDER,
                    ALIA_STYLE_DO_2(WITH_TEXT,
                        ALIA_STYLE_DO_1(PAINT,
                            ALIA_STYLE_CALL_1(interaction_declaration,
                                ALIA_STYLE_SYM(surface_declaration))),
                        ALIA_STYLE_SYM(text_declaration)),
                    ALIA_STYLE_SYM(border_declaration)),
                ALIA_STYLE_IN_STATE(ALIA_STYLE_SELECTED),
                ALIA_STYLE_CALL_1(soft_declaration,
                    ALIA_STYLE_SYM(primary_declaration))),
            ALIA_STYLE_IN_STATE(ALIA_STYLE_OWN_STATE),
            ALIA_STYLE_DO_2(WITH_BORDER,
                ALIA_STYLE_WORKING,
                ALIA_STYLE_SYM(border_strong_declaration)))};
    // clang-format on
    REQUIRE(actual.size() == 16);
    // The two WHENs, WITH_BORDER, WITH_TEXT and the CALL were written after a
    // `|`.
    check_steps(
        actual,
        expected,
        (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 5));
}

TEST_CASE("arithmetic, parts and previous")
{
    constexpr auto radius
        = style::steps_of<number>([] { return roundness * 12 + 2; });
    // clang-format off
    static alia_style_step const expected_radius[] = {
        ALIA_STYLE_DO_2(ADD,
            ALIA_STYLE_DO_2(MULTIPLY,
                ALIA_STYLE_SYM(roundness_declaration),
                ALIA_STYLE_NUM(12.f)),
            ALIA_STYLE_NUM(2.f))};
    // clang-format on
    check_steps(radius, expected_radius, 0);

    constexpr auto fill = style::steps_of<color>([] {
        return style::fill_of(soft(primary)) | style::lighten(0.1);
    });
    // clang-format off
    static alia_style_step const expected_fill[] = {
        ALIA_STYLE_DO_2(LIGHTEN,
            ALIA_STYLE_PART_OF(FILL,
                ALIA_STYLE_CALL_1(soft_declaration,
                    ALIA_STYLE_SYM(primary_declaration))),
            ALIA_STYLE_NUM(0.1f))};
    // clang-format on
    check_steps(fill, expected_fill, 1u << 0);

    // `previous` has the type of whatever it's defining.
    constexpr auto adjusted = style::steps_of<paint>([] {
        return style::previous | style::with_border(border_strong);
    });
    // clang-format off
    static alia_style_step const expected_adjusted[] = {
        ALIA_STYLE_DO_2(WITH_BORDER,
            ALIA_STYLE_DO_0(PREVIOUS),
            ALIA_STYLE_SYM(border_strong_declaration))};
    // clang-format on
    check_steps(adjusted, expected_adjusted, 1u << 0);
}

TEST_CASE("the parts of a paint")
{
    // The parts of anything that's a paint can be read, including a symbol and
    // `previous`.
    constexpr auto actual = style::steps_of<paint>([] {
        return style::paint(
                   style::fill_of(style::previous), style::text_of(look))
             | style::with_border(style::border_of(look))
             | style::with_border_width(style::border_width_of(look) * 2);
    });
    // clang-format off
    static alia_style_step const expected[] = {
        ALIA_STYLE_DO_2(WITH_BORDER_WIDTH,
            ALIA_STYLE_DO_2(WITH_BORDER,
                ALIA_STYLE_DO_2(WITH_TEXT,
                    ALIA_STYLE_DO_1(PAINT,
                        ALIA_STYLE_PART_OF(FILL, ALIA_STYLE_DO_0(PREVIOUS))),
                    ALIA_STYLE_PART_OF(TEXT,
                        ALIA_STYLE_SYM(look_declaration))),
                ALIA_STYLE_PART_OF(BORDER,
                    ALIA_STYLE_SYM(look_declaration))),
            ALIA_STYLE_DO_2(MULTIPLY,
                ALIA_STYLE_PART_OF(BORDER_WIDTH,
                    ALIA_STYLE_SYM(look_declaration)),
                ALIA_STYLE_NUM(2.f)))};
    // clang-format on
    check_steps(actual, expected, 0b111);
}

TEST_CASE("a state and the working value")
{
    constexpr auto hover = style::steps_of<color>([] {
        return primary | style::when(style::hovered, style::lighten(0.05));
    });
    // clang-format off
    static alia_style_step const expected[] = {
        ALIA_STYLE_DO_3(WHEN,
            ALIA_STYLE_SYM(primary_declaration),
            ALIA_STYLE_IN_STATE(ALIA_STYLE_HOVERED),
            ALIA_STYLE_DO_2(LIGHTEN,
                ALIA_STYLE_WORKING,
                ALIA_STYLE_NUM(0.05f)))};
    // clang-format on
    check_steps(hover, expected, 1u << 0);
}

TEST_CASE("the type of previous")
{
    // `previous` gets its type from where it's used. Here, it's the color that
    // the `when` gives when the component isn't hovered.
    constexpr auto hover = style::steps_of<color>([] {
        return style::previous | style::when(style::hovered, primary);
    });
    // clang-format off
    static alia_style_step const expected_hover[] = {
        ALIA_STYLE_DO_3(WHEN,
            ALIA_STYLE_DO_0(PREVIOUS),
            ALIA_STYLE_IN_STATE(ALIA_STYLE_HOVERED),
            ALIA_STYLE_SYM(primary_declaration))};
    // clang-format on
    check_steps(hover, expected_hover, 1u << 0);

    // Here, the `when` has the type of `previous`, and that's a number.
    constexpr auto radius = style::steps_of<number>([] {
        return (roundness | style::when(style::hovered, style::previous)) + 1;
    });
    // clang-format off
    static alia_style_step const expected_radius[] = {
        ALIA_STYLE_DO_2(ADD,
            ALIA_STYLE_DO_3(WHEN,
                ALIA_STYLE_SYM(roundness_declaration),
                ALIA_STYLE_IN_STATE(ALIA_STYLE_HOVERED),
                ALIA_STYLE_DO_0(PREVIOUS)),
            ALIA_STYLE_NUM(1.f))};
    // clang-format on
    check_steps(radius, expected_radius, 1u << 1);
}
