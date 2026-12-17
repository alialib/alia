#pragma once

#include <alia/impl/context.hpp>

#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/substrate.h>

#include <source_location>
#include <type_traits>
#include <utility>

namespace alia {

// Get the memoized block type slot for the site identified by `Tag`.
template<typename Tag>
inline alia_substrate_block_type_slot*
get_memoized_block_type_slot()
{
    static alia_substrate_block_type_slot value{};
    return &value;
}

// `dynamic_block_type` owns a dynamic block type slot. It's for content that
// only exists at run time (e.g., a template that's loaded from data). Whatever
// owns the content should hold one of these, and everything that shows the
// content should use its slot. It can be destroyed while there are still
// blocks of its type. (See "BLOCK TYPES" in `alia/abi/kernel/substrate.h`.)
struct dynamic_block_type
{
    // A block can hold one with `use_object`, for content that nothing else
    // holds one for (as with `alia_substrate_use_dynamic_slot`).
    static constexpr alia_substrate_field_flags_t alia_field_flags
        = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_STRUCTURE;

    dynamic_block_type()
    {
        alia_substrate_init_dynamic_slot(&slot_);
    }

    ~dynamic_block_type()
    {
        alia_substrate_destroy_dynamic_slot(&slot_);
    }

    // Moving one leaves the original as a new slot, whose type hasn't been
    // discovered. (Don't move one during a pass that uses it.)
    dynamic_block_type(dynamic_block_type&& other) noexcept
        : dynamic_block_type()
    {
        std::swap(slot_, other.slot_);
    }
    dynamic_block_type&
    operator=(dynamic_block_type&& other) noexcept
    {
        dynamic_block_type moved(std::move(other));
        std::swap(slot_, moved.slot_);
        return *this;
    }

    dynamic_block_type(dynamic_block_type const&) = delete;
    dynamic_block_type&
    operator=(dynamic_block_type const&) = delete;

    // Get the slot, to pass to whatever begins a block for the content.
    alia_substrate_block_type_slot*
    slot()
    {
        return &slot_;
    }

 private:
    alia_substrate_block_type_slot slot_;
};

// Make the substrate site for `location`, with `label` as its label. (Outside
// of development builds, this is an empty site.)
inline alia_substrate_site
make_site(std::source_location const& location, char const* label = nullptr)
{
#if ALIA_DEVELOPMENT
    return alia_substrate_site{
        .file = location.file_name(),
        .label = label,
        .line = static_cast<uint32_t>(location.line()),
        .column = static_cast<uint32_t>(location.column())};
#else
    (void) location;
    (void) label;
    return alia_substrate_site{};
#endif
}

#define ALIA_CONCAT_(a, b) a##b
#define ALIA_CONCAT(a, b) ALIA_CONCAT_(a, b)

#define ALIA_UNIQUE_ID(base) ALIA_CONCAT(base, __COUNTER__)

#ifndef ALIA_UNUSED
#if defined(__GNUC__) || defined(__clang__)
#define ALIA_UNUSED __attribute__((unused))
#else
#define ALIA_UNUSED
#endif
#endif

// `condition_is_strictly_true(x)` and `condition_is_strictly_false(x)`
// evaluate `x` in a boolean context. Note that due to signal mechanics, these
// are not necessarily opposites of one another. (The C++ signals overload them
// in `alia/kernel/signals/core.hpp`.)

template<class T>
bool
condition_is_strictly_true(T&& x)
{
    return x ? true : false;
}

template<class T>
bool
condition_is_strictly_false(T&& x)
{
    return x ? false : true;
}

// `condition_has_value(x)` and `read_condition(x)` get the value that
// `ALIA_SWITCH` switches on. A plain value always has a value. (The C++
// signals overload them in `alia/kernel/signals/core.hpp`, so that a signal
// without a value enters no case.)

template<class T>
bool
condition_has_value(T const&)
{
    return true;
}

template<class T>
T const&
read_condition(T const& x)
{
    return x;
}

// MSVC likes to warn about shadowed local variables and function parameters,
// but there's really no way to implement these macros without potentially
// shadowing things (e.g., the `if_chain` of a nested `ALIA_IF`), so we need
// to disable those warnings within the macros. The same goes for the
// constant condition that `ALIA_IF` uses, and for Clang's warnings about
// unused variables.
#if defined(__clang__)
#define ALIA_DISABLE_MACRO_WARNINGS                                           \
    _Pragma("clang diagnostic push")                                          \
        _Pragma("clang diagnostic ignored \"-Wunknown-warning-option\"")      \
            _Pragma("clang diagnostic ignored \"-Wunused-but-set-variable\"") \
                _Pragma("clang diagnostic ignored \"-Wshadow\"")
#define ALIA_REENABLE_MACRO_WARNINGS _Pragma("clang diagnostic pop")
#elif defined(_MSC_VER)
#define ALIA_DISABLE_MACRO_WARNINGS                                           \
    __pragma(warning(push)) __pragma(warning(disable : 4456))                 \
        __pragma(warning(disable : 4457)) __pragma(warning(disable : 4127))
#define ALIA_REENABLE_MACRO_WARNINGS __pragma(warning(pop))
#else
#define ALIA_DISABLE_MACRO_WARNINGS
#define ALIA_REENABLE_MACRO_WARNINGS
#endif

// `if_chain` is the conditional of an `ALIA_IF` chain. It numbers the chain's
// branches as they're reached and decides which one is taken. The chain
// declares it in the init statement of an `if` that encloses all of its
// branches, so it ends the conditional (and with it, the taken branch's
// block) when the chain ends.
class if_chain
{
 public:
    if_chain(ui_context ctx, alia_substrate_site const& site)
        : ctx_(alia_ctx_kernel(ctx))
    {
        alia_substrate_begin_conditional_inline(
            ctx_, &conditional_, ALIA_SUBSTRATE_RETAIN_ALL, site);
    }

    ~if_chain()
    {
        alia_substrate_end_conditional_inline(ctx_, &conditional_);
    }

    if_chain(if_chain const&) = delete;
    if_chain&
    operator=(if_chain const&) = delete;

    // Reach the next branch, whose condition is `condition`, and take it if
    // `condition` is strictly true and every condition before it was
    // strictly false. (A condition that's neither, such as a signal without
    // a value, means that no branch is taken.) Return whether it was taken.
    template<class Condition>
    bool
    branch(
        Condition const& condition,
        alia_substrate_block_type_slot* slot,
        alia_substrate_site const& site)
    {
        uint16_t const index = next_index_++;
        if (blocked_)
            return false;
        // These calls are unqualified so that argument-dependent lookup finds
        // the overloads for signals, wherever they're declared.
        if (condition_is_strictly_true(condition))
        {
            alia_substrate_take_branch(ctx_, &conditional_, index, slot, site);
            return true;
        }
        if (!condition_is_strictly_false(condition))
            blocked_ = true;
        return false;
    }

    // Reach the chain's final `else` branch, and take it if every condition
    // before it was strictly false. Return whether it was taken.
    bool
    branch_else(
        alia_substrate_block_type_slot* slot, alia_substrate_site const& site)
    {
        uint16_t const index = next_index_++;
        if (blocked_)
            return false;
        alia_substrate_take_branch(ctx_, &conditional_, index, slot, site);
        return true;
    }

 private:
    alia_kernel_context* ctx_;
    alia_substrate_conditional conditional_;
    // index of the next branch that's reached
    uint16_t next_index_ = 0;
    // whether a condition was neither true nor false
    bool blocked_ = false;
};

// The following macros make if/else chains whose branches are the branches
// of a substrate conditional (see "Conditionals" in
// `docs/design/substrate.md`). They're used like
// their C++ equivalents, and they need no macro to end them:
//
//     ALIA_IF (x > 0)
//     {
//         ...
//     }
//     ALIA_ELSE_IF (x < 0)
//     {
//         ...
//     }
//     ALIA_ELSE
//     {
//         ...
//     }
//
// The branches that a refresh doesn't take are retained, inactive, until
// the chain is destroyed. A condition is only evaluated if the branches before
// it weren't taken (as in C++), so conditions after the first can't use the
// substrate. Since the chain is a C++ `if` statement, `break` and `continue`
// reach an enclosing loop, branches don't need braces, and the usual rule for
// a dangling `else` applies (so a chain that's nested in a branch needs
// braces around it if the outer chain goes on).
//
// `ALIA_IF` declares the chain's `if_chain` in the init statement of an `if`
// whose body is empty, so the rest of the chain is that `if`'s `else`, and
// the `if_chain` lives until the chain ends. Each branch is an `else if`
// whose condition asks the `if_chain` whether to take it. Nothing inside the
// chain's own `if` statements has an `else` of its own, so a following
// `ALIA_ELSE_IF` or `ALIA_ELSE` binds to the previous branch.
//
// `ALIA_IF_` takes the context as its first argument, and `ALIA_IF` assumes
// that it's a variable named `ctx`. The other macros don't need it.

#define ALIA_IF_(ctx, condition)                                              \
    ALIA_DISABLE_MACRO_WARNINGS                                               \
    if (::alia::if_chain _alia_if_chain(                                      \
            (ctx), ALIA_SITE("if (" #condition ")"));                         \
        false)                                                                \
    {                                                                         \
    }                                                                         \
    else if (                                                                 \
        _alia_if_chain.branch(                                                \
            (condition),                                                      \
            ::alia::get_memoized_block_type_slot<struct ALIA_UNIQUE_ID(       \
                alia_if_block_type_memo_tag_)>(),                             \
            ALIA_SITE("if (" #condition ")")))                                \
    ALIA_REENABLE_MACRO_WARNINGS

#define ALIA_IF(condition) ALIA_IF_ (ctx, condition)

#define ALIA_ELSE_IF(condition)                                               \
    ALIA_DISABLE_MACRO_WARNINGS                                               \
    else if (                                                                 \
        _alia_if_chain.branch(                                                \
            (condition),                                                      \
            ::alia::get_memoized_block_type_slot<struct ALIA_UNIQUE_ID(       \
                alia_if_block_type_memo_tag_)>(),                             \
            ALIA_SITE("else if (" #condition ")")))                           \
        ALIA_REENABLE_MACRO_WARNINGS

#define ALIA_ELSE                                                             \
    ALIA_DISABLE_MACRO_WARNINGS                                               \
    else if (                                                                 \
        _alia_if_chain.branch_else(                                           \
            ::alia::get_memoized_block_type_slot<struct ALIA_UNIQUE_ID(       \
                alia_if_block_type_memo_tag_)>(),                             \
            ALIA_SITE("else"))) ALIA_REENABLE_MACRO_WARNINGS

#ifndef ALIA_STRICT_MACROS
#define alia_if_(ctx, condition) ALIA_IF_ (ctx, condition)
#define alia_if(condition) ALIA_IF (condition)
#define alia_else_if(condition) ALIA_ELSE_IF (condition)
#define alia_else ALIA_ELSE
#endif

// Get the key of the case whose label's value is `value` (an integer or an
// enum value). Labels in one switch have distinct values, so any encoding
// that keeps them distinct works.
template<class T>
alia_id_view
switch_case_key(T value)
{
    if constexpr (std::is_enum_v<T>)
    {
        return switch_case_key(static_cast<std::underlying_type_t<T>>(value));
    }
    else
    {
        static_assert(
            std::is_integral_v<T>,
            "ALIA_CASE values must be integers or enum values.");
        if constexpr (std::is_signed_v<T>)
            return alia_id_make_i64(static_cast<int64_t>(value));
        else
            return alia_id_make_u64(static_cast<uint64_t>(value));
    }
}

// `switch_guard` is the switch of an `ALIA_SWITCH`. The macro declares it in
// the init statement of an `if` that encloses the C++ `switch`, so it ends
// the switch (and with it, the entered case's block) when the `switch` ends.
class switch_guard
{
 public:
    switch_guard(ui_context ctx, alia_substrate_site const& site)
        : ctx_(alia_ctx_kernel(ctx))
    {
        alia_substrate_begin_switch_inline(
            ctx_, &switch_, ALIA_SUBSTRATE_RETAIN_ALL, site);
    }

    ~switch_guard()
    {
        alia_substrate_end_switch_inline(ctx_, &switch_);
    }

    switch_guard(switch_guard const&) = delete;
    switch_guard&
    operator=(switch_guard const&) = delete;

    // Reach a case label whose key is `key` (null for `ALIA_DEFAULT`), and
    // enter its case, unless control fell through to it from another label.
    // In that case, the code that follows stays in the case of the label
    // that control entered at.
    void
    reach_case(
        alia_id_view key,
        alia_substrate_block_type_slot* slot,
        alia_substrate_site const& site)
    {
        if (!switch_.case_entered)
            alia_substrate_enter_case(ctx_, &switch_, key, slot, site);
    }

 private:
    alia_kernel_context* ctx_;
    alia_substrate_switch switch_;
};

// The following macros make C++ switch statements whose cases are the cases
// of a substrate switch (see "Switches" in `docs/design/substrate.md`). Their
// case values are the cases' keys, so they must be integers or enum values,
// as in C++. They're used like their C++ equivalents, with a colon after each
// label, and they need no macro to end them:
//
//     ALIA_SWITCH(mode)
//     {
//         ALIA_CASE(mode::view):
//             ...
//             break;
//         ALIA_CASE(mode::edit):
//         ALIA_CASE(mode::create):
//             ...
//             break;
//         ALIA_DEFAULT:
//             ...
//     }
//
// A case is the label that control enters at. A label that's reached by
// falling through from another doesn't enter its case, so the code after it
// stays in the entry label's case (and stacked labels work as they do in
// C++). The cases that a refresh doesn't enter are retained, inactive,
// until the switch is destroyed. A signal without a value enters no case, not
// even the default.
//
// `ALIA_SWITCH` declares the switch's `switch_guard` in the init statement of
// an `if` whose body is empty, followed by an `else if` that enters no case if
// the value is missing, so the C++ `switch` is the final `else`, and the
// guard lives until it ends. Each label is a C++ case label followed by a
// call that reaches it. The call is followed by a `goto` to a label that the
// macro leaves unfinished, so the colon that follows the macro finishes it,
// and the label's code reads as it would in C++.
//
// `ALIA_SWITCH_` takes the context as its first argument, and `ALIA_SWITCH`
// assumes that it's a variable named `ctx`. The other macros don't need it.

#define ALIA_SWITCH_(ctx, x)                                                  \
    ALIA_DISABLE_MACRO_WARNINGS                                               \
    if (::alia::switch_guard _alia_switch(                                    \
            (ctx), ALIA_SITE("switch (" #x ")"));                             \
        false)                                                                \
    {                                                                         \
    }                                                                         \
    else if (                                                                 \
        auto const& _alia_switch_value = (x);                                 \
        !::alia::condition_has_value(_alia_switch_value))                     \
    {                                                                         \
    }                                                                         \
    else                                                                      \
        switch (::alia::read_condition(_alia_switch_value))                   \
        ALIA_REENABLE_MACRO_WARNINGS

#define ALIA_SWITCH(x) ALIA_SWITCH_(ctx, x)

#define ALIA_CASE_WITH_LABEL_(c, label)                                       \
    case c:                                                                   \
        _alia_switch.reach_case(                                              \
            ::alia::switch_case_key(c),                                       \
            ::alia::get_memoized_block_type_slot<struct ALIA_UNIQUE_ID(       \
                alia_case_block_type_memo_tag_)>(),                           \
            ALIA_SITE("case " #c));                                           \
        goto label;                                                           \
        label

#define ALIA_CASE(c)                                                          \
    ALIA_CASE_WITH_LABEL_(c, ALIA_UNIQUE_ID(_alia_case_label_))

#define ALIA_DEFAULT_WITH_LABEL_(label)                                       \
    default:                                                                  \
        _alia_switch.reach_case(                                              \
            alia_id_null(),                                                   \
            ::alia::get_memoized_block_type_slot<struct ALIA_UNIQUE_ID(       \
                alia_case_block_type_memo_tag_)>(),                           \
            ALIA_SITE("default"));                                            \
        goto label;                                                           \
        label

#define ALIA_DEFAULT                                                          \
    ALIA_DEFAULT_WITH_LABEL_(ALIA_UNIQUE_ID(_alia_case_label_))

#ifndef ALIA_STRICT_MACROS
#define alia_switch_(ctx, x) ALIA_SWITCH_(ctx, x)
#define alia_switch(x) ALIA_SWITCH(x)
#define alia_case(c) ALIA_CASE(c)
#define alia_default ALIA_DEFAULT
#endif

// Run `content` inside a key scope that visits keys of `space`, or of a
// space of its own if `space` is `ALIA_INSTANCE_ID_NONE`. `content` is
// invoked as `content(scope)`. `policy` decides what happens to the blocks of
// keys that `content` stops visiting. That happens at the next sweep, which
// the UI system does after each refresh.
template<class Content>
void
key_scope(
    ui_context ctx,
    alia_instance_id space,
    alia_substrate_retention_policy policy,
    Content&& content,
    std::source_location const& location = std::source_location::current())
{
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        alia_ctx_kernel(ctx), space, policy, make_site(location));
    std::forward<Content>(content)(scope);
    alia_substrate_end_key_scope(alia_ctx_kernel(ctx), scope);
}

// Run `content` inside a key scope with a key space of its own, which
// destroys the blocks of keys that `content` stops visiting. `content` is
// invoked as `content(scope)`.
template<class Content>
void
key_scope(
    ui_context ctx,
    Content&& content,
    std::source_location const& location = std::source_location::current())
{
    key_scope(
        ctx,
        ALIA_INSTANCE_ID_NONE,
        ALIA_SUBSTRATE_RETAIN_NONE,
        std::forward<Content>(content),
        location);
}

// Run `content` inside a keyed substrate block for `key`, whose block type is
// in `slot`. This is for content whose C++ type doesn't say what it does
// (e.g., a page that's called through a function pointer). Whoever chooses the
// content supplies the slot, and content that uses different fields needs a
// different slot.
//
// - If the choices are fixed (e.g., a table of pages), each one can have a
//   static slot, stored next to its pointer. Static slots start out
//   zero-initialized, and their types are kept for the rest of the process, so
//   they should be permanent.
// - If the content is created at run time (e.g., templates that are loaded
//   from data), whatever holds it should also hold a `dynamic_block_type`, and
//   pass that object's slot.
//
// A key must stay with one slot for as long as its block lives. So if the
// content for a key can change, the key has to change with it (e.g., by
// pairing it with an ID of the content).
template<class Content>
void
keyed_block(
    ui_context ctx,
    alia_substrate_key_scope* scope,
    alia_id_view key,
    alia_substrate_block_type_slot* slot,
    Content&& content,
    std::source_location const& location = std::source_location::current())
{
    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(ctx),
        scope,
        key,
        slot,
        make_site(location, "keyed block"));
    std::forward<Content>(content)();
    alia_substrate_end_keyed_block(alia_ctx_kernel(ctx));
}

// Run `content` inside a keyed substrate block for `key`. The block's type is
// memoized by the type of `content`, so each call site (typically a unique
// lambda type) gets its own discovered type. If `content` can do different
// things on different calls, use the overload above, which takes a slot.
template<class Content>
void
keyed_block(
    ui_context ctx,
    alia_substrate_key_scope* scope,
    alia_id_view key,
    Content&& content,
    std::source_location const& location = std::source_location::current())
{
    keyed_block(
        ctx,
        scope,
        key,
        get_memoized_block_type_slot<std::remove_cvref_t<Content>>(),
        std::forward<Content>(content),
        location);
}

} // namespace alia
