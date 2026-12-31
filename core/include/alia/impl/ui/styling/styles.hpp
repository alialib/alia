#pragma once

// This file is for writing styles in C++. For example:
//
//     apply(button.quiet) & set(button.accent, danger)
//
// A style is a list of modifications (see `alia_style_mod`), and each function
// here makes one of them:
//
// - `set(s, x)` redefines the symbol `s`.
// - `apply(s)` does everything that the named style `s` does.
// - `reset(s)` goes back to the theme's definition of `s`.
//
// If the new definition of a symbol refers to the symbol itself, it means the
// definition that's being replaced. For example,
// `set(primary, primary | darken(0.1))` makes `primary` darker than it was.
//
// `&` joins them into a longer list. The modifications in a list are done in
// order, so if two of them set the same symbol, the later one wins.
//
// The modifications that make up a style are ordinary values, so a style can
// be written directly in the code that shows the UI. That code runs often, so
// the compiler works out the steps of any formulas in it. (See "Formulas built
// at compile time" in docs/design/style_model.md.)

#include <alia/abi/base/color.h>
#include <alia/abi/ui/styling/declarations.h>
#include <alia/impl/kernel/substrate.hpp>
#include <alia/impl/ui/styling/formulas.hpp>

#include <bit>
#include <cstring>
#include <source_location>
#include <type_traits>

namespace alia { namespace style {

// `named_style` refers to a named style (e.g., `button.quiet`). It isn't a
// value, so it can't be used in a formula.
struct named_style
{
    alia_style_symbol const* declaration;
};

// the most steps that a formula can have when it's written directly in a call
// to `set` - The steps are stored in the style itself, so there has to be room
// for this many in every style that's written that way. A longer formula can
// be written as a lambda (see `set`).
inline constexpr unsigned max_inline_steps = 12;

namespace formula_errors {
// A formula that's written directly in a call to `set` has more than
// `max_inline_steps` steps. Write it as a lambda instead (see `set`).
void
formula_is_too_long_to_be_inline();
} // namespace formula_errors

// LISTS OF MODIFICATIONS

// `lowered_style` turns a list of modifications into an `alia_style`, which is
// the form that the C ABI takes.
//
// The `alia_style` points to things inside of this object, so it can only be
// used for as long as this exists.
//
template<class Mods>
struct lowered_style;

namespace detail {

struct nothing
{
};

// The types below are the different kinds of lists. They all have the
// following members:
//
// - `mod_count` is the number of modifications in the list.
//
// - `can_be_carried` says whether they all set numbers or colors. (See
//   `carry`.)
//
// - `lowered_data` is the type of whatever the lowered modifications point to
//   (i.e., the steps of formulas, and nested styles).
//
// - `write(out, data)` lowers the modifications. It writes them to the array
//   at `out`, and it writes what they point to in `data`.

// a single modification that doesn't need any other data - `T` is the type of
// the symbol that it sets, or `nothing` if it does something else.
template<class T>
struct plain_mod
{
    static constexpr unsigned mod_count = 1;
    static constexpr bool can_be_carried
        = std::is_same_v<T, number> || std::is_same_v<T, color>;
    using lowered_data = nothing;

    alia_style_mod mod;

    constexpr void
    write(alia_style_mod* out, lowered_data&) const
    {
        *out = mod;
    }
};

// `packed_step` is an `alia_style_step` with its value stored as plain bits
// instead of as a union.
//
// This exists because of a bug in MSVC (as of 19.43). When a `consteval`
// function returns a union, MSVC always treats it as if its first member was
// the active one. In a step, that's the `float`. So a step count of 6 silently
// turns into the bits of 6.0f, and a color doesn't compile at all. (This
// doesn't happen if the result initializes a `constexpr` variable, so
// `steps_of` isn't affected.)
//
struct packed_step
{
    alia_style_op op;
    uint8_t flags;
    uint8_t operand_count;
    alia_style_part part;
    uint32_t value;
    alia_style_symbol const* symbol;
};

constexpr packed_step
pack_step(alia_style_step const& step)
{
    // At compile time, we can only read the member that's active, and which
    // one that is depends on what kind of step it is.
    uint32_t value = 0;
    if (step.operand_count != 0)
        value = step.value.subtree_size;
    else if (step.op == ALIA_STYLE_OP_NUMBER)
        value = std::bit_cast<uint32_t>(step.value.number);
    else if (step.op == ALIA_STYLE_OP_COLOR)
        value = std::bit_cast<uint32_t>(step.value.color);
    else if (step.op == ALIA_STYLE_OP_STATE)
        value = step.value.state;
    else if (step.op == ALIA_STYLE_OP_PARAMETER)
        value = step.value.index;
    return {
        step.op,
        step.flags,
        step.operand_count,
        step.part,
        value,
        step.symbol};
}

// Do the reverse of `pack_step`.
constexpr alia_style_step
unpack_step(packed_step const& packed)
{
    alia_style_step step{
        .op = packed.op,
        .flags = packed.flags,
        .operand_count = packed.operand_count,
        .part = packed.part,
        .symbol = packed.symbol};
    if (packed.operand_count != 0)
        step.value = {.subtree_size = packed.value};
    else if (packed.op == ALIA_STYLE_OP_NUMBER)
        step.value = {.number = std::bit_cast<float>(packed.value)};
    else if (packed.op == ALIA_STYLE_OP_COLOR)
        step.value = {.color = std::bit_cast<alia_srgba8>(packed.value)};
    else if (packed.op == ALIA_STYLE_OP_STATE)
        step.value = {.state = packed.value};
    else if (packed.op == ALIA_STYLE_OP_PARAMETER)
        step.value = {.index = packed.value};
    return step;
}

// a modification that sets a symbol to a formula, along with the steps of the
// formula - `T` is the type of the symbol.
template<class T>
struct inline_formula_mod
{
    static constexpr unsigned mod_count = 1;
    static constexpr bool can_be_carried = plain_mod<T>::can_be_carried;
    struct lowered_data
    {
        alia_style_step steps[max_inline_steps];
    };

    // This doesn't point to its steps yet, since they still have to be
    // unpacked.
    alia_style_mod mod;
    packed_step steps[max_inline_steps];

    constexpr void
    write(alia_style_mod* out, lowered_data& data) const
    {
        // Unpacking a step doesn't change any of its bytes, so at run time, we
        // can just copy them. That's several times faster on MSVC.
        static_assert(sizeof(packed_step) == sizeof(alia_style_step));
        if (std::is_constant_evaluated())
        {
            for (unsigned i = 0; i != mod.definition.step_count; ++i)
                data.steps[i] = unpack_step(steps[i]);
        }
        else
        {
            std::memcpy(data.steps, steps, sizeof(steps));
        }
        *out = mod;
        out->definition.data = {.steps = data.steps};
    }
};

// a modification that redefines a named style as `Mods`
template<class Mods>
struct nested_mod
{
    static constexpr unsigned mod_count = 1;
    static constexpr bool can_be_carried = false;
    using lowered_data = lowered_style<Mods>;

    // This doesn't point to the nested style yet, since that still has to be
    // lowered.
    alia_style_mod mod;
    Mods mods;

    constexpr void
    write(alia_style_mod* out, lowered_data& data) const
    {
        data.lower(mods);
        *out = mod;
        // (This sets the whole union because MSVC fails with an internal error
        // if this just sets `data.style` in a constant.)
        out->definition.data = {.style = &data.style};
    }
};

// two lists, one after the other
template<class A, class B>
struct joined_mods
{
    static constexpr unsigned mod_count = A::mod_count + B::mod_count;
    static constexpr bool can_be_carried
        = A::can_be_carried && B::can_be_carried;
    struct lowered_data
    {
        typename A::lowered_data a;
        typename B::lowered_data b;
    };

    A a;
    B b;

    constexpr void
    write(alia_style_mod* out, lowered_data& data) const
    {
        a.write(out, data.a);
        b.write(out + A::mod_count, data.b);
    }
};

// a list whose values are kept by popups
template<class Mods>
struct carried_mods
{
    static constexpr unsigned mod_count = Mods::mod_count;
    static constexpr bool can_be_carried = true;
    using lowered_data = typename Mods::lowered_data;

    Mods mods;

    constexpr void
    write(alia_style_mod* out, lowered_data& data) const
    {
        mods.write(out, data);
        for (unsigned i = 0; i != mod_count; ++i)
            out[i].flags |= ALIA_STYLE_MOD_IS_CARRIED;
    }
};

} // namespace detail

// `mod_list` is any list of modifications, including a single one.
template<class T>
concept mod_list = requires {
    T::mod_count;
    typename T::lowered_data;
};

template<class Mods>
struct lowered_style
{
    alia_style_mod mods[Mods::mod_count]{};
    typename Mods::lowered_data data{};
    alia_style style{};

    constexpr lowered_style() = default;
    explicit constexpr lowered_style(Mods const& list)
    {
        lower(list);
    }

    // This points to itself, so it can't be copied.
    lowered_style(lowered_style const&) = delete;
    lowered_style&
    operator=(lowered_style const&)
        = delete;

    constexpr void
    lower(Mods const& list)
    {
        list.write(mods, data);
        style = alia_style{.mods = mods, .mod_count = Mods::mod_count};
    }
};

// Join two lists. The modifications in `b` come after the ones in `a`.
template<mod_list A, mod_list B>
constexpr detail::joined_mods<A, B>
operator&(A const& a, B const& b)
{
    return {a, b};
}

// MODIFICATIONS

namespace detail {

// the steps of the formula that a lambda of type `F` returns
template<class Signature, class F>
inline constexpr auto static_steps = steps_of<Signature>(F{});

// Make a modification that sets a symbol to the formula that `F` returns.
template<class Signature, class F>
constexpr plain_mod<Signature>
set_to_lambda(
    alia_style_symbol const* symbol, std::source_location const& location)
{
    static_assert(
        std::is_empty_v<F>,
        "This isn't something that the symbol can be set to. (If it's a "
        "lambda, it can't have any captures.)");
    return {alia_style_mod{
        .symbol = symbol,
        .definition
        = {.kind = ALIA_STYLE_FORMULA,
           .step_count = uint32_t(static_steps<Signature, F>.size()),
           .data = {.steps = static_steps<Signature, F>.data()}},
        .site = make_site(location)}};
}

// Make a modification that sets a color to a constant. `rgb` is linear.
inline plain_mod<color>
set_to_constant(
    alia_style_symbol const* symbol,
    alia_rgb rgb,
    float opacity,
    std::source_location const& location)
{
    return {alia_style_mod{
        .symbol = symbol,
        .definition
        = {.kind = ALIA_STYLE_CONSTANT,
           .constant
           = {.type = ALIA_STYLE_COLOR,
              .number = opacity,
              .color = alia_oklab_from_rgb(rgb)}},
        .site = make_site(location)}};
}

} // namespace detail

// Set a symbol to a formula. For example:
//
//     set(button.paint, button.paint | with_border(primary))
//
// The compiler works out the steps of the formula, so everything in it has to
// be known at compile time. To use a value that's only known at run time, make
// it a symbol, use that symbol in the formula, and set it to the value (using
// one of the functions below).
//
template<class T>
consteval detail::inline_formula_mod<T>
set(symbol<T> s,
    expr const& formula,
    std::source_location const& location = std::source_location::current())
{
    detail::check_formula(formula, T::code);
    if (formula.count > max_inline_steps)
        formula_errors::formula_is_too_long_to_be_inline();

    detail::inline_formula_mod<T> m{
        .mod
        = {.symbol = s.declaration,
           .definition
           = {.kind = ALIA_STYLE_FORMULA, .step_count = formula.count},
           .site = make_site(location)},
        .steps = {}};
    for (unsigned i = 0; i != formula.count; ++i)
        m.steps[i] = detail::pack_step(formula.steps[i]);
    return m;
}

// Set a symbol to a formula that's written as a lambda (as in `steps_of`).
// This is for formulas that are too long to be written directly.
template<class T, class F>
    requires(!std::is_convertible_v<F, expr>)
constexpr detail::plain_mod<T>
set(symbol<T> s,
    F,
    std::source_location const& location = std::source_location::current())
{
    return detail::set_to_lambda<T, F>(s.declaration, location);
}

// Set a recipe to a formula. The formula has to be written as a lambda with
// the same parameters as the recipe. For example:
//
//     set(ghost, [](expr accent) {
//         return ghost(accent) | with_border(accent);
//     })
//
// Inside of the lambda, `ghost` is the old version of the recipe. It can be
// called with other arguments as well. For example,
// `ghost(accent | darken(0.1))` is the old recipe with a darker accent.
//
template<class Signature, class F>
constexpr detail::plain_mod<Signature>
set(recipe<Signature> r,
    F,
    std::source_location const& location = std::source_location::current())
{
    return detail::set_to_lambda<Signature, F>(r.declaration, location);
}

// Set a number. `x` can be a run-time value.
constexpr detail::plain_mod<number>
set(symbol<number> s,
    double x,
    std::source_location const& location = std::source_location::current())
{
    return {alia_style_mod{
        .symbol = s.declaration,
        .definition
        = {.kind = ALIA_STYLE_CONSTANT,
           .constant = {.type = ALIA_STYLE_NUMBER, .number = float(x)}},
        .site = make_site(location)}};
}

// Set a color to a run-time value.
inline detail::plain_mod<color>
set(symbol<color> s,
    alia_srgb8 c,
    std::source_location const& location = std::source_location::current())
{
    return detail::set_to_constant(
        s.declaration, alia_rgb_from_srgb8(c), 1, location);
}
inline detail::plain_mod<color>
set(symbol<color> s,
    alia_srgba8 c,
    std::source_location const& location = std::source_location::current())
{
    return detail::set_to_constant(
        s.declaration,
        alia_rgb_from_srgb8({c.r, c.g, c.b}),
        float(c.a) / 255,
        location);
}

// Set a named style to a new list of modifications. To add to what the style
// did before, apply it in its own definition. For example, this keeps the
// theme's quiet buttons and only changes their corners:
//
//     set(button.quiet, apply(button.quiet) & set(button.radius, 0))
//
template<mod_list Mods>
constexpr detail::nested_mod<Mods>
set(named_style s,
    Mods const& mods,
    std::source_location const& location = std::source_location::current())
{
    return {
        alia_style_mod{
            .symbol = s.declaration,
            .definition = {.kind = ALIA_STYLE_NESTED},
            .site = make_site(location)},
        mods};
}

// Do everything that a named style does. This uses the definition that the
// named style has where the resulting style is entered. (In the definition of
// the same named style, it uses the definition that's being replaced.)
constexpr detail::plain_mod<detail::nothing>
apply(
    named_style s,
    std::source_location const& location = std::source_location::current())
{
    return {alia_style_mod{
        .symbol = s.declaration,
        .definition = {.kind = ALIA_STYLE_APPLY},
        .site = make_site(location)}};
}

namespace detail {

constexpr plain_mod<nothing>
reset_symbol(
    alia_style_symbol const* symbol, std::source_location const& location)
{
    return {alia_style_mod{
        .symbol = symbol,
        .definition = {.kind = ALIA_STYLE_RESET},
        .site = make_site(location)}};
}

} // namespace detail

// Go back to the theme's definition of a symbol, whatever has redefined it
// since.
template<class T>
constexpr detail::plain_mod<detail::nothing>
reset(
    symbol<T> s,
    std::source_location const& location = std::source_location::current())
{
    return detail::reset_symbol(s.declaration, location);
}
template<class Signature>
constexpr detail::plain_mod<detail::nothing>
reset(
    recipe<Signature> r,
    std::source_location const& location = std::source_location::current())
{
    return detail::reset_symbol(r.declaration, location);
}
constexpr detail::plain_mod<detail::nothing>
reset(
    named_style s,
    std::source_location const& location = std::source_location::current())
{
    return detail::reset_symbol(s.declaration, location);
}

// Go back to the theme's definitions of everything in a group. For example,
// `reset(button)` means "the theme's own buttons".
//
// Some groups have the same name as a symbol. This resets the whole group, so
// `reset(text)` also resets `text.muted`.
//
// (`get_group` is defined along with each group. See symbols.hpp.)
//
template<class Group>
    requires requires(Group const& g) { get_group(g); }
constexpr detail::plain_mod<detail::nothing>
reset(
    Group const& g,
    std::source_location const& location = std::source_location::current())
{
    return {alia_style_mod{
        .group = get_group(g),
        .definition = {.kind = ALIA_STYLE_RESET},
        .site = make_site(location)}};
}

// Let popups keep the values that `mods` sets. Normally, a popup doesn't get
// anything from the place where it's declared. (See "Base scopes" in
// docs/design/style_model.md.)
//
// This only works for numbers and colors.
//
template<mod_list Mods>
constexpr detail::carried_mods<Mods>
carry(Mods const& mods)
{
    static_assert(
        Mods::can_be_carried,
        "Popups can only keep numbers and colors, so everything in here has "
        "to be a `set` of one of those.");
    return {mods};
}

}} // namespace alia::style
