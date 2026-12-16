#pragma once

#include <alia/impl/context.hpp>
#include <alia/kernel/effects.hpp>
#include <alia/kernel/signals/basic.hpp>
#include <alia/kernel/substrate.hpp>

#include <optional>
#include <utility>

// This file implements component-local persistent state.

namespace alia {

namespace detail {

// A state's revision serves as its signal's value ID, so it's different after
// every change. Its two low bits say where the state stands, and the rest
// counts its changes.
//
//   has value | modified |
//   ----------|----------|-------------------------------------
//   no        | no       | It's waiting for its initial value.
//   yes       | no       | It has its initial value.
//   yes       | yes      | It was written.
//   no        | yes      | It was explicitly cleared.
//
// Applying the initial value doesn't count as a change, but it does set a bit,
// so the revision is still different afterward.
inline constexpr uint32_t state_has_value_bit = 1u << 0;
inline constexpr uint32_t state_modified_bit = 1u << 1;
inline constexpr uint32_t state_status_bits
    = state_has_value_bit | state_modified_bit;
inline constexpr uint32_t state_change_increment = 1u << 2;

// Get the revision that follows `revision` when the state is written.
constexpr uint32_t
state_revision_after_write(uint32_t revision)
{
    return (revision | state_status_bits) + state_change_increment;
}

// Get the revision that follows `revision` when the state is cleared.
constexpr uint32_t
state_revision_after_clear(uint32_t revision)
{
    return ((revision & ~state_has_value_bit) | state_modified_bit)
         + state_change_increment;
}

// Get the revision that follows `revision` when the state starts over.
constexpr uint32_t
state_revision_after_reset(uint32_t revision)
{
    return (revision & ~state_status_bits) + state_change_increment;
}

// `state<Value>` is what `use_state` keeps in the substrate. It's only written
// by the effects that `state_binding` posts (and by `use_state`, which applies
// the initial value). Running effects marks the component tree as dirty, so
// nothing here has to.
//
// Applications that hold their own state use `ref` or `ref_with_revision` for
// it instead.
template<class Value>
struct state
{
    Value value{};
    uint32_t revision = 0;

    bool
    has_value() const
    {
        return (revision & state_has_value_bit) != 0;
    }

    // Has the state changed since it was initialized?
    bool
    is_modified() const
    {
        return (revision & state_modified_bit) != 0;
    }

    // Has the state been given a value or explicitly cleared? Until it has,
    // it's still waiting for its initial value.
    bool
    is_initialized() const
    {
        return (revision & state_status_bits) != 0;
    }

    bool
    alia_deactivated()
    {
        return is_modified();
    }

    // Describe the value for development tooling, along with the parts of
    // its revision. (See `self_describing`.)
    void
    alia_describe(alia_value_sink const* sink) const
        requires describable<Value>
    {
        if (has_value())
            describe_value(sink, value);
        else
            alia_report_symbol(sink, nullptr, "empty");
        alia_report_uint(sink, "revision", revision / state_change_increment);
        alia_report_bool(sink, "valid", has_value());
    }
};

// `transient_state<Value>` is what `use_transient_state` keeps. Its value
// starts over when its block is deactivated, but the object lives as long as
// the block, so that the revision never goes back (since a consumer may have
// seen it).
template<class Value>
struct transient_state : state<Value>
{
    // This leaves nothing to keep, so the state never counts as modified.
    bool
    alia_deactivated()
    {
        this->value = Value{};
        this->revision = state_revision_after_reset(this->revision);
        return false;
    }
};

} // namespace detail

// `state_binding<Value>` is the signal that `use_state` returns. It's only
// valid for the pass that created it (and that pass's effects).
template<class Value>
struct state_binding
    : stored_signal<
          state_binding<Value>,
          Value,
          binding_caps<signal_movable, signal_clearable>,
          uint32_t>
{
    explicit state_binding(detail::state<Value>* data) : data_(data)
    {
    }

    bool
    has_value() const override
    {
        return data_->has_value();
    }

    uint32_t
    value_id() const
    {
        return data_->revision;
    }

    Value const&
    read() const override
    {
        return data_->value;
    }

    Value&
    durable_ref() const override
    {
        return data_->value;
    }

    bool
    ready_to_write() const override
    {
        return true;
    }

    std::optional<uint32_t>
    post_write(kernel_context ctx, Value value) const override
    {
        post_call(ctx, [data = data_, value = std::move(value)]() mutable {
            data->value = std::move(value);
            data->revision
                = detail::state_revision_after_write(data->revision);
        });
        return detail::state_revision_after_write(data_->revision);
    }

    std::optional<uint32_t>
    post_clear(kernel_context ctx) const override
    {
        post_call(ctx, [data = data_]() {
            data->revision
                = detail::state_revision_after_clear(data->revision);
        });
        return detail::state_revision_after_clear(data_->revision);
    }

    std::optional<uint32_t>
    post_mutation_commit(kernel_context ctx) const override
    {
        post_call(ctx, [data = data_]() {
            data->revision
                = detail::state_revision_after_write(data->revision);
        });
        return detail::state_revision_after_write(data_->revision);
    }

 private:
    detail::state<Value>* data_;
};

namespace detail {

// Use state that's stored in a `State` (`state` or `transient_state`), as
// `use_state` does.
template<template<class> class State, class Initial>
auto
use_state_as(
    kernel_context ctx,
    Initial&& initial,
    std::source_location const& location,
    char const* name)
{
    auto initial_signal = signalize(std::forward<Initial>(initial));
    using Value = typename decltype(initial_signal)::value_type;

    auto storage = use_object<State<Value>>(ctx, location, name);
    // The initial value can arrive after the state's first use, so this checks
    // the state rather than whether its field is new. The initial value is
    // applied on discovery passes too, so that code that reads the state sees
    // the same value there as on the first real pass.
    if (!storage->is_initialized() && signal_has_value(initial_signal))
    {
        initial_signal.read_into(&storage->value);
        storage->revision |= state_has_value_bit;
    }

    return state_binding<Value>(storage.ptr);
}

} // namespace detail

// `use_state(ctx, initial)` returns a binding to persistent substrate-backed
// state whose initial value is determined by the `initial` signal.
// The returned signal will not have a value until `initial` has one or one is
// explicitly written to it (whichever happens first). After that (or once the
// state is explicitly cleared), `initial` is ignored. `name` names the state
// for inspection (e.g., after the variable that holds it). `ALIA_STATE`
// supplies it.
template<class Initial>
auto
use_state(
    kernel_context ctx,
    Initial&& initial,
    std::source_location const& location = std::source_location::current(),
    char const* name = nullptr)
{
    return detail::use_state_as<detail::state>(
        ctx, std::forward<Initial>(initial), location, name);
}

// `use_transient_state(ctx, initial)` is `use_state` for transient state,
// which starts over when its block is deactivated. (Its value is dropped, and
// the next pass that reaches it applies `initial` again.)
template<class Initial>
auto
use_transient_state(
    kernel_context ctx,
    Initial&& initial,
    std::source_location const& location = std::source_location::current(),
    char const* name = nullptr)
{
    return detail::use_state_as<detail::transient_state>(
        ctx, std::forward<Initial>(initial), location, name);
}

} // namespace alia

// Declare `name` as a binding to persistent state (as `use_state` returns),
// named `name` for inspection.
#define ALIA_STATE(ctx, name, initial)                                        \
    auto name = ::alia::use_state(                                            \
        (ctx), (initial), std::source_location::current(), #name)
