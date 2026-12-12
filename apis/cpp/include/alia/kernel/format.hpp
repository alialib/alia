#pragma once

#include <alia/kernel/text_buffer.hpp>

#include <algorithm>
#include <cstddef>
#include <format>

// This file defines `format`, which formats text in the style of `std::format`
// into a text buffer. It's kept apart from `alia/kernel/text_buffer.hpp`
// because `<format>` is expensive to include.

namespace alia {

// default capacity of the fixed text buffers behind `format` (in bytes,
// including the terminator)
inline constexpr std::size_t default_text_capacity = 32;

namespace detail {

// Format `args` according to `fmt` and store the result in `buffer`.
template<std::size_t Capacity, class... Args>
void
write_format(
    kernel_context ctx,
    alia_text_buffer& buffer,
    std::format_string<text_value_t<Args> const&...> fmt,
    Args const&... args)
{
    char chars[Capacity];
    auto const result = std::format_to_n(
        chars, std::ptrdiff_t(Capacity - 1), fmt, read_text_argument(args)...);
    // The text must fit in the buffer.
    ALIA_ASSERT(std::size_t(result.size) < Capacity);
    alia_text_buffer_assign(
        ctx,
        &buffer,
        chars,
        std::min<std::size_t>(std::size_t(result.size), Capacity - 1));
}

} // namespace detail

// Format text according to `fmt` (as `std::format` does) into a fixed text
// buffer of `Capacity` bytes and return it as a text input signal.
//
// The arguments must be arithmetic values, enumerations (with a specialization
// of `std::formatter`) or signals. (Strings must be passed as signals, e.g.,
// `value("...")`, so that they're compared by value ID rather than by
// content.) Plain arguments are kept by value and
// signals by value ID, and the text is only formatted on refresh passes where
// an argument changed. If a signal has no value, the text is empty.
template<std::size_t Capacity = default_text_capacity, class... Args>
ALIA_ALWAYS_INLINE alia_text_input_signal
format(
    kernel_context ctx,
    std::format_string<detail::text_value_t<Args> const&...> fmt,
    Args const&... args)
{
    static_assert(
        (detail::text_argument<Args> && ...),
        "format arguments must be arithmetic values, enumerations or signals "
        "(e.g., value(\"...\") for a string)");
    begin_core_component(ctx, "format");
    alia_text_input_signal const text = detail::cached_text<Capacity>(
        ctx,
        [&](alia_text_buffer& buffer) {
            detail::write_format<Capacity>(ctx, buffer, fmt, args...);
        },
        args...);
    end_core_component(ctx);
    return text;
}

} // namespace alia
