#ifndef ALIA_CORE_SIGNALS_UTILITIES_HPP
#define ALIA_CORE_SIGNALS_UTILITIES_HPP

#include <alia/core/signals/core.hpp>

// This file defines various utilities for working with signals.
// (These are mostly meant to be used internally.)

namespace alia {

// signals_all_have_values(signal_a, signal_b, ...) is a variadic function that
// returns true iff all its input signals have values.
inline bool
signals_all_have_values()
{
    return true;
}
template<class Signal, class... Rest>
bool
signals_all_have_values(Signal const& signal, Rest const&... rest)
{
    return signal_has_value(signal) && signals_all_have_values(rest...);
}

// When assigning value IDs for signals with value type Value, should we prefer
// to use a simple ID?
template<class Value>
struct type_prefers_simple_id : std::is_fundamental<Value>
{
};

// preferred_id_signal is used to decide whether to assign a 'simple' value ID
// (one that is simply the value itself) when a more complex form is available.
// The simple form will of course eliminate spurious ID changes, but for large
// values, it might be unreasonably expensive, so this tries to use the simple
// form only for value types where it would be appropriate.

template<
    class Derived,
    class Value,
    class Capabilities,
    class ComplexId,
    class = void>
struct preferred_id_signal
{
};

template<class Derived, class Value, class Capabilities, class ComplexId>
struct preferred_id_signal<
    Derived,
    Value,
    Capabilities,
    ComplexId,
    std::enable_if_t<type_prefers_simple_id<Value>::value>>
    : signal<Derived, Value, Capabilities>
{
    id_interface const&
    value_id() const override
    {
        if (this->has_value())
        {
            id_ = make_id_by_reference(this->read());
            return id_;
        }
        return null_id;
    }

 private:
    mutable simple_id_by_reference<Value> id_;
};

template<class Derived, class Value, class Capabilities, class ComplexId>
struct preferred_id_signal<
    Derived,
    Value,
    Capabilities,
    ComplexId,
    std::enable_if_t<!type_prefers_simple_id<Value>::value>>
    : signal<Derived, Value, Capabilities>
{
    id_interface const&
    value_id() const override
    {
        id_ = static_cast<Derived const*>(this)->complex_value_id();
        return id_;
    }

 private:
    mutable ComplexId id_;
};

// refresh_signal_view is useful to monitoring a signal and responding to
// changes in its value.
template<class Signal, class OnNewValue, class OnLostValue>
void
refresh_signal_view(
    captured_id& id,
    Signal signal,
    OnNewValue&& on_new_value,
    OnLostValue&& on_lost_value)
{
    if (signal.has_value())
    {
        if (!id.matches(signal.value_id()))
        {
            std::forward<OnNewValue>(on_new_value)(signal.read());
            id.capture(signal.value_id());
        }
    }
    else
    {
        if (!id.matches(null_id))
        {
            std::forward<OnLostValue>(on_lost_value)();
            id.capture(null_id);
        }
    }
}

// This form of refresh_signal_view takes a third lambda that contains "reset"
// code that is common to both cases.
template<class Signal, class OnNewValue, class OnLostValue, class OnEither>
void
refresh_signal_view(
    captured_id& id,
    Signal signal,
    OnNewValue&& on_new_value,
    OnLostValue&& on_lost_value,
    OnEither&& on_either)
{
    if (signal.has_value())
    {
        if (!id.matches(signal.value_id()))
        {
            std::forward<OnNewValue>(on_new_value)(signal.read());
            std::forward<OnEither>(on_either)();
            id.capture(signal.value_id());
        }
    }
    else
    {
        if (!id.matches(null_id))
        {
            std::forward<OnLostValue>(on_lost_value)();
            std::forward<OnEither>(on_either)();
            id.capture(null_id);
        }
    }
}

} // namespace alia

#endif
