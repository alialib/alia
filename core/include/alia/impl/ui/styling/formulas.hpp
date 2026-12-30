#pragma once

// This file is for writing the style system's formulas in C++. For example:
//
//     steps_of<paint>([] {
//         return paint(surface | interaction, text) | with_border(border);
//     })
//
// (Here, `surface`, `interaction`, `text` and `border` are symbols.)
//
// The compiler works out the steps of the formula (see `alia_style_step`), so
// all that's left in the program is an array of constants. See "Formulas built
// at compile time" in docs/design/style_model.md.
//
// The functions that make up a formula each return an `expr`. This holds the
// steps of the formula so far. The functions are `constexpr`, so in principle,
// they could also run in the program. `steps_of` is `consteval`, and that's
// what guarantees that everything inside of it runs in the compiler. (The
// other functions would be `consteval` too, but MSVC doesn't let a lambda pass
// its own parameters to a `consteval` function, and recipes need to do that.)
//
// If a formula isn't put together correctly (e.g., an operand has the wrong
// type), it doesn't compile. The compiler's message includes the name of one
// of the functions in `formula_errors`.

#include <alia/abi/ui/styling/declarations.h>

#include <array>
#include <cstdint>
#include <utility>

namespace alia { namespace style {

// VALUE TYPES

// These represent the types of values that formulas work with. They're used as
// template arguments. For example, a `symbol<color>` is a symbol whose value
// is a color.
//
// `type` is the type's constant in the C ABI, and `code` is the letter that
// represents it in `ALIA_STYLE_OPS`.
//
// `paint` is also a function for making paints, so it's defined further down,
// with the operations.
//
struct number
{
    static constexpr char code = 'N';
    static constexpr alia_style_type type = ALIA_STYLE_NUMBER;
};
struct color
{
    static constexpr char code = 'C';
    static constexpr alia_style_type type = ALIA_STYLE_COLOR;
};
struct paint;

// ERRORS

// When something is wrong with a formula, the code that's building it calls
// one of these functions. None of them are `constexpr`, so the compiler can't
// run them, and it has to report an error instead. Its message includes the
// name of the function.
//
// (`static_assert` would be the usual way to do this, but it can't check
// anything that depends on a function's parameters.)
namespace formula_errors {
// An operand has a different type than the operation needs. For example,
// `lighten(0.5, 0.1)` has a number where there should be a color.
void
operand_has_the_wrong_type();
// The formula has more than `max_formula_steps` steps.
void
formula_is_too_long();
// An operation was called without its first operand (e.g., `lighten(0.1)`),
// and there's no `|` to supply it.
void
first_operand_is_missing();
// The right side of a `|` already has all of its operands (e.g.,
// `a | lighten(b, 0.1)`), so there's nowhere for the left side to go.
void
pipe_has_nothing_to_fill();
// An operation or a recipe was called with too many operands or too few.
// (It's fine for just the first one to be missing. See `expr`.)
void
wrong_number_of_operands();
// The formula as a whole has a different type than the symbol that it's for.
void
formula_has_the_wrong_type();
// `previous` is used as something that it can't be. It represents the
// definition that the formula replaces, so it always has the same type as the
// formula itself. For example, `lighten(previous, 0.1)` is wrong inside the
// formula for a paint, because `previous` is a paint there, and `lighten`
// needs a color.
void
previous_is_used_as_the_wrong_type();
} // namespace formula_errors

// EXPRESSIONS

// the most steps that a formula can have while it's being built
inline constexpr unsigned max_formula_steps = 64;

// `expr` is a formula, or a piece of one, that's still being built. It only
// exists inside the compiler.
//
// It would just be a list of steps, except for two complications:
//
// - Its first operand can be missing. For example, `lighten(0.1)` doesn't say
//   which color to lighten. This is what makes `|` work: `a | lighten(0.1)`
//   fills in `a` as the missing operand. An `expr` that's missing its first
//   operand is called "open".
//
// - Its type isn't always known. This is mostly because of `previous`. It has
//   the same type as the finished formula, but while we're building a piece of
//   the formula, we don't know what the finished one will be. So we keep track
//   of which type `previous` is used as, and once the formula is finished,
//   `steps_of` checks that this was the right one.
//
// Types are represented by their codes in `ALIA_STYLE_OPS` ('N', 'C' and 'P').
// There are also two special codes for types that aren't known yet:
//
// - '?' is the type of `previous`, whatever that turns out to be.
//
// - 'A' could be any type. For example, `outer()` can be applied to anything,
//   and its result has the same type as whatever it's applied to. Until its
//   missing operand is filled in, both of those types are 'A'.
//
struct expr
{
    // the steps so far - Only the first `count` of these are in use.
    alia_style_step steps[max_formula_steps]{};
    unsigned count = 0;
    // the type of the formula's value
    char type = 0;
    // whether the first operand (of the first step) is missing
    bool open = false;
    // the type that the missing operand needs to have, if there is one
    char hole = 0;
    // the type that `previous` is used as - This is '?' if we can't tell yet,
    // or if `previous` isn't used at all.
    char previous_type = '?';

    constexpr expr() = default;
    // Make a formula that's just a number. This conversion is implicit, so
    // that numbers can be used as operands.
    constexpr expr(double x);
};

namespace detail {

// the types that an operation works with, from `ALIA_STYLE_OPS`
struct op_types
{
    char result;
    // a string with one code for each operand
    char const* operands;
};
// the types for every operation, indexed by `alia_style_op`
inline constexpr op_types op_type_table[] = {
#define ALIA_STYLE_OP_X(NAME, spelling, immediate, result, types, ...)        \
    {result, types},
    ALIA_STYLE_OPS(ALIA_STYLE_OP_X)
#undef ALIA_STYLE_OP_X
};

// the types of a recipe's parameters, as a string with one code for each (like
// `op_types::operands`)
template<class... P>
inline constexpr char parameter_codes[] = {P::code..., '\0'};

// Determine whether a value of type `actual` can be used where a value of type
// `expected` is needed. If either type isn't known yet, there's no conflict
// (so far), so this returns true.
constexpr bool
fits(char actual, char expected)
{
    return actual == '?' || actual == 'A' || expected == '?' || expected == 'A'
        || actual == expected;
}

// Record that `previous` is used as a value of type `type` somewhere in `e`.
//
// `previous` only has one type, so it's an error if it was already used as a
// different one. If `type` isn't known yet, we haven't learned anything about
// `previous`, so this does nothing.
//
constexpr void
use_previous_as(expr& e, char type)
{
    if (type == '?' || type == 'A')
        return;
    if (e.previous_type == '?')
        e.previous_type = type;
    else if (e.previous_type != type)
        formula_errors::previous_is_used_as_the_wrong_type();
}

// Make an `expr` from a single step that has no operands (e.g., a number or a
// symbol).
constexpr expr
leaf(alia_style_step const& step, char type)
{
    expr e;
    e.steps[0] = step;
    e.count = 1;
    e.type = type;
    return e;
}

// Add the steps of `operand` to the end of `e`. It's an error if `operand` is
// itself missing an operand.
constexpr void
append(expr& e, expr const& operand)
{
    if (operand.open)
        formula_errors::first_operand_is_missing();
    if (e.count + operand.count > max_formula_steps)
        formula_errors::formula_is_too_long();
    for (unsigned i = 0; i != operand.count; ++i)
        e.steps[e.count + i] = operand.steps[i];
    e.count += operand.count;
}

// Fill in the `subtree_size` of the first step of `e`. Formulas are trees, and
// the first step is the root, so this is just the number of steps in `e`.
constexpr void
set_subtree_size(expr& e)
{
    alia_style_step const s = e.steps[0];
    e.steps[0] = alia_style_step{
        .op = s.op,
        .flags = s.flags,
        .operand_count = s.operand_count,
        .part = s.part,
        .value = {.subtree_size = e.count},
        .symbol = s.symbol};
}

// Make an `expr` that applies an operation (or a recipe) to `operands`. If the
// first operand is left out, the result is open.
//
// - `head` is the step for the operation itself. The fields that depend on the
//   operands don't need to be set, since this fills them in.
// - `types` has the types that the operands should have, as a string with one
//   code for each operand.
// - `result` is the type of the result.
//
// If 'A' appears in `types` or `result`, that type can be anything, but it has
// to be the same type everywhere that 'A' appears. For example, `when` can
// choose between two colors or two numbers, but not between a color and a
// number.
template<class... Operands>
constexpr expr
make_step(
    alia_style_step const& head,
    char const* types,
    char result,
    Operands const&... operands)
{
    // `n` is the number of operands that there should be, and `given` is the
    // number that there are. If there's one too few, it's the first one that's
    // missing.
    unsigned n = 0;
    while (types[n] != '\0')
        ++n;
    unsigned const given = sizeof...(Operands);
    bool const open = given + 1 == n;
    if (given != n && !open)
        formula_errors::wrong_number_of_operands();

    // Start with the step for the operation itself. Its operands go after it.
    expr e;
    e.steps[0] = head;
    e.steps[0].operand_count = uint8_t(n);
    e.count = 1;

    // Put the operands in an array, so that we can loop over them. (The null
    // pointer is only there because an array can't be empty.)
    //
    // Note that if the first operand is missing, `list[0]` is actually the
    // second operand, so its type is in `types[1]`. That's why the loops below
    // add 1 to the index when the `expr` is open.
    expr const* const list[] = {&operands..., nullptr};

    // Combine what we've learned about `previous` from each operand.
    for (unsigned i = 0; i != given; ++i)
        use_previous_as(e, list[i]->previous_type);

    // Figure out which type 'A' stands for this time, by looking at the
    // operands that are marked with it. If we know the type of any of them,
    // that's the answer. Otherwise, if one of them has the type of `previous`,
    // the answer is '?'. If we can't tell anything from the operands, it's
    // still 'A'.
    char any = 'A';
    for (unsigned i = 0; i != given; ++i)
    {
        if (types[i + (open ? 1 : 0)] != 'A')
            continue;
        char const type = list[i]->type;
        if (type != '?' && type != 'A')
            any = type;
        else if (type == '?' && any == 'A')
            any = '?';
    }

    // Check the type of each operand, and add its steps.
    for (unsigned i = 0; i != given; ++i)
    {
        char expected = types[i + (open ? 1 : 0)];
        if (expected == 'A')
            expected = any;
        // If the operand has the type of `previous`, then instead of checking
        // its type, we learn something about what `previous` has to be.
        if (list[i]->type == '?')
            use_previous_as(e, expected);
        else if (!fits(list[i]->type, expected))
            formula_errors::operand_has_the_wrong_type();
        append(e, *list[i]);
    }
    set_subtree_size(e);

    e.type = result == 'A' ? any : result;
    if (open)
    {
        e.open = true;
        e.hole = types[0] == 'A' ? any : types[0];
    }
    return e;
}

// Fill in the missing operand of `e` (which must be open) with `first`, and
// return the result.
//
// `piped` says whether this is because of a `|`. If so, the step is marked, so
// that tools can show the formula the way that it was written.
//
constexpr expr
fill_hole(expr const& e, expr const& first, bool piped)
{
    expr r;
    r.previous_type = e.previous_type;
    use_previous_as(r, first.previous_type);

    // Check that `first` has the type that `e` needs. If one of the two is the
    // type of `previous`, then the other one tells us what that type is.
    if (first.type == '?')
        use_previous_as(r, e.hole == '?' ? r.previous_type : e.hole);
    else if (e.hole == '?')
        use_previous_as(r, first.type);
    else if (!fits(first.type, e.hole))
        formula_errors::operand_has_the_wrong_type();

    // The step for the operation itself still comes first. Then comes the new
    // operand, followed by the operands that were already there.
    r.steps[0] = e.steps[0];
    if (piped)
        r.steps[0].flags = uint8_t(r.steps[0].flags | ALIA_STYLE_STEP_PIPED);
    r.count = 1;
    append(r, first);
    for (unsigned i = 1; i != e.count; ++i)
    {
        if (r.count == max_formula_steps)
            formula_errors::formula_is_too_long();
        r.steps[r.count++] = e.steps[i];
    }
    set_subtree_size(r);

    // If the type of the result depended on the missing operand, we can fill
    // that in now too.
    r.type = e.type == 'A' ? first.type : e.type;
    return r;
}

} // namespace detail

constexpr expr::expr(double x)
    : expr(
          detail::leaf(
              alia_style_step{
                  .op = ALIA_STYLE_OP_NUMBER, .value = {.number = float(x)}},
              'N'))
{
}

// Use `a` as the missing first operand of `f`. For example, `a | lighten(0.1)`
// means `lighten(a, 0.1)`.
constexpr expr
operator|(expr const& a, expr const& f)
{
    if (!f.open)
        formula_errors::pipe_has_nothing_to_fill();
    return detail::fill_hole(f, a, true);
}

// LEAVES

// These are the pieces of a formula that have no operands of their own.

// Make a constant color. `hex` is written as `0xRRGGBB`.
constexpr expr
rgb(std::uint32_t hex)
{
    return detail::leaf(
        alia_style_step{
            .op = ALIA_STYLE_OP_COLOR,
            .value
            = {.color
               = {uint8_t(hex >> 16), uint8_t(hex >> 8), uint8_t(hex), 255}}},
        'C');
}

// `none` is no color at all (i.e., it's fully transparent). For example, the
// fill of a button that only has a background when it's hovered starts out as
// this.
inline constexpr struct none_t
{
    constexpr
    operator expr() const
    {
        return detail::leaf(alia_style_step{.op = ALIA_STYLE_OP_COLOR}, 'C');
    }
} none{};

// `previous` is the definition that this formula replaces. It's for adjusting
// something without starting over. For example, in the formula for a paint,
// `previous | with_border(primary)` only changes the color of the border.
inline constexpr struct previous_t
{
    constexpr
    operator expr() const
    {
        return detail::leaf(
            alia_style_step{.op = ALIA_STYLE_OP_PREVIOUS}, '?');
    }
} previous{};

// `state` is a state that a component can be in. In a formula, it's a number:
// 1 if the component is in that state, and 0 if it isn't.
struct state
{
    alia_style_states bit;

    constexpr
    operator expr() const
    {
        return detail::leaf(
            alia_style_step{
                .op = ALIA_STYLE_OP_STATE, .value = {.state = bit}},
            'N');
    }
};
// These are the states that Alia defines.
inline constexpr state hovered{ALIA_STYLE_HOVERED};
inline constexpr state pressed{ALIA_STYLE_PRESSED};
inline constexpr state dragged{ALIA_STYLE_DRAGGED};
inline constexpr state focused{ALIA_STYLE_FOCUSED};
inline constexpr state focus_visible{ALIA_STYLE_FOCUS_VISIBLE};
inline constexpr state disabled{ALIA_STYLE_DISABLED};
inline constexpr state selected{ALIA_STYLE_SELECTED};
inline constexpr state invalid{ALIA_STYLE_INVALID};

// OPERATIONS

// `operation<Op>` is a function object for writing the operation `Op`. It can
// be called with all of the operation's operands. It can also be called
// without the first one, and then `|` has to supply it.
template<alia_style_op Op>
struct operation
{
    template<class... Operands>
    constexpr expr
    operator()(Operands const&... operands) const
    {
        return detail::make_step(
            alia_style_step{.op = Op},
            detail::op_type_table[Op].operands,
            detail::op_type_table[Op].result,
            expr(operands)...);
    }
};

// `a | when(c, b)` is `b` if the condition `c` is true. Otherwise, it's `a`.
//
// `b` can also be an adjustment to `a`. For example,
// `a | when(hovered, lighten(0.1))` lightens `a` when the component is
// hovered. Here, `lighten(0.1)` is missing its first operand, and `when` takes
// that to mean `a`.
//
constexpr expr
when(expr const& c, expr const& b)
{
    // If `b` is missing its first operand, fill it in with a `WORKING` step.
    // This is a placeholder that stands for `a`. (We don't have `a` yet, since
    // it's on the other side of the `|`. Using a placeholder also means that
    // the steps of `a` only appear once in the formula.)
    expr const filled
        = b.open
            ? detail::fill_hole(
                  b,
                  detail::leaf(
                      alia_style_step{.op = ALIA_STYLE_OP_WORKING}, b.hole),
                  false)
            : b;
    return operation<ALIA_STYLE_OP_WHEN>{}(c, filled);
}

// These are the operations themselves. They have the same names as in the
// formula language, and `ALIA_STYLE_OPS` describes what each one does.
// (`paint` is further down.)
inline constexpr operation<ALIA_STYLE_OP_OUTER> outer{};
inline constexpr operation<ALIA_STYLE_OP_BASE> base{};
inline constexpr operation<ALIA_STYLE_OP_THEME> theme{};
inline constexpr operation<ALIA_STYLE_OP_DARK_MODE> dark_mode{};
inline constexpr operation<ALIA_STYLE_OP_LIGHT_MODE> light_mode{};
inline constexpr operation<ALIA_STYLE_OP_WITH_BORDER> with_border{};
inline constexpr operation<ALIA_STYLE_OP_WITH_BORDER_WIDTH>
    with_border_width{};
inline constexpr operation<ALIA_STYLE_OP_WITH_GRADIENT> with_gradient{};
inline constexpr operation<ALIA_STYLE_OP_WITH_TEXT> with_text{};
inline constexpr operation<ALIA_STYLE_OP_POWER> pow{};
inline constexpr operation<ALIA_STYLE_OP_MIN> min{};
inline constexpr operation<ALIA_STYLE_OP_MAX> max{};
inline constexpr operation<ALIA_STYLE_OP_MIX> mix{};
inline constexpr operation<ALIA_STYLE_OP_TINT> tint{};
inline constexpr operation<ALIA_STYLE_OP_OKLCH> oklch{};
inline constexpr operation<ALIA_STYLE_OP_CHROMA> chroma{};
inline constexpr operation<ALIA_STYLE_OP_HUE> hue{};
inline constexpr operation<ALIA_STYLE_OP_LIGHTNESS> lightness{};
inline constexpr operation<ALIA_STYLE_OP_ON> on{};
inline constexpr operation<ALIA_STYLE_OP_LIGHTEN> lighten{};
inline constexpr operation<ALIA_STYLE_OP_DARKEN> darken{};
inline constexpr operation<ALIA_STYLE_OP_SET_LIGHTNESS> set_lightness{};
inline constexpr operation<ALIA_STYLE_OP_SHIFT> shift{};
inline constexpr operation<ALIA_STYLE_OP_CONTRAST> contrast{};
inline constexpr operation<ALIA_STYLE_OP_AWAY> away{};
inline constexpr operation<ALIA_STYLE_OP_SEPARATE> separate{};
inline constexpr operation<ALIA_STYLE_OP_ALPHA> alpha{};
inline constexpr operation<ALIA_STYLE_OP_SCALE_CHROMA> scale_chroma{};

constexpr expr
operator+(expr const& a, expr const& b)
{
    return operation<ALIA_STYLE_OP_ADD>{}(a, b);
}
constexpr expr
operator-(expr const& a, expr const& b)
{
    return operation<ALIA_STYLE_OP_SUBTRACT>{}(a, b);
}
constexpr expr
operator*(expr const& a, expr const& b)
{
    return operation<ALIA_STYLE_OP_MULTIPLY>{}(a, b);
}
constexpr expr
operator/(expr const& a, expr const& b)
{
    return operation<ALIA_STYLE_OP_DIVIDE>{}(a, b);
}

// `part_query<Part, Result>` is a function object for reading one part of a
// paint. `Result` is the type of that part.
template<alia_style_part Part, class Result>
struct part_query
{
    template<class... Operands>
    constexpr expr
    operator()(Operands const&... operands) const
    {
        return detail::make_step(
            alia_style_step{.op = ALIA_STYLE_OP_PART, .part = Part},
            "P",
            Result::code,
            expr(operands)...);
    }
};

// These also have the same names as in the formula language. See
// `ALIA_STYLE_PARTS` for what each part is.
inline constexpr part_query<ALIA_STYLE_FILL, color> fill_of{};
inline constexpr part_query<ALIA_STYLE_TEXT, color> text_of{};
inline constexpr part_query<ALIA_STYLE_BORDER, color> border_of{};
inline constexpr part_query<ALIA_STYLE_BORDER_WIDTH, number> border_width_of{};

// `paint` has two uses. It's the type of all paints (e.g., in
// `symbol<paint>`), and it's also how a formula makes one:
//
// - `paint(fill)` is a paint with a solid fill. The color of its text is
//   chosen to be readable on that fill.
// - `paint(fill, text)` also says what color the text is. It's short for
//   `paint(fill) | with_text(text)`.
//
// So when it's used in a formula, it's really a call to a constructor. The
// resulting object just holds the formula for the paint, and it converts to an
// `expr` so that it can be used like any other piece of a formula.
//
struct paint
{
    static constexpr char code = 'P';
    static constexpr alia_style_type type = ALIA_STYLE_PAINT;

    expr formula;

    explicit constexpr paint(expr const& fill)
        : formula(operation<ALIA_STYLE_OP_PAINT>{}(fill))
    {
    }
    constexpr paint(expr const& fill, expr const& text)
        : formula(paint(fill).formula | with_text(text))
    {
    }

    constexpr
    operator expr() const
    {
        return formula;
    }
};

// SYMBOLS

// `symbol<T>` lets a symbol be used in C++ formulas. `T` is the type of the
// symbol's value (e.g., `symbol<color>`).
template<class T>
struct symbol
{
    alia_style_symbol const* declaration;

    constexpr
    operator expr() const
    {
        return detail::leaf(
            alia_style_step{.op = ALIA_STYLE_OP_SYMBOL, .symbol = declaration},
            T::code);
    }
};

template<class Signature>
struct recipe;

// `recipe<R(P...)>` lets a recipe be called in C++ formulas. Its type is
// written like the type of a function. For example, a `recipe<paint(color)>`
// takes a color and returns a paint.
template<class R, class... P>
struct recipe<R(P...)>
{
    alia_style_symbol const* declaration;

    // Call the recipe. As with operations, the first argument can be left out,
    // and then `|` has to supply it.
    template<class... Arguments>
    constexpr expr
    operator()(Arguments const&... arguments) const
    {
        return detail::make_step(
            alia_style_step{.op = ALIA_STYLE_OP_CALL, .symbol = declaration},
            detail::parameter_codes<P...>,
            R::code,
            expr(arguments)...);
    }

    // If a recipe only has one parameter, it can be used after a `|` without
    // any parentheses. For example, `a | interaction` means the same thing as
    // `a | interaction()`.
    constexpr
    operator expr() const
        requires(sizeof...(P) == 1)
    {
        return (*this)();
    }
};

// DEFINITIONS

namespace detail {

// `steps_of` uses `signature` to call the lambda that a formula is written in.
//
// This is the version for ordinary symbols. `T` is the type of the symbol's
// value, and the lambda has no parameters.
//
template<class T>
struct signature
{
    using result = T;

    template<class F>
    static constexpr expr
    build(F f)
    {
        return f();
    }
};

// This is the version for recipes. The lambda has the same parameters as the
// recipe. We don't have any actual values for them here, so we pass in
// `PARAMETER` steps. When the recipe is called, these stand for the arguments
// of the call.
template<class R, class... P>
struct signature<R(P...)>
{
    using result = R;

    template<class F>
    static constexpr expr
    build(F f)
    {
        return build(f, std::make_index_sequence<sizeof...(P)>{});
    }

    template<class F, std::size_t... I>
    static constexpr expr
    build(F f, std::index_sequence<I...>)
    {
        return f(leaf(
            alia_style_step{
                .op = ALIA_STYLE_OP_PARAMETER, .value = {.index = I}},
            P::code)...);
    }
};

} // namespace detail

// Get the steps of a formula. The formula is written as a lambda that returns
// it, and the result is an array that's exactly the right size.
//
// `Signature` says what the formula is for. If it's for an ordinary symbol,
// this is the type of the symbol's value:
//
//     steps_of<color>([] { return surface | lighten(0.1); })
//
// If it's for a recipe, this is the type of the recipe, and the lambda has the
// same parameters as the recipe:
//
//     steps_of<paint(color)>([](expr accent) { return paint(accent); })
//
// The lambda can't capture anything. This is because the size of the array
// depends on what the lambda returns, so that has to be a constant, and a
// function's parameters never are. To get around this, we ignore the lambda
// that's passed in (which is why the parameter has no name) and make a new one
// from its type. That's only possible if it has no captures.
//
template<class Signature, class F>
consteval auto
steps_of(F)
{
    constexpr expr e = detail::signature<Signature>::build(F{});
    constexpr char type = detail::signature<Signature>::result::code;

    // The formula is finished, so now we can check it as a whole. We also know
    // what the type of `previous` is, so we can check how it was used.
    if (e.open)
        formula_errors::first_operand_is_missing();
    if (e.previous_type != '?' && e.previous_type != type)
        formula_errors::previous_is_used_as_the_wrong_type();
    if (!detail::fits(e.type, type))
        formula_errors::formula_has_the_wrong_type();

    // Copy the steps that are in use into an array without any extra space.
    std::array<alia_style_step, e.count> steps{};
    for (unsigned i = 0; i != e.count; ++i)
        steps[i] = e.steps[i];
    return steps;
}

}} // namespace alia::style
