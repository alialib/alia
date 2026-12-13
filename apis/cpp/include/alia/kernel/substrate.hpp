#pragma once

#include <alia/impl/context.hpp>
#include <alia/impl/kernel/substrate.hpp>

#include <alia/abi/kernel/substrate.h>
#include <alia/base/type_name.hpp>

#include <concepts>
#include <cstdio>
#include <new>
#include <optional>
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

// result of a typed substrate usage
template<class T>
struct use_result
{
    T* ptr = nullptr;
    alia_substrate_block_traversal_mode mode
        = ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL;
    // Is `*ptr` newly created? For `use_memory` and `use_object`, this is true
    // for any non-NORMAL traversal mode. For `use_cache`, it is also true when
    // the value was re-created after a cache clear (mode may still be NORMAL).
    bool freshly_constructed = false;

    // Is this usage visiting a freshly constructed value?
    bool
    is_fresh() const
    {
        return freshly_constructed;
    }

    // Is this the first persistent usage of the node?
    bool
    is_init() const
    {
        return mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT;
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

template<class T>
bool
object_cleanup(
    alia_substrate_system*, void* ptr, alia_substrate_cleanup_mode mode)
{
    auto* obj = static_cast<T*>(ptr);
    switch (mode)
    {
        case ALIA_SUBSTRATE_CLEAR_CACHE:
            if constexpr (cache_clearable<T>)
                obj->clear_cache();
            break;
        case ALIA_SUBSTRATE_DEACTIVATE:
            if constexpr (cache_clearable<T>)
                obj->clear_cache();
            if constexpr (transient_state_resettable<T>)
                obj->reset_transient_state();
            if constexpr (modification_reporting<T>)
                return obj->is_modified();
            break;
        case ALIA_SUBSTRATE_DESTROY:
            obj->~T();
            break;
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
report_value(
    alia_substrate_value_sink const* sink, char const* name, T const& value)
{
    alia_substrate_value v;
    if constexpr (std::is_same_v<T, bool>)
    {
        v.kind = ALIA_SUBSTRATE_VALUE_BOOL;
        v.data.b = value;
    }
    else if constexpr (std::is_floating_point_v<T>)
    {
        v.kind = ALIA_SUBSTRATE_VALUE_FLOAT;
        v.data.f = double(value);
    }
    else if constexpr (std::is_integral_v<T> && std::is_signed_v<T>)
    {
        v.kind = ALIA_SUBSTRATE_VALUE_INT;
        v.data.i = int64_t(value);
    }
    else if constexpr (std::is_integral_v<T>)
    {
        v.kind = ALIA_SUBSTRATE_VALUE_UINT;
        v.data.u = uint64_t(value);
    }
    else
    {
        std::string_view const text = value;
        v.kind = ALIA_SUBSTRATE_VALUE_STRING;
        v.data.text.chars = text.data();
        v.data.text.length = text.size();
    }
    alia_substrate_report(sink, name, v);
}

// `self_describing` types can describe their values for development tooling.
// `describe` reports the object's value to `sink` (as the field's own value,
// with a null name), optionally followed by named details. It must handle
// objects whose blocks have been deactivated.
template<class T>
concept self_describing = requires(
    T const& t, alia_substrate_value_sink const* sink) { t.describe(sink); };

// `describable` types are the ones that substrate fields can describe.
template<class T>
concept describable = reportable<T> || self_describing<T>;

// Report `value` to `sink` as a field's own value (along with any details that
// it reports).
template<describable T>
void
describe_value(alia_substrate_value_sink const* sink, T const& value)
{
    if constexpr (self_describing<T>)
        value.describe(sink);
    else
        report_value(sink, nullptr, value);
}

namespace detail {

// storage for a regenerable cached value
template<class T>
struct cache_storage
{
    static constexpr alia_substrate_field_role substrate_role
        = ALIA_SUBSTRATE_ROLE_CACHE;

    std::optional<T> value;

    void
    clear_cache()
    {
        value.reset();
    }

    void
    describe(alia_substrate_value_sink const* sink) const
        requires describable<T>
    {
        if (value)
            describe_value(sink, *value);
        else
            alia_substrate_report_symbol(sink, nullptr, "cleared");
    }
};

template<class T>
void
describe_field(void const* field, alia_substrate_value_sink const* sink)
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

// field type for raw memory that holds a `T` - Raw memory isn't described,
// since the caller might not have initialized it.
template<class T>
inline constexpr alia_substrate_field_type memory_field_type
    = {.alignment = alignof(T),
       .size = sizeof(T),
       .cleanup = nullptr,
       .module = type_module<T>(),
       .name = type_name<T>(),
       .describe = nullptr};

// Get the role of fields that hold a `T`. Types declare their roles with a
// static `substrate_role` member.
template<class T>
constexpr alia_substrate_field_role
field_role()
{
    if constexpr (requires { T::substrate_role; })
        return T::substrate_role;
    else
        return ALIA_SUBSTRATE_ROLE_UNSPECIFIED;
}

// field type for a C++ object of type `T`, which is named `Named` (since the
// object can be a wrapper around the type that the caller asked for)
template<class T, class Named = T>
inline constexpr alia_substrate_field_type object_field_type
    = {.alignment = alignof(T),
       .size = sizeof(T),
       .cleanup = object_cleanup<T>,
       .module = type_module<Named>(),
       .name = type_name<Named>(),
       .describe = field_describer<T>(),
       .role = field_role<T>()};

} // namespace detail

// Use raw memory for a `T` from the current substrate block. The caller is
// responsible for initializing fresh nodes.
template<class T>
use_result<T>
use_memory(
    kernel_context ctx,
    std::source_location const& location = std::source_location::current())
{
    alia_substrate_use_result usage = alia_substrate_use_inline(
        ctx, &detail::memory_field_type<T>, make_site(location));
    bool const fresh = usage.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL;
    return {static_cast<T*>(usage.ptr), usage.mode, fresh};
}

// Use a persistent C++ object of type `T` from the current substrate block,
// named `name` (or null) for inspection. Fresh nodes are default-constructed.
// `T` can opt into the cleanup levels below `ALIA_SUBSTRATE_DESTROY` by
// defining these members:
//
// - `clear_cache()` drops data that can be regenerated. It's called on
//   `ALIA_SUBSTRATE_CLEAR_CACHE` and `ALIA_SUBSTRATE_DEACTIVATE`.
// - `reset_transient_state()` resets state that shouldn't survive the block
//   leaving the UI. It's called on `ALIA_SUBSTRATE_DEACTIVATE`, after
//   `clear_cache()`.
// - `is_modified() const` says whether the object holds state that has
//   changed since it was initialized and that's worth keeping. It's called on
//   `ALIA_SUBSTRATE_DEACTIVATE`, after the other two, and an object that
//   doesn't define it never holds modified state.
//
// Each member that `T` doesn't define is skipped, and the object stays
// constructed either way. On `ALIA_SUBSTRATE_DESTROY`, only the destructor
// runs.
template<class T>
use_result<T>
use_object(
    kernel_context ctx,
    std::source_location const& location = std::source_location::current(),
    char const* name = nullptr)
{
    static_assert(std::is_default_constructible_v<T>);

    alia_substrate_use_result usage = alia_substrate_use_inline(
        ctx, &detail::object_field_type<T>, make_site(location, name));

    use_result<T> result{
        static_cast<T*>(usage.ptr),
        usage.mode,
        usage.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL};
    if (result.is_fresh())
        new (result.ptr) T();
    return result;
}

// Use a regenerable cached `T` from the current substrate block.
// The value is destroyed on cache clear and re-created on the next visit
// (`is_fresh()` is true when it was just constructed).
template<class T>
use_result<T>
use_cache(
    kernel_context ctx,
    std::source_location const& location = std::source_location::current())
{
    static_assert(std::is_default_constructible_v<T>);

    alia_substrate_use_result usage = alia_substrate_use_inline(
        ctx,
        &detail::object_field_type<detail::cache_storage<T>, T>,
        make_site(location));

    auto* storage = static_cast<detail::cache_storage<T>*>(usage.ptr);
    if (usage.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
        new (storage) detail::cache_storage<T>();

    bool const fresh = !storage->value.has_value();
    if (fresh)
        storage->value.emplace();

    return {&*storage->value, usage.mode, fresh};
}

// Use an anchor from the current substrate block.
inline alia_substrate_anchor*
use_anchor(
    kernel_context ctx,
    std::source_location const& location = std::source_location::current())
{
    return alia_substrate_use_anchor(ctx, make_site(location));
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
