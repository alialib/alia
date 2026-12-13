#pragma once

#include <alia/abi/kernel/object.h>
#include <alia/impl/context.hpp>
#include <alia/kernel/effects.hpp>
#include <alia/kernel/signals/basic.hpp>
#include <alia/kernel/substrate.hpp>

#include <optional>
#include <utility>

// This file implements component-local persistent state.

namespace alia {

// `state_storage<Value>` is designed to be stored persistently in the
// component tree to represent application state or other data that needs to be
// tracked similarly. It contains a 'revision' number that counts changes and
// serves as a signal value ID, and it also takes care of marking the component
// tree as 'dirty' when it's updated. Initializing the value doesn't count as a
// change, so the state is modified (for the substrate's retention policies)
// once the count is nonzero.
template<class Value>
struct state_storage
{
    static constexpr alia_substrate_field_role substrate_role
        = ALIA_SUBSTRATE_ROLE_STATE;

    // TODO: Make these private?
    Value value{};
    // revision of the value - Its low bit says whether there's a value, and
    // the rest counts the changes since the value was initialized.
    uint32_t revision = 0;

    bool
    is_initialized() const
    {
        return revision != 0;
    }

    bool
    has_value() const
    {
        return (revision & 1u) != 0;
    }

    // Has the value changed since it was initialized?
    bool
    is_modified() const
    {
        return (revision >> 1) != 0;
    }

    void
    set(Value v, kernel_context ctx)
    {
        value = std::move(v);
        set_valid_flag();
        handle_tracked_change(ctx);
    }

    void
    clear(kernel_context ctx)
    {
        clear_valid_flag();
        handle_tracked_change(ctx);
    }

    Value&
    untracked_nonconst_ref()
    {
        set_valid_flag();
        inc_revision();
        return value;
    }

    // Get a reference for setting the value's initial value. Unlike other
    // writes, this doesn't count as a change, so it doesn't make the state
    // modified.
    Value&
    initial_value_ref()
    {
        set_valid_flag();
        return value;
    }

    // Record that the resident value was mutated in place (or stolen).
    void
    record_mutation(kernel_context ctx)
    {
        handle_tracked_change(ctx);
    }

    void
    untracked_clear()
    {
        clear_valid_flag();
        inc_revision();
    }

    // Describe the value for development tooling, along with the parts of
    // its revision. (See `self_describing`.)
    void
    describe(alia_substrate_value_sink const* sink) const
        requires describable<Value>
    {
        if (has_value())
            describe_value(sink, value);
        else
            alia_substrate_report_symbol(sink, nullptr, "empty");
        alia_substrate_report_uint(sink, "revision", revision >> 1);
        alia_substrate_report_bool(sink, "valid", has_value());
    }

 private:
    void
    set_valid_flag()
    {
        revision |= 1u;
    }

    void
    clear_valid_flag()
    {
        revision &= ~1u;
    }

    void
    inc_revision()
    {
        revision += 2u;
    }

    void
    handle_tracked_change(kernel_context ctx)
    {
        inc_revision();
        if (ctx && alia_ctx_object(ctx))
            alia_kernel_mark_dirty(alia_ctx_object(ctx));
    }
};

template<class Value>
struct state_binding
    : stored_signal<
          state_binding<Value>,
          Value,
          binding_caps<signal_movable, signal_clearable>,
          uint32_t>
{
    state_binding(state_storage<Value>* data, kernel_context ctx)
        : data_(data), ctx_(ctx)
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
        uint32_t const expected = (data_->revision | 1u) + 2u;
        post_call(
            ctx,
            [data = data_,
             sys_ctx = ctx_,
             value = std::move(value)]() mutable {
                data->set(std::move(value), sys_ctx);
            });
        return expected;
    }

    std::optional<uint32_t>
    post_clear(kernel_context ctx) const override
    {
        uint32_t const expected = (data_->revision & ~1u) + 2u;
        post_call(
            ctx, [data = data_, sys_ctx = ctx_]() { data->clear(sys_ctx); });
        return expected;
    }

    std::optional<uint32_t>
    post_mutation_commit(kernel_context ctx) const override
    {
        uint32_t const expected = (data_->revision | 1u) + 2u;
        post_call(ctx, [data = data_, sys_ctx = ctx_]() {
            data->record_mutation(sys_ctx);
        });
        return expected;
    }

 private:
    state_storage<Value>* data_;
    kernel_context ctx_;
};

template<class Value>
state_binding<Value>
make_state_binding(state_storage<Value>& data, kernel_context ctx)
{
    return state_binding<Value>(&data, ctx);
}

// `use_state(ctx, initial)` returns a binding to persistent substrate-backed
// state whose initial value is determined by the `initial` signal.
// The returned signal will not have a value until `initial` has one or one is
// explicitly written to it. `name` names the state for inspection (e.g., after
// the variable that holds it). `ALIA_STATE` supplies it.
template<class Initial>
auto
use_state(
    kernel_context ctx,
    Initial&& initial,
    std::source_location const& location = std::source_location::current(),
    char const* name = nullptr)
{
    auto initial_signal = signalize(std::forward<Initial>(initial));
    using Value = typename decltype(initial_signal)::value_type;

    // The initial value is applied on discovery passes too, so that code that
    // reads the state sees the same value there as on the first real pass.
    auto storage = use_object<state_storage<Value>>(ctx, location, name);
    if (storage.is_fresh() && signal_has_value(initial_signal))
    {
        initial_signal.read_into(&storage->initial_value_ref());
    }

    return make_state_binding(*storage, ctx);
}

// TODO: Sort out transient vs persistent state APIs.

} // namespace alia

// Declare `name` as a binding to persistent state (as `use_state` returns),
// named `name` for inspection.
#define ALIA_STATE(ctx, name, initial)                                        \
    auto name = ::alia::use_state(                                            \
        (ctx), (initial), std::source_location::current(), #name)
