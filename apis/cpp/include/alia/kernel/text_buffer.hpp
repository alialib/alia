#pragma once

#include <alia/abi/kernel/text_buffer.h>
#include <alia/base/ids.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/signals/core.hpp>
#include <alia/kernel/substrate.hpp>

#include <charconv>
#include <cstddef>
#include <cstring>
#include <limits>
#include <new>
#include <source_location>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>

// This file defines C++ helpers for text buffers (see
// `alia/abi/kernel/text_buffer.h`), including `as_text`, which converts single
// values to text. The machinery that they share is also used by `format` (in
// `alia/kernel/format.hpp`), which is kept apart because `<format>` is
// expensive to include.
//
// These helpers keep their arguments rather than their output, so a call site
// only does real work on refresh passes where an argument changed. Plain
// arguments are kept by value and signals by value ID. Strings are only taken
// as signals, so that they're compared by value ID rather than by content.

namespace alia {

// `text_cache<Values...>` names the substrate fields that keep text that's a
// function of values of types `Values` (for inspection). It's never defined.
template<class... Values>
struct text_cache;

namespace detail {

// `text_input<Arg>` is what a call site keeps for each of its arguments to
// tell whether it changed since the last refresh pass.
template<class Arg>
struct text_input;

// Plain arguments are kept by value. Floating point values are compared by
// their bits, so that 0 and -0 (which are written differently) differ, and a
// NaN matches itself.
template<class Arg>
    requires std::is_arithmetic_v<Arg> || std::is_enum_v<Arg>
struct text_input<Arg>
{
    // Capture `arg`. Return whether it differs from the captured value.
    bool
    update(Arg const& arg, bool&, kernel_context)
    {
        bool same;
        if constexpr (std::is_floating_point_v<Arg>)
        {
            same = std::memcmp(&last_, &arg, sizeof(Arg)) == 0;
        }
        else
        {
            same = last_ == arg;
        }
        if (same)
            return false;
        last_ = arg;
        return true;
    }

 private:
    Arg last_{};
};

// Signals are kept by value ID, so they're only read when their value ID
// changes.
template<view_signal Arg>
struct text_input<Arg>
{
    // Capture the value ID of `arg`. Return whether it differs from the
    // captured one. If `arg` has no value, clear `ready`.
    bool
    update(Arg const& arg, bool& ready, kernel_context ctx)
    {
        if (!signal_has_value(arg))
        {
            ready = false;
            if (id_.empty())
                return false;
            id_.clear(substrate_allocator(ctx));
            return true;
        }
        auto const id = arg.value_id();
        if (id_.matches(id))
            return false;
        id_.capture(id, substrate_allocator(ctx));
        return true;
    }

 private:
    captured_id<typename Arg::value_id_type> id_;
};

template<class Arg>
concept text_argument
    = std::is_arithmetic_v<Arg> || std::is_enum_v<Arg> || view_signal<Arg>;

// the type of the value that an argument of type `Arg` supplies
template<class Arg>
struct text_value
{
    using type = Arg;
};
template<view_signal Arg>
struct text_value<Arg>
{
    using type = typename Arg::value_type;
};
template<class Arg>
using text_value_t = typename text_value<Arg>::type;

template<class Arg>
Arg const&
read_text_argument(Arg const& arg)
{
    return arg;
}
template<view_signal Arg>
typename Arg::value_type const&
read_text_argument(Arg const& arg)
{
    return read_signal(arg);
}

// everything that a call site keeps for text that's a function of `Args`
template<std::size_t Capacity, class... Args>
struct cached_text_storage
{
    std::tuple<text_input<Args>...> inputs;
    // whether `inputs` have been captured
    bool captured = false;
    alia_text_buffer buffer;
    char chars[Capacity];
};

// Report the text that `field` (a `Storage`) holds, and the parts of its
// revision.
template<class Storage>
void
describe_cached_text(void const* field, alia_value_sink const* sink)
{
    auto const& storage = *static_cast<Storage const*>(field);
    alia_report_string(
        sink, nullptr, storage.buffer.chars, storage.buffer.length);
    alia_report_uint(sink, "revision", storage.buffer.revision >> 1);
    alia_report_bool(
        sink, "valid", alia_text_buffer_has_text(&storage.buffer));
}

// field type for the storage of a call site whose text is a function of
// `Args` - Storage that doesn't need destruction has no cleanup function,
// which is cheaper. The storage is a cache with the block lifetime, since a
// reset would start its buffer's revision over, and a consumer may have seen
// the old one (see "Value IDs" in docs/design/ids_and_routing.md).
template<class Storage, class... Args>
inline constexpr alia_substrate_field_type cached_text_field_type
    = {.alignment = alignof(Storage),
       .size = sizeof(Storage),
       .cleanup = std::is_trivially_destructible_v<Storage>
                    ? nullptr
                    : object_cleanup<Storage>,
       .module = type_module<text_cache<text_value_t<Args>...>>(),
       .name = type_name<text_cache<text_value_t<Args>...>>(),
       .describe = describe_cached_text<Storage>,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_CACHE,
       .doc
       = "keeps text and what it was made from, so that the text is "
         "only rewritten when an input changes"};

// Use the storage for a call site whose text is a function of `Args`.
template<class Storage, std::size_t Capacity, class... Args>
ALIA_ALWAYS_INLINE Storage&
use_cached_text_storage(kernel_context ctx)
{
    alia_substrate_field_use const use = alia_substrate_use_inline(
        ctx,
        &cached_text_field_type<Storage, Args...>,
        make_site(std::source_location::current()));
    auto* const storage = static_cast<Storage*>(use.ptr);
    if (alia_substrate_field_is_new(use))
    {
        new (storage) Storage();
        alia_text_buffer_init(
            &storage->buffer, storage->chars, uint32_t(Capacity));
    }
    return *storage;
}

template<class Storage, class... Args, std::size_t... Indices>
ALIA_ALWAYS_INLINE bool
update_text_inputs(
    Storage& storage,
    bool& ready,
    kernel_context ctx,
    std::index_sequence<Indices...>,
    Args const&... args)
{
    bool changed = false;
    ((changed |= std::get<Indices>(storage.inputs).update(args, ready, ctx)),
     ...);
    return changed;
}

// Use the text buffer of a call site whose text is a function of `args` and
// return its text. On refresh passes where an argument changed (and whenever
// the buffer has no text), call `write(buffer)` to write the new text, or
// write empty text if a signal argument has no value.
//
// This is forced inline because it's taken on every pass, and the real work
// is in `write`, which is only called when something changed.
template<std::size_t Capacity, class Write, class... Args>
ALIA_ALWAYS_INLINE alia_text_input_signal
cached_text(kernel_context ctx, Write const& write, Args const&... args)
{
    static_assert(Capacity >= 1 && Capacity <= UINT32_MAX);
    using storage_type = cached_text_storage<Capacity, Args...>;
    storage_type& storage
        = use_cached_text_storage<storage_type, Capacity, Args...>(ctx);
    alia_text_buffer& buffer = storage.buffer;
    if (is_refresh_event(ctx) || !alia_text_buffer_has_text(&buffer))
    {
        bool ready = true;
        bool const changed = update_text_inputs(
            storage, ready, ctx, std::index_sequence_for<Args...>{}, args...);
        if (changed || !storage.captured
            || !alia_text_buffer_has_text(&buffer))
        {
            storage.captured = true;
            if (ready)
                write(buffer);
            else
                alia_text_buffer_assign(ctx, &buffer, "", 0);
        }
    }
    return alia_text_buffer_signal(&buffer);
}

// Is `T` a type that `as_text` can convert? (Characters and `bool` are left
// out, since `std::to_chars` would write them as numbers.)
template<class T>
concept as_text_value
    = std::is_arithmetic_v<T> && !std::is_same_v<T, bool>
   && !std::is_same_v<T, char> && !std::is_same_v<T, wchar_t>
   && !std::is_same_v<T, char8_t> && !std::is_same_v<T, char16_t>
   && !std::is_same_v<T, char32_t>;

// capacity of the text buffer behind `as_text` for a `T` (in bytes, including
// the terminator) - This fits the longest text that `std::to_chars` writes
// for a `T`: digits, sign and terminator for integers, and the shortest
// round-trip form with a sign, a point and an exponent for floating point
// values.
template<class T>
inline constexpr std::size_t as_text_capacity
    = std::is_floating_point_v<T>
        ? std::size_t(std::numeric_limits<T>::max_digits10) + 9
        : std::size_t(std::numeric_limits<T>::digits10) + 3;

// Write `value` into `buffer` as `as_text` does.
template<std::size_t Capacity, class T>
void
write_as_text(kernel_context ctx, alia_text_buffer& buffer, T value)
{
    char chars[Capacity];
    auto const result = std::to_chars(chars, chars + (Capacity - 1), value);
    // The capacity is chosen so that this can't fail.
    ALIA_ASSERT(result.ec == std::errc());
    std::size_t const length
        = result.ec == std::errc() ? std::size_t(result.ptr - chars) : 0;
    alia_text_buffer_assign(ctx, &buffer, chars, length);
}

} // namespace detail

// Convert `x` to text (as `std::to_chars` does) and return it as a text input
// signal.
//
// `x` can be a number or a signal that carries one. A number is kept by value
// and a signal by value ID, and the text is only rewritten on refresh passes
// where `x` changed. Floating point values are written in their shortest form
// that reads back as the same value. If a signal has no value, the text is
// empty.
template<class Arg>
    requires detail::as_text_value<detail::text_value_t<Arg>>
          && detail::text_argument<Arg>
ALIA_ALWAYS_INLINE alia_text_input_signal
as_text(kernel_context ctx, Arg const& x)
{
    using value_type = detail::text_value_t<Arg>;
    constexpr std::size_t capacity = detail::as_text_capacity<value_type>;
    begin_core_component(ctx, "as_text");
    alia_text_input_signal const text = detail::cached_text<capacity>(
        ctx,
        [&](alia_text_buffer& buffer) {
            detail::write_as_text<capacity, value_type>(
                ctx, buffer, detail::read_text_argument(x));
        },
        x);
    end_core_component(ctx);
    return text;
}

} // namespace alia
