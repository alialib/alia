#pragma once

#include <array>
#include <cstddef>
#include <string_view>

// This file provides readable names for C++ types (e.g., for labeling
// substrate fields in development tooling).

namespace alia {

namespace detail {

// Get the name of `T` as the compiler spells it in this function's signature.
template<class T>
constexpr std::string_view
raw_type_name()
{
#if defined(_MSC_VER) && !defined(__clang__)
    // e.g., "class std::basic_string_view<char,...> __cdecl
    // alia::detail::raw_type_name<int>(void)"
    std::string_view const signature = __FUNCSIG__;
    std::string_view const prefix = "raw_type_name<";
    std::size_t const first = signature.find(prefix) + prefix.size();
    std::size_t const last = signature.rfind(">(void)");
#else
    // e.g., "std::string_view alia::detail::raw_type_name() [T = int]" with
    // Clang, and "... [with T = int; std::string_view = ...]" with GCC
    std::string_view const signature = __PRETTY_FUNCTION__;
    std::string_view const prefix = "T = ";
    std::size_t const first = signature.find(prefix) + prefix.size();
    std::size_t last = signature.find("; ", first);
    if (last == std::string_view::npos)
        last = signature.rfind(']');
#endif
    return signature.substr(first, last - first);
}

// Determine if `c` can be part of an identifier.
constexpr bool
is_identifier_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= '0' && c <= '9') || c == '_';
}

// Copy `name` into `out` (if it isn't null), leaving out the keywords that
// MSVC puts before the names of classes and enums, and return the length of
// the result.
constexpr std::size_t
clean_type_name(std::string_view name, char* out)
{
    constexpr std::string_view keywords[]
        = {"class ", "struct ", "union ", "enum "};
    std::size_t length = 0;
    std::size_t i = 0;
    while (i != name.size())
    {
        bool skipped = false;
        if (i == 0 || !is_identifier_char(name[i - 1]))
        {
            for (std::string_view keyword : keywords)
            {
                if (name.substr(i).starts_with(keyword))
                {
                    i += keyword.size();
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

template<class T>
struct type_name_storage
{
    static constexpr std::string_view raw = raw_type_name<T>();

    static constexpr auto chars = [] {
        std::array<char, clean_type_name(raw, nullptr) + 1> result{};
        clean_type_name(raw, result.data());
        return result;
    }();
};

} // namespace detail

// Get a readable name for `T` (e.g., "int" or "alia::state_storage<int>"). The
// name has static storage duration. Its exact spelling depends on the
// compiler, so it's only meant for people to read.
template<class T>
constexpr char const*
type_name()
{
    return detail::type_name_storage<T>::chars.data();
}

} // namespace alia
