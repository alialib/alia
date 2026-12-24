#pragma once

#include <alia/abi/base/introspection.h>

#include <array>
#include <cstddef>
#include <string_view>

// This file provides readable names for C++ types (e.g., for labeling
// substrate fields in development tooling).

namespace alia {

namespace detail {

// GCC leaves out a type's namespace if it's the one that the function is in, so
// this function has a namespace of its own (with no types in it).
namespace spelling {

// Get the name of `T` as the compiler spells it in this function's signature.
template<class T>
constexpr std::string_view
raw_type_name()
{
#if defined(_MSC_VER) && !defined(__clang__)
    // e.g., "class std::basic_string_view<char,...> __cdecl
    // alia::detail::spelling::raw_type_name<int>(void)"
    std::string_view const signature = __FUNCSIG__;
    std::string_view const prefix = "raw_type_name<";
    std::size_t const first = signature.find(prefix) + prefix.size();
    std::size_t const last = signature.rfind(">(void)");
#else
    // e.g., "std::string_view alia::detail::spelling::raw_type_name() [T =
    // int]" with Clang, and "... [with T = int; std::string_view = ...]" with
    // GCC
    std::string_view const signature = __PRETTY_FUNCTION__;
    std::string_view const prefix = "T = ";
    std::size_t const first = signature.find(prefix) + prefix.size();
    std::size_t last = signature.find("; ", first);
    if (last == std::string_view::npos)
        last = signature.rfind(']');
#endif
    return signature.substr(first, last - first);
}

} // namespace spelling

// Determine if `c` can be part of an identifier.
constexpr bool
is_identifier_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= '0' && c <= '9') || c == '_';
}

// Copy `name` into `out` (if it isn't null), leaving out the keywords that
// MSVC puts before the names of classes and enums and Alia's own prefixes
// (`alia::detail::`, `alia::` and `alia_`), and return the length of the
// result. The prefixes are left out wherever they start a name (e.g., in
// template arguments), since a name's module says that it's Alia's (see
// "Modules and names" in `docs/design/inspection.md`).
constexpr std::size_t
clean_type_name(std::string_view name, char* out)
{
    constexpr std::string_view omitted[]
        = {"class ",
           "struct ",
           "union ",
           "enum ",
           "alia::detail::",
           "alia::",
           "alia_"};
    std::size_t length = 0;
    std::size_t i = 0;
    while (i != name.size())
    {
        bool skipped = false;
        if (i == 0 || !(is_identifier_char(name[i - 1]) || name[i - 1] == ':'))
        {
            for (std::string_view prefix : omitted)
            {
                if (name.substr(i).starts_with(prefix))
                {
                    i += prefix.size();
                    skipped = true;
                    break;
                }
            }
        }
        if (skipped)
            continue;
        if (out)
            out[length] = name[i];
        ++length;
        ++i;
    }
    return length;
}

// Determine if `name` (as `raw_type_name` gives it) names one of Alia's own
// types, i.e., if its outermost type has one of Alia's prefixes.
constexpr bool
is_alia_type_name(std::string_view name)
{
    constexpr std::string_view keywords[]
        = {"class ", "struct ", "union ", "enum "};
    for (std::string_view keyword : keywords)
    {
        if (name.starts_with(keyword))
        {
            name.remove_prefix(keyword.size());
            break;
        }
    }
    return name.starts_with("alia::") || name.starts_with("alia_");
}

template<class T>
struct type_name_storage
{
    static constexpr std::string_view raw = spelling::raw_type_name<T>();

    static constexpr auto chars = [] {
        std::array<char, clean_type_name(raw, nullptr) + 1> result{};
        clean_type_name(raw, result.data());
        return result;
    }();
};

} // namespace detail

// Get a readable name for `T` (e.g., "int" or "state<int>" for
// `alia::detail::state<int>`), without Alia's own prefixes. The name has
// static storage duration. Its exact spelling depends on the compiler, so
// it's only meant for people to read.
template<class T>
constexpr char const*
type_name()
{
    return detail::type_name_storage<T>::chars.data();
}

// Get the module that defines `T`, which is the module that defines its
// outermost type (e.g., Alia's for `alia::detail::state<acme::point>`). For
// now, that's Alia's module for Alia's own types and null (the
// application's) for any other type. (See "Modules and names" in
// `docs/design/inspection.md`.)
template<class T>
constexpr alia_module const*
type_module()
{
    return detail::is_alia_type_name(detail::type_name_storage<T>::raw)
             ? &alia_core_module
             : nullptr;
}

} // namespace alia
