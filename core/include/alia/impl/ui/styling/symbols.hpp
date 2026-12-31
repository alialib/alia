#pragma once

// This file contains the C++ names for Alia's own style symbols, for use in
// formulas and styles (see formulas.hpp and styles.hpp). A symbol that belongs
// to a group is a member of an object (e.g., `button.accent`), so it's written
// the same way in C++ as it is in the formula language.
//
// These are all generated from the list in `alia/abi/ui/styling/symbols.h`,
// which also describes what each one is for.

#include <alia/abi/ui/styling/symbols.h>
#include <alia/impl/ui/styling/formulas.hpp>
#include <alia/impl/ui/styling/styles.hpp>

namespace alia { namespace style {

namespace detail {

// `handle<T>` is the C++ type that refers to a symbol of type `T`. (`T` is
// written as it is in `ALIA_STYLE_SYMBOLS`.)
template<class T>
struct handle_type
{
    using type = symbol<T>;
};
template<class R, class... P>
struct handle_type<R(P...)>
{
    using type = recipe<R(P...)>;
};
template<>
struct handle_type<named_style>
{
    using type = named_style;
};
template<class T>
using handle = typename handle_type<T>::type;

// These are the types of the individual symbols (e.g., `button_accent_type` is
// `color`). The core uses them to check the default definitions.
//
// They're also used for the members below, because some of those have the same
// names as types (e.g., `button.paint`). Inside of that struct, `paint` is the
// member. Writing `style::type` in the macro would get around that for most
// types, but it doesn't reach the parameters of a recipe. For example, in
// `style::paint(paint)`, the second `paint` would still be the member.
//
#define ALIA_STYLE_X_SYMBOL(name, type, description) using name##_type = type;
#define ALIA_STYLE_X_NOTHING(...)
#define ALIA_STYLE_X_MEMBER(group, name, type, description)                   \
    using group##_##name##_type = type;
ALIA_STYLE_SYMBOLS(
    ALIA_STYLE_X_SYMBOL,
    ALIA_STYLE_X_NOTHING,
    ALIA_STYLE_X_SYMBOL,
    ALIA_STYLE_X_MEMBER,
    ALIA_STYLE_X_NOTHING)
#undef ALIA_STYLE_X_SYMBOL
#undef ALIA_STYLE_X_NOTHING
#undef ALIA_STYLE_X_MEMBER

} // namespace detail

// These are the symbols themselves. Each named group is an object with its
// symbols as members. If the group's name is also a symbol, the object works
// as that symbol too, since it inherits from it. `get_group` gets the group
// that an object stands for (e.g., for `reset(button)`).
#define ALIA_STYLE_X_SYMBOL(name, type, description)                          \
    inline constexpr detail::handle<detail::name##_type> name{                \
        &alia_style_##name};
#define ALIA_STYLE_X_GROUP(group)                                             \
    struct group##_symbols                                                    \
    {
#define ALIA_STYLE_X_SYMBOL_AND_GROUP(group, type, description)               \
    struct group##_symbols : detail::handle<detail::group##_type>             \
    {                                                                         \
        constexpr group##_symbols()                                           \
            : detail::handle<detail::group##_type>{&alia_style_##group}       \
        {                                                                     \
        }
#define ALIA_STYLE_X_MEMBER(group, name, type, description)                   \
    detail::handle<detail::group##_##name##_type> name{                       \
        &alia_style_##group##_##name};
#define ALIA_STYLE_X_END_GROUP(group, contents)                               \
    }                                                                         \
    ;                                                                         \
    inline constexpr group##_symbols group{};                                 \
    constexpr alia_style_group const*                                         \
    get_group(group##_symbols const&)                                         \
    {                                                                         \
        return &alia_style_##group##_group;                                   \
    }
ALIA_STYLE_SYMBOLS(
    ALIA_STYLE_X_SYMBOL,
    ALIA_STYLE_X_GROUP,
    ALIA_STYLE_X_SYMBOL_AND_GROUP,
    ALIA_STYLE_X_MEMBER,
    ALIA_STYLE_X_END_GROUP)
#undef ALIA_STYLE_X_SYMBOL
#undef ALIA_STYLE_X_GROUP
#undef ALIA_STYLE_X_SYMBOL_AND_GROUP
#undef ALIA_STYLE_X_MEMBER
#undef ALIA_STYLE_X_END_GROUP

}} // namespace alia::style
