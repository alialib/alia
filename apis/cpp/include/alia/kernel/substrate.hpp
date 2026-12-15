#pragma once

#include <alia/impl/context.hpp>
#include <alia/impl/kernel/substrate.hpp>

#include <alia/abi/kernel/substrate.h>
#include <alia/base/type_name.hpp>

#include <concepts>
#include <cstdio>
#include <new>
#include <source_location>
#include <string_view>
#include <type_traits>
#include <utility>

// This file defines a thin C++ facade over the substrate C ABI.

namespace alia {

// general allocator associated with the substrate system on `ctx`
inline alia_general_allocator*
substrate_allocator(kernel_context ctx)
{
    return alia_substrate_system_allocator(alia_ctx_substrate_system(ctx));
}

// typed use of a substrate field (see `alia_substrate_field_use`)
template<class T>
struct field_use
{
    T* ptr = nullptr;
    // what happened to the field since its last use, masked by its type's
    // flags (see "LIFETIMES, LIFECYCLE BITS AND ROLES" in
    // `alia/abi/kernel/substrate.h`)
    alia_substrate_field_flags_t flags = 0;

    // Is the field new? For objects, this means that `*ptr` was just
    // constructed. It's true when the field's block is created and whenever
    // the field's lifetime ended since its last use (e.g., for a field with
    // the cache lifetime, after a cache clear).
    bool
    is_new() const
    {
        return (flags & ALIA_SUBSTRATE_LIFETIME_BITS) != 0;
    }

    // Does this use report any of the lifecycle bits in `bits`? (It only
    // reports the ones that the field's type opts into.)
    bool
    reports(alia_substrate_field_flags_t bits) const
    {
        return (flags & bits) != 0;
    }

    T&
    operator*() const
    {
        return *ptr;
    }

    T*
    operator->() const
    {
        return ptr;
    }
};

namespace detail {

template<class T>
concept cache_clearable = requires(T& t) { t.clear_cache(); };

template<class T>
concept transient_state_resettable
    = requires(T& t) { t.reset_transient_state(); };

template<class T>
concept modification_reporting = requires(T const& t) {
    { t.is_modified() } -> std::convertible_to<bool>;
};

// Get the notices that an object of type `T` needs for its hooks.
template<class T>
constexpr alia_substrate_field_flags_t
object_notices()
{
    alia_substrate_field_flags_t notices = 0;
    if constexpr (cache_clearable<T>)
    {
        notices |= ALIA_SUBSTRATE_CACHE_CLEARED | ALIA_SUBSTRATE_DEACTIVATED;
    }
    if constexpr (transient_state_resettable<T> || modification_reporting<T>)
    {
        notices |= ALIA_SUBSTRATE_DEACTIVATED;
    }
    return notices;
}

// Clean up the object of type `T` at `ptr`. A reset destroys it (and the
// substrate zeroes its memory, so its next use constructs it again).
// Otherwise, the cleanup is a notice, which calls the object's hooks.
template<class T>
bool
object_cleanup(
    alia_substrate_system*, void* ptr, alia_substrate_field_flags_t bits)
{
    auto* obj = static_cast<T*>(ptr);
    if (bits & ALIA_SUBSTRATE_LIFETIME_BITS)
    {
        obj->~T();
        return false;
    }
    if constexpr (cache_clearable<T>)
    {
        if (bits & (ALIA_SUBSTRATE_CACHE_CLEARED | ALIA_SUBSTRATE_DEACTIVATED))
            obj->clear_cache();
    }
    if (bits & ALIA_SUBSTRATE_DEACTIVATED)
    {
        if constexpr (transient_state_resettable<T>)
            obj->reset_transient_state();
        if constexpr (modification_reporting<T>)
            return obj->is_modified();
    }
    return false;
}

} // namespace detail

// `reportable` values can be reported to a value sink directly: arithmetic
// values and text.
template<class T>
concept reportable = std::is_arithmetic_v<T>
                  || std::is_convertible_v<T const&, std::string_view>;

// Report `value` to `sink`, named `name` (or null for the field's own value).
template<reportable T>
void
report_value(alia_value_sink const* sink, char const* name, T const& value)
{
    alia_value v;
    if constexpr (std::is_same_v<T, bool>)
    {
        v.kind = ALIA_VALUE_BOOL;
        v.data.b = value;
    }
    else if constexpr (std::is_floating_point_v<T>)
    {
        v.kind = ALIA_VALUE_FLOAT;
        v.data.f = double(value);
    }
    else if constexpr (std::is_integral_v<T> && std::is_signed_v<T>)
    {
        v.kind = ALIA_VALUE_INT;
        v.data.i = int64_t(value);
    }
    else if constexpr (std::is_integral_v<T>)
    {
        v.kind = ALIA_VALUE_UINT;
        v.data.u = uint64_t(value);
    }
    else
    {
        std::string_view const text = value;
        v.kind = ALIA_VALUE_STRING;
        v.data.text.chars = text.data();
        v.data.text.length = text.size();
    }
    alia_report(sink, name, v);
}

// `self_describing` types can describe their values for development tooling.
// `describe` reports the object's value to `sink` (as the field's own value,
// with a null name), optionally followed by named details. It must handle
// objects whose blocks have been deactivated.
template<class T>
concept self_describing
    = requires(T const& t, alia_value_sink const* sink) { t.describe(sink); };

// `describable` types are the ones that substrate fields can describe.
template<class T>
concept describable = reportable<T> || self_describing<T>;

// Report `value` to `sink` as a field's own value (along with any details that
// it reports).
template<describable T>
void
describe_value(alia_value_sink const* sink, T const& value)
{
    if constexpr (self_describing<T>)
        value.describe(sink);
    else
        report_value(sink, nullptr, value);
}

namespace detail {

template<class T>
void
describe_field(void const* field, alia_value_sink const* sink)
{
    describe_value(sink, *static_cast<T const*>(field));
}

// Get the describe function for a field that holds a `T`, or null if `T`
// can't be described.
template<class T>
constexpr alia_substrate_describe_fn
field_describer()
{
    if constexpr (describable<T>)
        return describe_field<T>;
    else
        return nullptr;
}

// field type for raw memory that holds a `T`, which is plain data (valid as
// zeros, with no lifetime, so it's never reset) - Raw memory isn't described,
// since it might not hold a valid `T` beyond its zeros.
template<class T>
inline constexpr alia_substrate_field_type memory_field_type
    = {.alignment = alignof(T),
       .size = sizeof(T),
       .cleanup = nullptr,
       .module = type_module<T>(),
       .name = type_name<T>(),
       .describe = nullptr,
       .flags = ALIA_SUBSTRATE_ROLE_NONE};

// Get the lifetime of objects of type `T`. Types declare their lifetimes with
// a static `substrate_lifetime` member, and the default is
// `ALIA_SUBSTRATE_LIFETIME_BLOCK`.
template<class T>
constexpr alia_substrate_field_flags_t
object_lifetime()
{
    if constexpr (requires { T::substrate_lifetime; })
        return T::substrate_lifetime;
    else
        return ALIA_SUBSTRATE_LIFETIME_BLOCK;
}

// Get the role of objects of type `T`. Types declare their roles with a
// static `substrate_role` member, and the default is
// `ALIA_SUBSTRATE_ROLE_STATE`.
template<class T>
constexpr alia_substrate_field_flags_t
object_role()
{
    if constexpr (requires { T::substrate_role; })
        return T::substrate_role;
    else
        return ALIA_SUBSTRATE_ROLE_STATE;
}

// Get the lifecycle bits that objects of type `T` opt into on their uses.
// Types declare them with a static `substrate_events` member.
template<class T>
constexpr alia_substrate_field_flags_t
object_events()
{
    if constexpr (requires { T::substrate_events; })
        return T::substrate_events;
    else
        return 0;
}

// field type for a C++ object of type `T` with the lifetime `Lifetime` and the
// role `Role`, which is named `Named` (since the object can be a wrapper
// around the type that the caller asked for)
template<
    class T,
    alia_substrate_field_flags_t Lifetime = object_lifetime<T>(),
    alia_substrate_field_flags_t Role = object_role<T>(),
    class Named = T>
inline constexpr alia_substrate_field_type object_field_type
    = {.alignment = alignof(T),
       .size = sizeof(T),
       .cleanup = object_cleanup<T>,
       .module = type_module<Named>(),
       .name = type_name<Named>(),
       .describe = field_describer<T>(),
       .flags = Lifetime | object_notices<T>() | object_events<T>() | Role};

// Use a C++ object of type `T` with the lifetime `Lifetime` and the role
// `Role` from the current substrate block, as `use_object` does.
template<
    class T,
    alia_substrate_field_flags_t Lifetime,
    alia_substrate_field_flags_t Role>
field_use<T>
use_object_as(
    kernel_context ctx,
    std::source_location const& location,
    char const* name = nullptr)
{
    static_assert(std::is_default_constructible_v<T>);

    alia_substrate_field_use use = alia_substrate_use_inline(
        ctx,
        &detail::object_field_type<T, Lifetime, Role>,
        make_site(location, name));

    field_use<T> result{static_cast<T*>(use.ptr), use.flags};
    if (result.is_new())
        new (result.ptr) T();
    return result;
}

} // namespace detail

// Use raw memory for a `T` from the current substrate block. The memory is
// plain data, so it starts out zeroed, and it has no lifetime, so it's never
// reset (or reported as new). `T` must be valid as zeros.
template<class T>
field_use<T>
use_memory(
    kernel_context ctx,
    std::source_location const& location = std::source_location::current())
{
    static_assert(std::is_trivially_copyable_v<T>);
    alia_substrate_field_use use = alia_substrate_use_inline(
        ctx, &detail::memory_field_type<T>, make_site(location));
    return {static_cast<T*>(use.ptr), use.flags};
}

// Use a C++ object of type `T` from the current substrate block, named `name`
// (or null) for inspection. The object is default-constructed whenever its
// field is new. Its lifetime (`T::substrate_lifetime`, or
// `ALIA_SUBSTRATE_LIFETIME_BLOCK` by default) says when it's reset, which
// destroys it (so that its next use constructs it again), and its role
// (`T::substrate_role`, or `ALIA_SUBSTRATE_ROLE_STATE` by default) says what
// it's for. `T` can also hear about cleanups that don't reset it by defining
// these members:
//
// - `clear_cache()` drops data that can be regenerated. It's called when the
//   object's caches are cleared and when it's deactivated.
// - `reset_transient_state()` resets state that shouldn't survive the block
//   leaving the UI. It's called when the object is deactivated, after
//   `clear_cache()`.
// - `is_modified() const` says whether the object holds state that has
//   changed since it was initialized and that's worth keeping. It's called
//   when the object is deactivated, after the other two, and an object that
//   doesn't define it never holds modified state. (Only objects with the
//   state role are asked.)
//
// Each member that `T` doesn't define is skipped. `T` can opt into the
// lifecycle bits of its uses with a static `substrate_events` member (e.g.,
// `ALIA_SUBSTRATE_REACTIVATED`), which `field_use::reports` tests.
template<class T>
field_use<T>
use_object(
    kernel_context ctx,
    std::source_location const& location = std::source_location::current(),
    char const* name = nullptr)
{
    return detail::use_object_as<
        T,
        detail::object_lifetime<T>(),
        detail::object_role<T>()>(ctx, location, name);
}

// Use a regenerable cached `T` from the current substrate block. This is
// `use_object` with the cache lifetime and role, so the value is destroyed
// when its caches are cleared or its block is deactivated, and it's
// constructed again on its next use (whose `is_new()` is true). Note that
// anything that it hands out a count for (e.g., as a value ID) starts over
// then. (See "Lifetimes, lifecycle bits and roles" in
// `docs/design/substrate.md`.)
template<class T>
field_use<T>
use_cache(
    kernel_context ctx,
    std::source_location const& location = std::source_location::current())
{
    return detail::use_object_as<
        T,
        ALIA_SUBSTRATE_LIFETIME_CACHE,
        ALIA_SUBSTRATE_ROLE_CACHE>(ctx, location);
}

// Use a mount point from the current substrate block.
inline alia_substrate_mount_point*
use_mount_point(
    kernel_context ctx,
    std::source_location const& location = std::source_location::current())
{
    return alia_substrate_use_mount_point(ctx, make_site(location));
}

// Use an instance ID from the current substrate block.
inline alia_instance_id
use_id(
    kernel_context ctx,
    std::source_location const& location = std::source_location::current())
{
    return alia_substrate_use_id_inline(ctx, make_site(location));
}

// COMPONENTS
//
// Components can mark where they begin and end for inspection (see
// "COMPONENTS" in `alia/abi/kernel/substrate.h`). These helpers do nothing
// outside of development builds.

// Begin one of Alia's own components, named `name`.
inline void
begin_core_component(
    kernel_context ctx,
    char const* name,
    std::source_location const& location = std::source_location::current())
{
#if ALIA_DEVELOPMENT
    alia_substrate_begin_component(
        ctx, &alia_core_module, make_site(location, name));
#else
    (void) ctx;
    (void) name;
    (void) location;
#endif
}

// End one of Alia's own components.
inline void
end_core_component(kernel_context ctx)
{
#if ALIA_DEVELOPMENT
    alia_substrate_end_component(ctx);
#else
    (void) ctx;
#endif
}

} // namespace alia
