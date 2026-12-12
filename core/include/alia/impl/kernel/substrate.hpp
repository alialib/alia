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

// MSVC likes to warn about shadowed local variables and function parameters,
// but there's really no way to implement these macros without potentially
// shadowing things, so we need to disable those warning within the macros.
// Similarly for Clang warning about unused variables.
#if defined(__clang__)
#define ALIA_DISABLE_MACRO_WARNINGS                                           \
    _Pragma("clang diagnostic push")                                          \
        _Pragma("clang diagnostic ignored \"-Wunknown-warning-option\"")      \
            _Pragma("clang diagnostic ignored \"-Wunused-but-set-variable\"")
#define ALIA_REENABLE_MACRO_WARNINGS _Pragma("clang diagnostic pop")
#elif defined(_MSC_VER)
#define ALIA_DISABLE_MACRO_WARNINGS                                           \
    __pragma(warning(push)) __pragma(warning(disable : 4456))                 \
        __pragma(warning(disable : 4457))
#define ALIA_REENABLE_MACRO_WARNINGS __pragma(warning(pop))
#else
#define ALIA_DISABLE_MACRO_WARNINGS
#define ALIA_REENABLE_MACRO_WARNINGS
#endif

// `if_block` owns/manages the substrate anchor for a single conditional
// branch.
struct if_block
{
    alia_ui_context* ctx = nullptr;
    // substrate anchor for this branch
    alia_substrate_anchor* anchor = nullptr;

    if_block(
        ui_context ctx_arg, bool condition, alia_substrate_site const& site)
        : ctx(ctx_arg),
          anchor(alia_substrate_use_anchor(alia_ctx_kernel(ctx_arg), site))
    {
        // Only refresh passes decide which branches are active. Other passes
        // follow what the last refresh decided.
        if (!condition && alia_is_refresh_pass(alia_ctx_kernel(ctx_arg)))
        {
            alia_substrate_deactivate_anchor(
                alia_ctx_substrate_system(alia_ctx_kernel(ctx_arg)), anchor);
        }
    }

    if_block(if_block const&) = delete;
    if_block&
    operator=(if_block const&) = delete;
};

struct scoped_conditional_block
{
    alia_ui_context* ctx_ = nullptr;

    scoped_conditional_block(
        ui_context ctx,
        alia_substrate_anchor* anchor,
        alia_substrate_block_type_slot* slot,
        alia_substrate_site const& site)
        : ctx_(ctx)
    {
        alia_substrate_begin_block(alia_ctx_kernel(ctx_), anchor, slot, site);
    }

    ~scoped_conditional_block()
    {
        alia_substrate_end_block(alia_ctx_kernel(ctx_));
    }

    scoped_conditional_block(scoped_conditional_block const&) = delete;
    scoped_conditional_block&
    operator=(scoped_conditional_block const&) = delete;
};

// The following are macros used to annotate control flow.
// They are used like their C equivalents, but require an `alia_end` after the
// end of their scope.
//
// Note that all come in two forms. One form ends in an underscore and takes
// the context as its first argument. The other form has no trailing underscore
// and assumes that the context is a variable named 'ctx'.

#define ALIA_IF_(ctx, condition)                                              \
    ALIA_DISABLE_MACRO_WARNINGS                                               \
    {                                                                         \
        bool _alia_else_condition ALIA_UNUSED;                                \
        {                                                                     \
            auto const& _alia_condition = (condition);                        \
            bool _alia_if_condition                                           \
                = ::alia::condition_is_strictly_true(_alia_condition);        \
            _alia_else_condition                                              \
                = ::alia::condition_is_strictly_false(_alia_condition);       \
            ::alia::if_block _alia_if_block(                                  \
                (ctx), _alia_if_condition, ALIA_SITE("if (" #condition ")")); \
            if (_alia_if_condition)                                           \
            {                                                                 \
                ::alia::scoped_conditional_block ALIA_UNUSED _alia_scope(     \
                    (ctx),                                                    \
                    _alia_if_block.anchor,                                    \
                    ::alia::get_memoized_block_type_slot<                     \
                        struct ALIA_UNIQUE_ID(                                \
                            alia_if_block_type_memo_tag_)>(),                 \
                    ALIA_SITE("if (" #condition ")"));                        \
                ALIA_REENABLE_MACRO_WARNINGS

#define ALIA_IF(condition) ALIA_IF_ (ctx, condition)

#define ALIA_ELSE_IF_(ctx, condition)                                         \
    ALIA_DISABLE_MACRO_WARNINGS                                               \
    }                                                                         \
    }                                                                         \
    {                                                                         \
        auto const& _alia_condition = (condition);                            \
        bool _alia_else_if_condition                                          \
            = _alia_else_condition                                            \
           && ::alia::condition_is_strictly_true(_alia_condition);            \
        _alia_else_condition                                                  \
            = _alia_else_condition                                            \
           && ::alia::condition_is_strictly_false(_alia_condition);           \
        ::alia::if_block _alia_if_block(                                      \
            (ctx),                                                            \
            _alia_else_if_condition,                                          \
            ALIA_SITE("else if (" #condition ")"));                           \
        if (_alia_else_if_condition)                                          \
        {                                                                     \
            ::alia::scoped_conditional_block ALIA_UNUSED _alia_scope(         \
                (ctx),                                                        \
                _alia_if_block.anchor,                                        \
                ::alia::get_memoized_block_type_slot<struct ALIA_UNIQUE_ID(   \
                    alia_if_block_type_memo_tag_)>(),                         \
                ALIA_SITE("else if (" #condition ")"));                       \
            ALIA_REENABLE_MACRO_WARNINGS

#define ALIA_ELSE_IF(condition) ALIA_ELSE_IF_ (ctx, condition)

#define ALIA_ELSE_(ctx)                                                       \
    ALIA_DISABLE_MACRO_WARNINGS                                               \
    }                                                                         \
    }                                                                         \
    {                                                                         \
        ::alia::if_block _alia_if_block(                                      \
            (ctx), _alia_else_condition, ALIA_SITE("else"));                  \
        if (_alia_else_condition)                                             \
        {                                                                     \
            ::alia::scoped_conditional_block ALIA_UNUSED _alia_scope(         \
                (ctx),                                                        \
                _alia_if_block.anchor,                                        \
                ::alia::get_memoized_block_type_slot<struct ALIA_UNIQUE_ID(   \
                    alia_if_block_type_memo_tag_)>(),                         \
                ALIA_SITE("else"));                                           \
            ALIA_REENABLE_MACRO_WARNINGS

#define ALIA_ELSE ALIA_ELSE_ (ctx)

#define ALIA_END                                                              \
    }                                                                         \
    }                                                                         \
    }

#ifndef ALIA_STRICT_MACROS
#define alia_if_(ctx, condition) ALIA_IF_ (ctx, condition)
#define alia_if(condition) ALIA_IF (condition)
#define alia_else_if_(ctx, condition) ALIA_ELSE_IF_ (ctx, condition)
#define alia_else_if(condition) ALIA_ELSE_IF (condition)
#define alia_else_(ctx) ALIA_ELSE_ (ctx)
#define alia_else ALIA_ELSE
#define alia_end ALIA_END
#endif

// Run `content` inside a key scope that visits keys of `table` (which other
// scopes can share). `content` is invoked as `content(scope)`. Keys that
// `content` stops visiting are destroyed by the next sweep (which the UI
// system does after each refresh).
template<class Content>
void
key_scope(
    ui_context ctx,
    alia_substrate_key_table* table,
    Content&& content,
    std::source_location const& location = std::source_location::current())
{
    alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
        alia_ctx_kernel(ctx), table, make_site(location));
    std::forward<Content>(content)(scope);
    alia_substrate_end_key_scope(alia_ctx_kernel(ctx), scope);
}

// Run `content` inside a key scope with a key table of its own. `content` is
// invoked as `content(scope)`.
template<class Content>
void
key_scope(
    ui_context ctx,
    Content&& content,
    std::source_location const& location = std::source_location::current())
{
    alia_substrate_key_table* table = alia_substrate_use_key_table(
        alia_ctx_kernel(ctx),
        ALIA_SUBSTRATE_KEY_TABLE_NORMAL,
        make_site(location));
    key_scope(ctx, table, std::forward<Content>(content), location);
}

// Run `content` inside a keyed substrate block for `key`.
// The block's type is memoized by the type of `content`, so each call site
// (typically a unique lambda type) gets its own discovered type.
template<class Content>
void
keyed_block(
    ui_context ctx,
    alia_substrate_key_scope* scope,
    alia_id_view key,
    Content&& content,
    std::source_location const& location = std::source_location::current())
{
    alia_substrate_begin_keyed_block(
        alia_ctx_kernel(ctx),
        scope,
        key,
        get_memoized_block_type_slot<std::remove_cvref_t<Content>>(),
        make_site(location, "keyed block"));
    std::forward<Content>(content)();
    alia_substrate_end_keyed_block(alia_ctx_kernel(ctx));
}

} // namespace alia
