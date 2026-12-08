#ifndef ALIA_CORE_SIGNALS_APPLICATION_HPP
#define ALIA_CORE_SIGNALS_APPLICATION_HPP

#include <alia/core/context/interface.hpp>
#include <alia/core/flow/data_graph.hpp>
#include <alia/core/flow/events.hpp>
#include <alia/core/signals/utilities.hpp>

namespace alia {

// duplex_apply(ctx, forward, reverse, arg), where :arg is a duplex signal,
// yields another duplex signal whose value is the result of applying :forward
// to the value of :arg. Writing to the resulting signal applies :reverse and
// writes the result to :arg.
// Similar to apply(ctx, f, arg), this is eager and caches the forward result.

namespace detail {

template<class Value>
struct duplex_apply_data
{
    apply_result_data<Value> result;
    captured_id input_id;
};

template<class Value, class Input, class Reverse>
struct duplex_apply_signal
    : signal<
          duplex_apply_signal<Value, Input, Reverse>,
          Value,
          movable_duplex_signal>
{
    duplex_apply_signal(
        duplex_apply_data<Value>& data, Input input, Reverse reverse)
        : data_(&data), input_(std::move(input)), reverse_(std::move(reverse))
    {
    }
    id_interface const&
    value_id() const
    {
        id_ = make_id(data_->result.version);
        return id_;
    }
    bool
    has_value() const
    {
        return data_->result.status == apply_status::READY
            || data_->result.status == apply_status::MOVED;
    }
    Value const&
    read() const
    {
        return data_->result.value;
    }
    Value
    move_out() const
    {
        auto moved_out = std::move(data_->result.value);
        data_->result.status = apply_status::MOVED;
        return moved_out;
    }
    Value&
    destructive_ref() const
    {
        data_->result.status = apply_status::MOVED;
        return data_->result.value;
    }
    bool
    ready_to_write() const
    {
        return input_.ready_to_write();
    }
    id_interface const&
    write(Value value) const
    {
        id_interface const& new_value_id = input_.write(reverse_(value));
        // If we stop here, then on the next refresh, we're going to detect
        // that the input signal has changed (to what we just set it to), and
        // then apply the forward mapping to convert that value back to the one
        // we just received. To avoid this, we record the new value as our
        // ouput and record the input's new value ID to go along with it. (This
        // is only possible though if the input signal actually supplies its
        // new value ID.)
        if (new_value_id != null_id)
        {
            data_->input_id.capture(new_value_id);
            ++data_->result.version;
            data_->result.value = std::move(value);
            data_->result.status = apply_status::READY;
            return this->value_id();
        }
        else
        {
            return null_id;
        }
    }

 private:
    duplex_apply_data<Value>* data_;
    mutable simple_id<counter_type> id_;
    Input input_;
    Reverse reverse_;
};
template<class Value, class Input, class Reverse>
auto
make_duplex_apply_signal(
    duplex_apply_data<Value>& data, Input input, Reverse reverse)
{
    return duplex_apply_signal<Value, Input, Reverse>(
        data, std::move(input), std::move(reverse));
}

} // namespace detail

template<class Forward, class Reverse, class Arg>
auto
duplex_apply(core_context ctx, Forward&& forward, Reverse reverse, Arg arg)
{
    detail::duplex_apply_data<decltype(forward(forward_signal(arg)))>*
        data_ptr;
    get_cached_data(ctx, &data_ptr);
    auto& data = *data_ptr;
    bool args_ready = true;
    process_apply_arg(ctx, data.result, args_ready, data.input_id, arg);
    process_apply_body(
        ctx, data.result, args_ready, std::forward<Forward>(forward), arg);
    return detail::make_duplex_apply_signal(
        data, std::move(arg), std::move(reverse));
}

// alia_mem_fn(m) wraps a member function name in a lambda so that it can be
// passed as a function object. (It's the equivalent of std::mem_fn, but
// there's no need to provide the type name.)
#define ALIA_MEM_FN(m)                                                        \
    [](auto&& x, auto&&... args) {                                            \
        return x.m(std::forward<decltype(args)>(args)...);                    \
    }
#ifndef ALIA_STRICT_MACROS
#define alia_mem_fn(m) ALIA_MEM_FN(m)
#endif

} // namespace alia

#endif
