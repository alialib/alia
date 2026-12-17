#ifndef ALIA_ABI_KERNEL_SUBSTRATE_H
#define ALIA_ABI_KERNEL_SUBSTRATE_H

#include <alia/abi/base/allocator.h>
#include <alia/abi/base/arena.h>
#include <alia/abi/base/ids.h>
#include <alia/abi/base/introspection.h>
#include <alia/abi/kernel/context.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/prelude.h>

#include <string.h>

// This file defines the data retrieval library used for associating mutable
// state and cached data with Alia components. It is designed so that each
// component emitted by an application is associated with a unique instance of
// data, even if there is no specific external identifier for that component.
//
// More generally, if you replace "component" with "subexpression evaluation"
// in the previous sentence, it can be used to associate data with particular
// points in the evaluation of any function. This can be useful in situations
// where you need to evaluate a particular function many times with slightly
// different inputs and you want to reuse the work that was done in earlier
// evaluations without a lot of manual bookkeeping.
//
// To understand what's going on here, imagine the evaluation of a function on
// a simple in-order, single-threaded processor. We can represent all possible
// execution flows using a single DAG where each node represents the execution
// of a particular instruction by the processor and edges represent the
// transition to the next instruction. Nodes with multiple edges leaving them
// represent the execution of branch instructions, while nodes with multiple
// edges coming in are points where multiple branches merge back into a single
// flow.
//
// Since the graph is a DAG, loops are represented by unrolling them.
// Similarly, function calls are represented by inlining the callee's graph
// into the caller's graph (with appropriate argument substitutions).
// Note that both of these features make the graph potentially infinite.
// Furthermore, if calls to function pointers are involved, parts of the graph
// may be entirely unknown.
//
// Thus, for an arbitrary function, we cannot construct its graph a priori.
// However, we CAN observe a particular evaluation of the function and
// construct its path through the graph. We can also observe multiple
// evaluations and construct the portion of the DAG that these executions
// cover. In other words, if we're only interested in portions of the graph
// that are reached by actual evaluations of the function, we can lazily
// construct them by simply observing those evaluations.
//
// And that is essentially what this library does. In order to use it, you
// must annotate the control flow in your function, and it uses these
// annotations to trace each evaluation's flow through the graph, constructing
// unexplored regions as they're encountered. The graph is used to store data
// that is made available to your function as it executes.
//
// One problem with all this is that sometimes a subexpression evaluation
// (i.e., a component) is associated with a particular piece of input data and
// the evaluation of that input data is not fixed within the graph (e.g., it's
// in a list of items where you can remove or shuffle items). In cases like
// this, we allow the application to attach an explicit key to the subgraph
// representing the evaluation of that expression, and we ensure that that
// subgraph is always used where that key is encountered.

ALIA_EXTERN_C_BEGIN

typedef struct alia_substrate_system alia_substrate_system;
typedef struct alia_substrate_block alia_substrate_block;
typedef struct alia_substrate_traversal alia_substrate_traversal;

// TODO: There's probably a better way to do this.
alia_substrate_system*
alia_ctx_substrate_system(alia_kernel_context* ctx);

// general allocator owned by `system`
alia_general_allocator*
alia_substrate_system_allocator(alia_substrate_system* system);

// LIFETIMES, LIFECYCLE BITS AND ROLES
//
// A field type's flags have four independent parts:
//
// - its lifetime, which says what resets its fields (one bit, or none)
// - the lifecycle bits that it opts into, which tell its fields about events
//   that don't reset them
// - its role, which says what its fields are for
// - whether its fields' instance IDs are used
//
// A use of a field reports what happened to the field since its last use, and
// a cleanup of a field says what's happening to it, both as bits, which are
// masked by the field's type's flags. A field's lifetime bit says that the
// field is new (on a use) or that it's being reset (on a cleanup). On nearly
// every pass, a use has no bits set, which promises that nothing happened to
// the field since its last use. (See "Lifetimes, lifecycle bits and roles" in
// `docs/design/substrate.md`.)

// field type flags, and the bits that uses and cleanups report
typedef uint32_t alia_substrate_field_flags_t;

enum
{
    // The lifetimes nest. A field with the cache lifetime is reset when its
    // block's caches are cleared, when the block is deactivated and when
    // it's created or destroyed. A field with the activation lifetime is
    // reset by all of those but cache clears, and one with the block
    // lifetime is only reset when its block is created or destroyed. A type
    // with no lifetime bit holds data that's valid as zeros. Its fields are
    // never reset (or reported as new), and they aren't cleaned up on
    // destruction either, so they can't hold anything that needs releasing.
    // (A type that's state or has a cleanup function must have a lifetime.) A
    // field that's reset is cleaned up (if its type has a cleanup function)
    // and then zeroed (or freed, on destruction), so its next use finds it
    // new.

    // lifetime of the caches of the field's block (until they're cleared)
    ALIA_SUBSTRATE_LIFETIME_CACHE = 1u << 0,
    // lifetime of the current activation of the field's block (until it's
    // deactivated)
    ALIA_SUBSTRATE_LIFETIME_ACTIVATION = 1u << 1,
    // lifetime of the field's block
    ALIA_SUBSTRATE_LIFETIME_BLOCK = 1u << 2,

    // The lifecycle bits report events, and a type only sees the ones that
    // it opts into. Several can be set at once (e.g., a reactivation also
    // reports a cache clear, since the deactivation cleared the caches).

    // creation of the field's block (on a use) - This includes blocks that
    // are being discovered.
    ALIA_SUBSTRATE_CREATED = 1u << 3,
    // reactivation of the field's block (on a use)
    ALIA_SUBSTRATE_REACTIVATED = 1u << 4,
    // clearing of the caches of the field's block, on its own or as part of
    // a deactivation - A cleanup with this bit is clearing them, and a use
    // with it is the field's first use since they were cleared.
    ALIA_SUBSTRATE_CACHE_CLEARED = 1u << 5,
    // discovery of the field's block (on a use) - The pass discards the
    // block. This is any block that's being discovered (whose fields are
    // being recorded to measure its memory layout) or that's nested in one.
    // Its fields only have to stay valid until the pass ends, so a type that
    // opts into this can skip anything with effects or costs outside the pass
    // (e.g., allocating resources or preparing text). (A type that doesn't
    // opt in initializes its fields as new ones, which is correct and only
    // wasteful.) Cleanups aren't told about discovery, so a field that skipped
    // something has to show it in its contents (e.g., by leaving a pointer
    // null).
    ALIA_SUBSTRATE_DISCOVERY = 1u << 6,
    // deactivation of the field's block (on a cleanup) - A field that's told
    // about this returns whether it holds modified state. State with the block
    // lifetime is always told about it (see `ALIA_SUBSTRATE_ROLE_STATE`).
    ALIA_SUBSTRATE_DEACTIVATED = 1u << 7,

    // all of the lifetime bits
    ALIA_SUBSTRATE_LIFETIME_BITS = ALIA_SUBSTRATE_LIFETIME_CACHE
        | ALIA_SUBSTRATE_LIFETIME_ACTIVATION | ALIA_SUBSTRATE_LIFETIME_BLOCK,
    // all of the lifecycle bits
    ALIA_SUBSTRATE_LIFECYCLE_BITS = ALIA_SUBSTRATE_CREATED
        | ALIA_SUBSTRATE_REACTIVATED | ALIA_SUBSTRATE_CACHE_CLEARED
        | ALIA_SUBSTRATE_DISCOVERY | ALIA_SUBSTRATE_DEACTIVATED,

    // A field's role is what it's for, independently of its lifetime (e.g.,
    // a cache can have the block lifetime, so that a count that it hands out
    // never starts over, and drop its contents when it's told that its
    // block's caches were cleared). The role is a number in
    // `ALIA_SUBSTRATE_ROLE_BITS`. Tools use it to group and color fields, and
    // to state costs (e.g., how much of a block is state and how much is
    // caches). It follows from what's lost if the field is lost. (The roles
    // are in the same enum as the bits, so that combining them stays within
    // one type.)

    // no particular role (e.g., raw memory) - This is the default (zero).
    ALIA_SUBSTRATE_ROLE_NONE = 0u << 8,
    // authoritative state, which can't be recomputed (e.g., application state)
    // - If it's lost, the user or the application loses something. State must
    // have a lifetime. State with the block lifetime is asked whether it's
    // modified when its block is deactivated: its cleanup function is told
    // about the deactivation and answers, or if it has none, it's considered
    // modified if any of its bytes is nonzero.
    ALIA_SUBSTRATE_ROLE_STATE = 1u << 8,
    // a widget's presence in the UI: its interaction (e.g., a key press in
    // progress), its animations and its layout - If it's lost, there might be
    // a glitch, but nothing that anyone wants back, so it's never modified
    // state.
    ALIA_SUBSTRATE_ROLE_PRESENTATION = 2u << 8,
    // data that's kept to make something quicker (e.g., text layout), which
    // can be recomputed - If it's lost, nothing looks different.
    ALIA_SUBSTRATE_ROLE_CACHE = 3u << 8,
    // the substrate's own structure (mount points, key scopes, conditionals,
    // switches and dynamic slots)
    ALIA_SUBSTRATE_ROLE_STRUCTURE = 4u << 8,

    // the bits of a type's flags that hold its role
    ALIA_SUBSTRATE_ROLE_BITS = 0xffu << 8,

    // The instance IDs of the type's fields are used. Every field has an ID,
    // so this says which ones matter. It goes with any role (e.g., the ID of a
    // text block's cache also identifies the text on screen). It's only a hint
    // for tools, so a use returns its field's ID whether or not the type has
    // this. (Leaving it out saves nothing either, since a block's IDs are
    // allocated as one range.) A type whose fields hold nothing but their IDs
    // has this, no size and no lifetime.
    ALIA_SUBSTRATE_USES_ID = 1u << 16,
};

// Get the role in the field type flags `flags`.
static inline alia_substrate_field_flags_t
alia_substrate_role_of(alia_substrate_field_flags_t flags)
{
    return flags & ALIA_SUBSTRATE_ROLE_BITS;
}

// SITES

// `alia_substrate_site` identifies a place in the code that uses the
// substrate or begins a block. Sites are passed by value, and they're only
// recorded (in the block's type, during discovery) in development builds. In
// other builds, `ALIA_SITE` produces an empty site.
typedef struct alia_substrate_site
{
    // source file - This is null if the site is empty.
    char const* file;
    // name of what's at the site, or null - For a field, this is the name of
    // the variable that holds it. For a block, it's the construct that begins
    // the block (e.g., the condition of an `ALIA_IF`, as written). For a
    // component, it's the component's name.
    char const* label;
    // line within `file`
    uint32_t line;
    // column within the line, or 0 if it's unknown (as it is from C) - Note
    // that this also keeps the site free of padding. (See "Fields and sites"
    // in `docs/design/substrate.md`.)
    uint32_t column;
} alia_substrate_site;

// Make the site of the code where this appears, with `label` as its label.
// (`label` must be a string with static storage duration, or null.)
#if ALIA_DEVELOPMENT
#define ALIA_SITE(label)                                                      \
    ALIA_BRACED_INIT(alia_substrate_site, __FILE__, (label), __LINE__, 0)
#else
#define ALIA_SITE(label)                                                      \
    ALIA_BRACED_INIT(alia_substrate_site, NULL, NULL, 0, 0)
#endif

// FIELDS
//
// Each use of the substrate reaches a field in the current block. A field's
// type describes what it stores. The block's type records the offset, size and
// type of each of its fields when the block is discovered, and every later
// traversal of a block of that type has to use the same fields, with the same
// sizes, in the same order. (Development builds check this.)
//
// Each field also has an instance ID, which identifies it for as long as its
// block lives. A block's fields have consecutive IDs.

// CLEANUPS
//
// A block's fields are cleaned up when its caches are cleared, when it's
// deactivated and when it's destroyed. Each of those is a set of bits:
//
// - A cache clear is `ALIA_SUBSTRATE_LIFETIME_CACHE` and
//   `ALIA_SUBSTRATE_CACHE_CLEARED`.
// - A deactivation is those two along with
//   `ALIA_SUBSTRATE_LIFETIME_ACTIVATION` and `ALIA_SUBSTRATE_DEACTIVATED`.
// - A destruction is every lifetime bit.
//
// A field's cleanup function gets those bits masked by its type's flags (plus
// `ALIA_SUBSTRATE_DEACTIVATED` for state with the block lifetime), and it's
// only called if any are left. A field whose lifetime bit is left is being
// reset, so it releases everything, and the substrate then zeroes its memory
// (or frees it, on destruction). Otherwise, the field isn't being reset, and
// the bits are notices of events. A field that was reset and hasn't been used
// since isn't cleaned up again, since it's zeroed.

// function that cleans up a field - `bits` says what's happening to it (see
// "CLEANUPS" above). On `ALIA_SUBSTRATE_DEACTIVATED`, it returns whether the
// field still holds modified state (state that has changed since the field
// was initialized and that's worth keeping), and it should return false if it
// doesn't track that. The return is ignored otherwise.
typedef bool (*alia_substrate_cleanup_fn)(
    alia_substrate_system* system,
    void* field,
    alia_substrate_field_flags_t bits);

// VALUES
//
// Tools read the values of fields through the describe functions of their
// types, which report them to a value sink (see "VALUES" in
// `alia/abi/base/introspection.h`).

// function that reports a field's value (and optionally its details) to
// `sink` - It must handle fields whose blocks have been deactivated.
typedef void (*alia_substrate_describe_fn)(
    void const* field, alia_value_sink const* sink);

// the `size` of a field type whose fields' sizes are passed by their uses
#define ALIA_SUBSTRATE_VARIABLE_SIZE UINT32_MAX

// `alia_substrate_field_type` describes what a field stores. Field types are
// identified by their addresses, so each one must have static storage
// duration, and every use of a field must pass the same one. A field type
// usually fixes the size of its fields, but one type can also describe values
// of different sizes (e.g., a struct that ends in a flexible array member).
// Such a type's size is `ALIA_SUBSTRATE_VARIABLE_SIZE`, and each use passes
// the size of its field (with `alia_substrate_use_sized`).
typedef struct alia_substrate_field_type
{
    // alignment of the field in bytes
    uint32_t alignment;
    // size of every field of the type in bytes, or
    // `ALIA_SUBSTRATE_VARIABLE_SIZE` - Note that this has to be set like the
    // alignment. (Leaving it out makes every field of the type empty.)
    uint32_t size;
    // cleanup function, or null if the field doesn't need cleaning up - Note
    // that it's called on every field of the type that was initialized,
    // including fields in blocks that are being discovered. It can also say
    // whether the field holds modified state (see `alia_substrate_cleanup_fn`
    // and `ALIA_SUBSTRATE_ROLE_STATE`). A type with a cleanup function must
    // have a lifetime, since a field without one isn't cleaned up on
    // destruction.
    alia_substrate_cleanup_fn cleanup;
    // module that defines the type (for inspection), or null for the
    // application - For a type that holds other types (e.g., a template),
    // this is the module that defines the outer one.
    alia_module const* module;
    // name of the type (for inspection), or null - This should be the name of
    // the type in the code that defines it, without its module's prefix
    // (e.g., `text_buffer` for `alia_text_buffer`), since tools show it as it
    // is.
    char const* name;
    // description function (for inspection), or null
    alia_substrate_describe_fn describe;
    // the type's lifetime, the lifecycle bits that it opts into, its role and
    // whether its fields' IDs are used (see "LIFETIMES, LIFECYCLE BITS AND
    // ROLES" above) - Leaving this out gives the type no lifetime (so its
    // fields are never reset), no lifecycle bits and no role, which is only
    // right for plain data.
    alia_substrate_field_flags_t flags;
    // short explanation of what fields of the type are for (for inspection),
    // or null
    char const* doc;
} alia_substrate_field_type;

// Make a field type that stores a `T`, defined by `module` and named `name`,
// with no cleanup function. `flags` are its flags (its lifetime, lifecycle
// bits and role, and whether its fields' IDs are used). (They're required, so
// that a type can't have no lifetime by accident.)
#ifdef __cplusplus
#define ALIA_FIELD_TYPE(T, module, name, flags)                               \
    ALIA_BRACED_INIT(                                                         \
        alia_substrate_field_type,                                            \
        (uint32_t) alignof(T),                                                \
        (uint32_t) sizeof(T),                                                 \
        NULL,                                                                 \
        (module),                                                             \
        (name),                                                               \
        NULL,                                                                 \
        (alia_substrate_field_flags_t) (flags))
#else
#define ALIA_FIELD_TYPE(T, module, name, flags)                               \
    {(uint32_t) _Alignof(T),                                                  \
     (uint32_t) sizeof(T),                                                    \
     NULL,                                                                    \
     (module),                                                                \
     (name),                                                                  \
     NULL,                                                                    \
     (alia_substrate_field_flags_t) (flags)}
#endif

// entry in a block type's table of fields - Each use of a field is checked
// against its entry (in hardened and development builds), and the entry says
// where the field is in its block. A table ends with an entry whose type is
// null, so a use past the last field fails the check.
typedef struct alia_substrate_field
{
    // offset of the field within its block
    uint32_t offset;
    // size of the field in bytes
    uint32_t size;
    alia_substrate_field_type const* type;
} alia_substrate_field;

// use of a field, as `alia_substrate_use` returns it - Note that `flags` comes
// before `id`. MSVC callers copy the last 8 bytes of the struct with one load,
// and with the flags there, that load would also cover the padding after them
// and miss the 4-byte store that wrote them, which stalls (and doubled the
// cost of a use).
typedef struct alia_substrate_field_use
{
    // pointer to the field
    void* ptr;
    // what happened to the field since its last use (see "LIFETIMES,
    // LIFECYCLE BITS AND ROLES" above)
    alia_substrate_field_flags_t flags;
    // the field's instance ID - In a block that's being discovered, this is
    // only valid until the end of the pass, and it can't be the ID of a field
    // that lives longer.
    alia_instance_id id;
} alia_substrate_field_use;

// Determine whether the field that `use` reached is new (and zeroed), which is
// when it needs initializing.
static inline bool
alia_substrate_field_is_new(alia_substrate_field_use use)
{
    return (use.flags & ALIA_SUBSTRATE_LIFETIME_BITS) != 0;
}

// Use a field of type `type` in the current substrate block. The type has to
// fix the size of its fields.
//
// The `flags` of the result say what happened to the field since its last use
// (see "LIFETIMES, LIFECYCLE BITS AND ROLES" above). The field is new if its
// lifetime bit is set (which `alia_substrate_field_is_new` tests), and then it
// should be initialized. A new field's memory is zeroed, so a field whose
// initial value is all zeros needs no initialization.
alia_substrate_field_use
alia_substrate_use(
    alia_kernel_context* ctx,
    alia_substrate_field_type const* type,
    alia_substrate_site site);

// Use a field of type `type` whose size is `size` bytes in the current
// substrate block, as `alia_substrate_use` does. Every use of the field must
// pass the same size. This is for types whose size is
// `ALIA_SUBSTRATE_VARIABLE_SIZE`, but a type that fixes its size can be used
// too, if `size` is that size.
alia_substrate_field_use
alia_substrate_use_sized(
    alia_kernel_context* ctx,
    alia_substrate_field_type const* type,
    size_t size,
    alia_substrate_site site);

// Use a field with no bytes, and return its instance ID.
alia_instance_id
alia_substrate_use_id(alia_kernel_context* ctx, alia_substrate_site site);

// the field type of the fields that `alia_substrate_use_id` uses, which only
// hold their instance IDs - It has no role, since it doesn't know what the IDs
// are for. (Elements have a type of their own. See `alia_element_use_id`.)
extern alia_substrate_field_type const alia_substrate_id_field_type;

// INLINE USES
//
// `alia_substrate_use_inline`, `alia_substrate_use_sized_inline` and
// `alia_substrate_use_id_inline` do what `alia_substrate_use`,
// `alia_substrate_use_sized` and `alia_substrate_use_id` do, but they handle
// the common case inline, where the current block's type has its fields. They
// read and advance the traversal's cursor, and anything else calls the
// exported functions. So they're a convenience for C and C++ callers.
// Bindings that can't use them can call the exported functions or reimplement
// them from the cursor.
//
// The core keeps the cursor consistent with what the inline uses expect:
// - After any use, `field_index` counts the uses so far in the current
//   block, and the last field's ID is `id_base + field_index - 1`.
// - `fields` is null whenever the current block's uses can't be checked
//   against a table (i.e., while its fields are being recorded, and outside
//   of any block).
//
// `ALIA_HARDENED` and `ALIA_DEVELOPMENT` apply to each caller's inline uses.
// A hardened caller checks each inline use against the field's entry and
// leaves any mismatch to the exported function, which reports it. (A use of a
// type that fixes its size only compares the type, since every field of the
// type has its size.) In development builds, every use calls the exported
// function, which also checks its site.

// `alia_substrate_cursor` is the part of a traversal's state that inline uses
// read and advance. It describes the current block.
typedef struct alia_substrate_cursor
{
    alia_substrate_block* block;
    // the table of the block's fields, or null if the block's uses can't be
    // checked against one
    alia_substrate_field const* fields;
    // instance ID of the block's first field
    alia_instance_id id_base;
    // index of the next field within the block
    uint32_t field_index;
    // what happened to the block since its last traversal (the bits that its
    // fields' uses report, before they're masked by their types' flags)
    uint8_t bits;
    // what holds the block, and if that's a conditional, the index of the
    // branch that the block is - Only the core uses these (for paths). They're
    // here because they fit in the cursor's padding.
    uint8_t holder;
    uint16_t branch_index;
} alia_substrate_cursor;

// Get the cursor of the traversal that `ctx` is part of. (It's at the start
// of the traversal's state.)
static inline alia_substrate_cursor*
alia_ctx_substrate_cursor(alia_kernel_context* ctx)
{
    return (alia_substrate_cursor*) alia_ctx_substrate(ctx);
}

// Determine whether the next use at `cursor`, of a field of type `type`, can
// be handled inline. If `check_size` is set, the field must also have size
// `size`.
static inline bool
alia_substrate_cursor_accepts(
    alia_substrate_cursor const* cursor,
    alia_substrate_field_type const* type,
    size_t size,
    bool check_size)
{
#if ALIA_DEVELOPMENT
    // Development builds perform extra checks internally.
    (void) cursor;
    (void) type;
    (void) size;
    (void) check_size;
    return false;
#elif ALIA_HARDENED
    return cursor->fields && cursor->fields[cursor->field_index].type == type
        && (!check_size || cursor->fields[cursor->field_index].size == size);
#else
    (void) type;
    (void) size;
    (void) check_size;
    return cursor->fields != NULL;
#endif
}

// Get a pointer to the next field at `cursor`. This is only valid when the
// cursor accepts the field (see `alia_substrate_cursor_accepts`). It doesn't
// advance the cursor.
static inline void*
alia_substrate_cursor_field(alia_substrate_cursor const* cursor)
{
    return (uint8_t*) cursor->block
         + cursor->fields[cursor->field_index].offset;
}

// Use a field of type `type` in the current substrate block, as
// `alia_substrate_use` does.
static inline alia_substrate_field_use
alia_substrate_use_inline(
    alia_kernel_context* ctx,
    alia_substrate_field_type const* type,
    alia_substrate_site site)
{
    alia_substrate_cursor* cursor = alia_ctx_substrate_cursor(ctx);
    void* ptr;
    if (alia_substrate_cursor_accepts(cursor, type, 0, false))
    {
        ptr = alia_substrate_cursor_field(cursor);
        ++cursor->field_index;
    }
    else
    {
        ptr = alia_substrate_use(ctx, type, site).ptr;
    }
    // The rest of the result comes from the cursor, whichever way the field
    // was reached. (Returning the exported function's result from its branch
    // made MSVC keep the result in memory on both, and copying it out
    // stalled.) So a caller that doesn't read the ID doesn't compute it.
    return ALIA_BRACED_INIT(
        alia_substrate_field_use,
        ptr,
        (alia_substrate_field_flags_t) (cursor->bits & type->flags),
        alia_instance_id_at(cursor->id_base, cursor->field_index - 1));
}

// Use a field of type `type` whose size is `size` bytes in the current
// substrate block, as `alia_substrate_use_sized` does.
static inline alia_substrate_field_use
alia_substrate_use_sized_inline(
    alia_kernel_context* ctx,
    alia_substrate_field_type const* type,
    size_t size,
    alia_substrate_site site)
{
    alia_substrate_cursor* cursor = alia_ctx_substrate_cursor(ctx);
    void* ptr;
    if (alia_substrate_cursor_accepts(cursor, type, size, true))
    {
        ptr = alia_substrate_cursor_field(cursor);
        ++cursor->field_index;
    }
    else
    {
        ptr = alia_substrate_use_sized(ctx, type, size, site).ptr;
    }
    // (See `alia_substrate_use_inline`.)
    return ALIA_BRACED_INIT(
        alia_substrate_field_use,
        ptr,
        (alia_substrate_field_flags_t) (cursor->bits & type->flags),
        alia_instance_id_at(cursor->id_base, cursor->field_index - 1));
}

// Use a field with no bytes, and return its instance ID, as
// `alia_substrate_use_id` does. (This only compares the field's type, since
// it doesn't touch the field's memory.)
static inline alia_instance_id
alia_substrate_use_id_inline(
    alia_kernel_context* ctx, alia_substrate_site site)
{
    alia_substrate_cursor* cursor = alia_ctx_substrate_cursor(ctx);
    if (alia_substrate_cursor_accepts(
            cursor, &alia_substrate_id_field_type, 0, false))
    {
        return alia_instance_id_at(cursor->id_base, cursor->field_index++);
    }
    return alia_substrate_use_id(ctx, site);
}

// A mount point is a place where a nested substrate block can be mounted.
// Every block but the root's is mounted at one, and the block can be swapped
// (e.g., as a conditional changes branches). Technically, it's just a pointer
// to the block.
typedef struct alia_substrate_mount_point
{
    alia_substrate_block* block;
} alia_substrate_mount_point;

// Use a mount point in the current substrate block.
alia_substrate_mount_point*
alia_substrate_use_mount_point(
    alia_kernel_context* ctx, alia_substrate_site site);

// Reset `mount`, destroying the block that's mounted at it (if any).
void
alia_substrate_reset_mount_point(
    alia_substrate_system* system, alia_substrate_mount_point* mount);

// Deactivate `mount`. If a block is mounted at it, any transient or cached
// data will be cleared from the block (and from the blocks nested within it),
// but the block itself will stay mounted for possible reactivation.
// Deactivating a block that's already inactive does nothing. The block becomes
// active again when it's next traversed. (See the deactivation log below.)
void
alia_substrate_deactivate_mount_point(
    alia_substrate_system* system, alia_substrate_mount_point* mount);

// Clear the caches of every active block of `system` (see "CLEANUPS" above).
// Unlike deactivation, this doesn't change which blocks are active, it doesn't
// touch the deactivation log and it keeps fields with the activation lifetime.
// (Inactive blocks are skipped, since deactivation already cleared them, and
// so are blocks whose caches were cleared and that haven't been traversed
// since.) The next traversal of each cleared block reports
// `ALIA_SUBSTRATE_LIFETIME_CACHE` and `ALIA_SUBSTRATE_CACHE_CLEARED`. This can
// be called outside of any pass, e.g., to make caches release resources that
// are about to be destroyed.
void
alia_substrate_clear_caches(alia_substrate_system* system);

// DEACTIVATION LOG
//
// Whenever a block goes from active to inactive (or is destroyed while
// active), the substrate system records the block's range of instance IDs (the
// IDs of its fields) in its deactivation log. This lets consumers of content
// that's keyed by instance IDs (e.g., retained display trees) learn which
// content has gone away without searching for it.
//
// Each entry has a sequence number, and readers keep a cursor (the sequence
// number of the next entry they haven't read). Whoever owns the readers is
// responsible for trimming the log to the oldest cursor. Sequence numbers are
// 32 bits wide and wrap around.
//
// If a block is reactivated while its entry is still in the log, the entry is
// retracted. Retracted entries stay in the log (so sequence numbers don't
// change), but their count is set to 0. Thus, readers can be sure that any
// non-empty entries that they observe refer to blocks that are genuinely
// inactive (or destroyed).
//
// Note that the log has a fixed capacity (1024 entries by default). Once it's
// full, the oldest entries are discarded to make room, so readers must be able
// to cope with missing entries. (This has to be true anyway because entries
// can disappear for many reasons even while their substrate block is still
// active. This mechanism is only designed to help make bulk deletions more
// efficient to detect.)

// Get the sequence number that the next entry in the log of `system` will
// have. (A new reader should start its cursor here.)
uint32_t
alia_substrate_deactivation_log_end(alia_substrate_system const* system);

// Read the entries in the log of `system` from sequence number `cursor`
// onward. Return a pointer to the first one and set `*count` to the number of
// entries. If the entry at `cursor` has already been discarded, reading
// starts with the oldest entry that remains. The pointer remains valid until
// the next substrate operation on `system`. After reading, the reader should
// advance its cursor to `alia_substrate_deactivation_log_end`.
alia_instance_id_range const*
alia_substrate_read_deactivations(
    alia_substrate_system const* system, uint32_t cursor, uint32_t* count);

// Discard the entries in the log of `system` that come before sequence number
// `cursor`. Note that `cursor` must not be past the end of the log.
void
alia_substrate_trim_deactivation_log(
    alia_substrate_system* system, uint32_t cursor);

// Set the capacity of the log of `system` to `capacity` entries. If the log
// holds more entries than that, only the newest ones are kept. Sequence
// numbers (and thus readers' cursors) are unaffected. A capacity of 0
// disables the log.
void
alia_substrate_set_deactivation_log_capacity(
    alia_substrate_system* system, uint32_t capacity);

// BLOCK TYPES
//
// A block type describes blocks: their size, alignment and fields. A type is
// discovered the first time that a block is begun with its slot (during a
// refresh pass), and it never changes. So whatever a slot is used for has to
// use the same fields every time.
//
// - A static slot stands for a place in the code. It's normally a static, and
//   its type is kept for the rest of the process.
// - A dynamic slot stands for content that only exists at run time (e.g., a
//   template that's loaded from data, or a node of an interpreted UI
//   description), and whatever owns the content owns the slot. Its type is
//   freed once the slot and every block of the type are gone, so the slot can
//   be destroyed while there are still blocks of its type. If the content
//   changes in a way that changes its fields, it needs a new slot. (See
//   "Static and dynamic slots" in `docs/design/substrate.md`.)
//
// Anything that begins a block takes either kind. A key must stay with one
// slot for as long as its block lives, so if the content that a key stands for
// can change, the key has to change with it (e.g., by pairing it with an ID of
// the content).
//
// Systems on different threads can share static slots. A dynamic slot and its
// blocks belong to one thread at a time.

// opaque block type
typedef struct alia_substrate_block_type alia_substrate_block_type;

// This bit is set in the `type_bits` of a dynamic slot.
#define ALIA_SUBSTRATE_DYNAMIC_SLOT_BIT 0x80000000u

// where the block type of a place in the code or of some run-time content is
// kept - A slot that's zero-initialized is a static one. Dynamic slots have to
// be initialized with `alia_substrate_init_dynamic_slot`. The first use of a
// slot writes its type's index into it, so share a slot by passing around its
// address, not by copying it.
typedef struct alia_substrate_block_type_slot
{
    // the index of the slot's type, or 0 if it hasn't been discovered yet,
    // with `ALIA_SUBSTRATE_DYNAMIC_SLOT_BIT` set if the slot is dynamic
    uint32_t type_bits;
} alia_substrate_block_type_slot;

// Initialize `slot` as a dynamic slot, whose type hasn't been discovered.
void
alia_substrate_init_dynamic_slot(alia_substrate_block_type_slot* slot);

// Destroy a dynamic slot. It can't be used again (unless it's initialized
// again), and that includes the rest of any pass that's discovering its type.
// Blocks of its type aren't affected.
void
alia_substrate_destroy_dynamic_slot(alia_substrate_block_type_slot* slot);

// Use a dynamic slot from the current substrate block. This is for content
// that nothing else holds a slot for (e.g., a panel that runs a script that
// the user is editing). The slot lives as long as the block, so if the content
// can change, the block has to change with it (e.g., by being a keyed block or
// a case of a switch whose key is an ID of the content). Note that each new
// slot costs a discovery the first time it's used, so content that's repeated
// should share one.
alia_substrate_block_type_slot*
alia_substrate_use_dynamic_slot(
    alia_kernel_context* ctx, alia_substrate_site site);

// Set the allocator that the table of block types uses for the types that it
// holds. This must be called before the first block type is created. By
// default, the table uses the system heap.
void
alia_substrate_set_block_type_allocator(alia_general_allocator allocator);

// Determine if the block type in `slot` needs to be discovered. (This mustn't
// be called while another thread could be discovering it.)
static inline bool
alia_substrate_block_needs_discovery(
    alia_substrate_block_type_slot const* slot)
{
    return (slot->type_bits & ~ALIA_SUBSTRATE_DYNAMIC_SLOT_BIT) == 0;
}

// Begin the scope of a child substrate block mounted at `mount`.
// `slot` holds the index of the block's type (and is updated by discovery),
// and `site` is where the block begins. If the slot hasn't been discovered,
// the traversal enters discovery mode for the block. (That's only allowed on
// refresh passes. On other passes, the block is still traversed in discovery
// mode, but a refresh is requested instead.)
void
alia_substrate_begin_block(
    alia_kernel_context* ctx,
    alia_substrate_mount_point* mount,
    alia_substrate_block_type_slot* slot,
    alia_substrate_site site);

// Begin a standalone block mounted at `mount`. A standalone block's type
// belongs to its owner rather than to a site, so it suits content that's
// dispatched dynamically through one place in the code (e.g., the root
// block). `*type` holds the type. It's null until the block is discovered,
// and it's owned by the caller, who must release it (with
// `alia_substrate_release_block_type`) after destroying the block.
void
alia_substrate_begin_standalone_block(
    alia_kernel_context* ctx,
    alia_substrate_mount_point* mount,
    alia_substrate_block_type** type,
    alia_substrate_site site);

// Release a standalone block type. Every block of the type must have been
// destroyed. `type` can be null.
void
alia_substrate_release_block_type(
    alia_substrate_system* system, alia_substrate_block_type* type);

// End the scope of the current substrate block.
void
alia_substrate_end_block(alia_kernel_context* ctx);

// COMPONENTS
//
// Component functions can mark where they begin and end, so that tools can
// show the code as a tree of components (see "Presenting the substrate" in
// `docs/design/inspection.md`). A component's markers are recorded in the
// current block's type, alongside its fields (but not as fields), and they
// follow the same rules as fields: every traversal of the block has to reach
// the same markers in the same order and at the same places among its fields
// (e.g., a component that's called in a loop has to be inside the loop's
// keyed blocks). A component has to end in the block that it began in.
//
// Markers are only recorded in development builds. In other builds, these
// calls do nothing, and blocks have the same fields either way.

// Begin a component. `module` is the module that the component belongs to
// (e.g., `&alia_core_module`), or null for the application's components. The
// site's label is the component's name.
void
alia_substrate_begin_component(
    alia_kernel_context* ctx,
    alia_module const* module,
    alia_substrate_site site);

// End the current component.
void
alia_substrate_end_component(alia_kernel_context* ctx);

// Begin a component that belongs to Alia, named `name`, at the code where
// this appears. (This is for Alia's own components. It compiles to nothing
// outside of development builds.)
#if ALIA_DEVELOPMENT
#define ALIA_BEGIN_CORE_COMPONENT(ctx, name)                                  \
    alia_substrate_begin_component((ctx), &alia_core_module, ALIA_SITE(name))
#define ALIA_END_CORE_COMPONENT(ctx) alia_substrate_end_component(ctx)
#else
#define ALIA_BEGIN_CORE_COMPONENT(ctx, name) ((void) (ctx))
#define ALIA_END_CORE_COMPONENT(ctx) ((void) (ctx))
#endif

// Get the structural path to `object` as an ID view. (See "Path IDs" in
// `docs/design/ids_and_routing.md`.)
//
// NOTES:
// - `object` must lie in the current substrate block.
// - A keyed block's path goes through its key space's field rather than its
//   key scope, so it stays the same when the block moves to another scope.
// - Nothing under a block that's being discovered has a path, so this returns
//   a null ID there.
// - The returned ID view uses the context's scratch arena, so it should be
//   separately captured if it needs to persist.
alia_id_view
alia_substrate_path_for_object(alia_kernel_context* ctx, void* object);

// RETENTION POLICIES

// what an owner of blocks does with a block that it stops visiting (see
// "Retention policies" in `docs/design/substrate.md`) - A block that's
// retained is deactivated, and it's retained until its owner visits it again
// or is destroyed.
typedef enum alia_substrate_retention_policy
{
    // don't retain any blocks
    ALIA_SUBSTRATE_RETAIN_NONE,
    // only retain blocks that have modified state
    ALIA_SUBSTRATE_RETAIN_MODIFIED,
    // retain all blocks
    ALIA_SUBSTRATE_RETAIN_ALL
} alia_substrate_retention_policy;

// KEY SCOPES
//
// Keyed blocks are blocks that are identified by explicit `alia_id_view` keys
// rather than by their place in the code, so they can move within the
// evaluation order without losing state (e.g., the items of a list).
//
// A key scope is where keyed blocks are visited, and it owns the lifetimes of
// the blocks that it visits (see "Keyed blocks" in
// `docs/design/substrate.md`). It's a field of the block that uses it. Its
// keys are in a key space, which is an instance ID. A scope can have a space
// of its own, or several scopes can share one (e.g., the instance ID of a
// field that the code declares for it), and then a key can move from one
// scope to another, taking its block with it. A scope must be in the block of
// the field whose ID is its space, or in a block nested in it.
//
// - Each key is visited at most once per pass, in any scope of its space.
//   Development builds report a second visit. In other builds, each repeated
//   visit gets a block of its own, as if the key were a different one (though
//   which of them a block's state follows can change as keys come and go).
// - Sweeping is explicit (`alia_substrate_sweep_system`), and it only
//   happens after a complete refresh (one that discovered nothing). In the
//   scopes that the refresh traversed, it applies each scope's retention
//   policy to the blocks of the keys that the refresh didn't visit. The UI
//   system sweeps after each refresh.
// - A block that a scope retains comes back when any scope of its space visits
//   its key again.
// - Deactivating a scope's block deactivates the blocks that the scope owns,
//   and destroying it destroys them (including the ones that it retains).

// `alia_substrate_key_scope` is one traversal of a key scope, from
// `alia_substrate_begin_key_scope` to `alia_substrate_end_key_scope`. It lives
// on the context's stack. (What the scope retains between passes is a field
// of its block, which callers never see.)
typedef struct alia_substrate_key_scope alia_substrate_key_scope;

// Begin a key scope that visits keys of `space`, or of a space of its own if
// `space` is `ALIA_INSTANCE_ID_NONE`. The scope is a field of the current
// block, at `site`, and it must use the same space on every pass. `policy`
// decides what happens to the blocks of keys that the scope stops visiting.
alia_substrate_key_scope*
alia_substrate_begin_key_scope(
    alia_kernel_context* ctx,
    alia_instance_id space,
    alia_substrate_retention_policy policy,
    alia_substrate_site site);

// End a key scope.
void
alia_substrate_end_key_scope(
    alia_kernel_context* ctx, alia_substrate_key_scope* scope);

// Begin the keyed block for `key` within `scope`. `slot` and `site` are as
// for `alia_substrate_begin_block`.
void
alia_substrate_begin_keyed_block(
    alia_kernel_context* ctx,
    alia_substrate_key_scope* scope,
    alia_id_view key,
    alia_substrate_block_type_slot* slot,
    alia_substrate_site site);

// End a keyed block.
void
alia_substrate_end_keyed_block(alia_kernel_context* ctx);

// Apply retention policies to the blocks that the most recent refresh stopped
// visiting: the blocks of the keys that it didn't visit (in the key scopes
// that it traversed), and the branches and cases that conditionals and
// switches stopped using since the last sweep. This does nothing if the
// refresh discovered something (and development builds report it), or if the
// refresh has already been swept.
void
alia_substrate_sweep_system(alia_substrate_system* system);

// Delete `key` from `space`. If the key's block is inactive (because its
// scope stopped visiting it and retained it), the block is destroyed now. If
// it's active, it's destroyed by the first sweep after a refresh that doesn't
// visit it, regardless of its scope's policy. (This is how a scope that
// retains all of its blocks lets go of one.) If the key was visited more than
// once in a pass, this applies to every block that it got.
void
alia_substrate_delete_key(
    alia_kernel_context* ctx, alia_instance_id space, alia_id_view key);

// CONDITIONALS
//
// A conditional holds content that's one of several branches, such as the
// branches of an if/else chain or the pages of a tab view (see
// "Conditionals" in `docs/design/substrate.md`). It takes at most one branch
// per pass, and its current branch is the one that the most recent refresh
// took. Its record is a field of the current block, which is the size of a
// mount point.
//
// - Each branch is identified by its index, and it has a site of its own
//   (and so a block type of its own).
// - A branch's block holds everything from the call that takes it to the end
//   of the conditional. So a branch has no end of its own.
// - When a refresh takes a different branch or none, the conditional's
//   retention policy decides what happens to the branch that it stopped
//   taking. A branch that's retained comes back when the conditional takes it
//   again.
// - The policy is applied by the next sweep (`alia_substrate_sweep_system`).
//   Until then, the old branch is set aside as it is, so a keyed block in it
//   can move elsewhere in the same refresh without being deactivated.
// - Other passes must follow the most recent refresh, taking the branch that
//   it took, or none if it took none. Development builds report passes that
//   don't.
// - Deactivating the conditional's block deactivates its current branch, and
//   destroying it destroys all of its branches.
// - A pass in which nothing changes never touches the block store, and its
//   conditionals have inline fast paths
//   (`alia_substrate_begin_conditional_inline` and
//   `alia_substrate_end_conditional_inline`), which follow the rules for
//   inline uses (see "INLINE USES" above).

// `alia_substrate_conditional` is one traversal of a conditional, from
// `alia_substrate_begin_conditional` to `alia_substrate_end_conditional`. The
// caller holds it (e.g., in a local variable), and only the substrate writes
// to it.
typedef struct alia_substrate_conditional
{
    // the conditional's record, which holds its current branch - Its address
    // identifies the conditional as an owner in the block store.
    alia_substrate_mount_point* mount;
    // the conditional's instance ID, which is the key space of its branches
    alia_instance_id id;
    // the conditional's retention policy (an
    // `alia_substrate_retention_policy`)
    uint8_t policy;
    // whether the traversal has taken a branch
    bool branch_taken;
} alia_substrate_conditional;

// the field type of a conditional's record
extern alia_substrate_field_type const alia_substrate_conditional_field_type;

// Begin a conditional whose branches are numbered, filling in `cond`. The
// conditional is a field of the current block, at `site`. `policy` applies
// to the branches that the conditional stops taking, and it should be the
// same on every pass.
void
alia_substrate_begin_conditional(
    alia_kernel_context* ctx,
    alia_substrate_conditional* cond,
    alia_substrate_retention_policy policy,
    alia_substrate_site site);

// End a conditional, ending the block of the branch that it took (if any).
// If a refresh didn't take a branch, the conditional's current branch (if it
// has one) is set aside, and its policy applies to it at the next sweep.
void
alia_substrate_end_conditional(
    alia_kernel_context* ctx, alia_substrate_conditional* cond);

// Begin a conditional, as `alia_substrate_begin_conditional` does, handling
// the common case inline.
static inline void
alia_substrate_begin_conditional_inline(
    alia_kernel_context* ctx,
    alia_substrate_conditional* cond,
    alia_substrate_retention_policy policy,
    alia_substrate_site site)
{
    alia_substrate_cursor* cursor = alia_ctx_substrate_cursor(ctx);
    if (alia_substrate_cursor_accepts(
            cursor, &alia_substrate_conditional_field_type, 0, false))
    {
        alia_substrate_mount_point* mount
            = (alia_substrate_mount_point*) alia_substrate_cursor_field(
                cursor);
        cond->id = alia_instance_id_at(cursor->id_base, cursor->field_index);
        ++cursor->field_index;
        // (This tests the conditional's lifetime bit as a constant, since the
        // type is only declared here, so its flags would have to be loaded.)
        if (cursor->bits & ALIA_SUBSTRATE_LIFETIME_BLOCK)
            mount->block = NULL;
        cond->mount = mount;
        cond->policy = (uint8_t) policy;
        cond->branch_taken = false;
    }
    else
    {
        alia_substrate_begin_conditional(ctx, cond, policy, site);
    }
}

// End a conditional, as `alia_substrate_end_conditional` does, handling the
// common case inline. (Beyond ending the block of a branch that it took,
// ending a conditional only does something when a pass took no branch and
// the conditional has one.)
static inline void
alia_substrate_end_conditional_inline(
    alia_kernel_context* ctx, alia_substrate_conditional* cond)
{
    if (cond->branch_taken)
        alia_substrate_end_block(ctx);
    else if (cond->mount->block)
        alia_substrate_end_conditional(ctx, cond);
}

// Take branch `index` of `cond`, beginning its block, which lasts until the
// conditional ends. `slot` and `site` are as for `alia_substrate_begin_block`.
// Each branch needs a slot of its own, and a slot must always be used with the
// same index. A conditional takes at most one branch per pass. Development
// builds report a second one, and they report slots that are used with
// different indices.
void
alia_substrate_take_branch(
    alia_kernel_context* ctx,
    alia_substrate_conditional* cond,
    uint16_t index,
    alia_substrate_block_type_slot* slot,
    alia_substrate_site site);

// SWITCHES
//
// A switch is the keyed form of a conditional (see "Switches" in
// `docs/design/substrate.md`). Its branches are cases, and each case is
// identified by a key of any kind (e.g., an integer, an enum value or a
// string), rather than by its site. Cases can share a site (e.g., a router
// that runs each page's code through one call), but each key must always use
// the same site. Otherwise, a switch follows the rules for conditionals
// above. The cases that it retains are in the block store, under the switch's
// own key space and their keys.
//
// - The switch gives the null key (`alia_id_null()`) no meaning of its
//   own. By convention, it's the default case's key (`ALIA_DEFAULT` uses it,
//   and tools label it `default`), since no case value can equal it. A switch
//   that doesn't enter any case has an empty mount point, whatever its key.
// - The switch's record holds the current case's block and its captured key.
//   A key with out-of-line data (e.g., a long string) owns an allocation for
//   it. A switch under discovery doesn't capture its key, since it's
//   discarded at the end of the pass.

// the record of a switch, which is a field of its block - Only the substrate
// touches it. (It's public for the inline functions below.)
typedef struct alia_substrate_switch_record
{
    // the current case's block
    alia_substrate_mount_point mount;
    // the current case's key
    alia_captured_id key;
} alia_substrate_switch_record;

// `alia_substrate_switch` is one traversal of a switch, from
// `alia_substrate_begin_switch` to `alia_substrate_end_switch`. The caller
// holds it (e.g., in a local variable), and only the substrate writes to it.
typedef struct alia_substrate_switch
{
    // the switch's record - Its address identifies the switch as an owner in
    // the block store.
    alia_substrate_switch_record* record;
    // the switch's instance ID, which is the key space of its cases
    alia_instance_id id;
    // the switch's retention policy (an `alia_substrate_retention_policy`)
    uint8_t policy;
    // whether the traversal has entered a case
    bool case_entered;
} alia_substrate_switch;

// the field type of a switch's record
extern alia_substrate_field_type const alia_substrate_switch_field_type;

// Begin a switch, filling in `sw`. The switch is a field of the current
// block, at `site`. `policy` applies to the cases that the switch stops
// entering, and it should be the same on every pass.
void
alia_substrate_begin_switch(
    alia_kernel_context* ctx,
    alia_substrate_switch* sw,
    alia_substrate_retention_policy policy,
    alia_substrate_site site);

// End a switch, ending the block of the case that it entered (if any). If a
// refresh didn't enter a case, the switch's current case (if it has one) is
// set aside, and its policy applies to it at the next sweep.
void
alia_substrate_end_switch(alia_kernel_context* ctx, alia_substrate_switch* sw);

// Begin a switch, as `alia_substrate_begin_switch` does, handling the common
// case inline.
static inline void
alia_substrate_begin_switch_inline(
    alia_kernel_context* ctx,
    alia_substrate_switch* sw,
    alia_substrate_retention_policy policy,
    alia_substrate_site site)
{
    alia_substrate_cursor* cursor = alia_ctx_substrate_cursor(ctx);
    if (alia_substrate_cursor_accepts(
            cursor, &alia_substrate_switch_field_type, 0, false))
    {
        alia_substrate_switch_record* record
            = (alia_substrate_switch_record*) alia_substrate_cursor_field(
                cursor);
        sw->id = alia_instance_id_at(cursor->id_base, cursor->field_index);
        ++cursor->field_index;
        // (See `alia_substrate_begin_conditional_inline`.)
        if (cursor->bits & ALIA_SUBSTRATE_LIFETIME_BLOCK)
        {
            record->mount.block = NULL;
            record->key = alia_captured_id_null();
        }
        sw->record = record;
        sw->policy = (uint8_t) policy;
        sw->case_entered = false;
    }
    else
    {
        alia_substrate_begin_switch(ctx, sw, policy, site);
    }
}

// End a switch, as `alia_substrate_end_switch` does, handling the common case
// inline.
static inline void
alia_substrate_end_switch_inline(
    alia_kernel_context* ctx, alia_substrate_switch* sw)
{
    if (sw->case_entered)
        alia_substrate_end_block(ctx);
    else if (sw->record->mount.block)
        alia_substrate_end_switch(ctx, sw);
}

// Enter the case of `sw` whose key is `key` (e.g., null for the default case),
// beginning its block, which lasts until the switch ends. `slot` and
// `site` are as for `alia_substrate_begin_block`. A switch enters at most one
// case per pass, and development builds report a second. (The C++
// `ALIA_SWITCH` never enters a second case. A case label that's reached by
// falling through from another doesn't enter its case.)
void
alia_substrate_enter_case(
    alia_kernel_context* ctx,
    alia_substrate_switch* sw,
    alia_id_view key,
    alia_substrate_block_type_slot* slot,
    alia_substrate_site site);

// WALKING
//
// Tools can read the structure of a substrate by walking its blocks (see
// "Walking the substrate" in `docs/design/inspection.md`). The walk starts at
// the root block, lists the fields of each block and follows the fields that
// hold child blocks (mount points, key scopes, conditionals and switches). It
// reaches inactive blocks too.
//
// The walk must happen between passes, on the thread that runs them. Every
// pointer that it returns is only valid until the next pass or substrate
// operation, so tools should copy what they need.

// a block, as the walk reports it
typedef struct alia_substrate_block_info
{
    // the block's type - This identifies the slot that the block was begun
    // with (and so its site, if the slot is static), so tools can use it to
    // group blocks.
    alia_substrate_block_type const* type;
    // where blocks of the type begin (empty outside of development builds)
    alia_substrate_site site;
    // instance IDs that the block owns - Field `i` has the ID at `i` in the
    // range. (The range can be longer than the field count, if the block's
    // type declared more fields than it recorded.)
    alia_instance_id_range ids;
    // size of the block in bytes, including its header
    uint32_t size;
    // number of fields in the block
    uint32_t field_count;
    // number of component markers in the block (0 outside of development
    // builds)
    uint32_t marker_count;
    // whether the block is active
    bool active;
    // whether the block held modified state when it was deactivated - This is
    // only meaningful for an inactive block.
    bool modified;
} alia_substrate_block_info;

// kinds of entries in a block's list of fields
typedef enum alia_substrate_field_kind
{
    // memory that the block holds
    ALIA_SUBSTRATE_FIELD_DATA,
    // a field that only holds its instance ID (which takes up no bytes in the
    // block)
    ALIA_SUBSTRATE_FIELD_INSTANCE_ID,
    // a mount point, which holds at most one child block
    ALIA_SUBSTRATE_FIELD_MOUNT_POINT,
    // a key scope, which holds the blocks of its keys
    ALIA_SUBSTRATE_FIELD_KEY_SCOPE,
    // a conditional, which holds its current branch and the branches that it
    // retains
    ALIA_SUBSTRATE_FIELD_CONDITIONAL,
    // a switch, which holds its current case and the cases that it retains
    ALIA_SUBSTRATE_FIELD_SWITCH
} alia_substrate_field_kind;

// a field of a block, as the walk reports it
typedef struct alia_substrate_field_info
{
    alia_substrate_field_kind kind;
    alia_substrate_field_type const* type;
    // where the field is used (empty outside of development builds)
    alia_substrate_site site;
    // offset of the field within the block
    uint32_t offset;
    // size of the field in bytes
    uint32_t size;
    // the field's value (which is what the type's describe function takes)
    void const* value;
    // the field's instance ID
    alia_instance_id id;
    // number of child blocks that the field holds - This is at most one for
    // a mount point, one per entry that a key scope owns (active or retained),
    // one per branch that a conditional holds (its current branch and the
    // ones that it retains), one per case that a switch holds (likewise) and
    // 0 for other fields.
    uint32_t child_count;
    // number of those children that the field retains (inactive, in the
    // block store) - Retained children are listed after the others. After an
    // incomplete refresh, this includes the branches and cases that are set
    // aside for the next sweep, which can still be active.
    uint32_t retained_count;
    // number of retained children that held modified state when they were
    // deactivated
    uint32_t modified_count;
    // size in bytes of the header that the block store holds for the field's
    // retained children, or 0 if it retains none - This, along with the size
    // of each child's entry, is what the field's children cost outside of
    // their blocks.
    uint32_t header_size;
    // key space of a key scope (which is the scope's own ID if it has a space
    // of its own), or `ALIA_INSTANCE_ID_NONE` for other fields
    alia_instance_id space;
} alia_substrate_field_info;

// kinds of component markers
typedef enum alia_substrate_marker_kind
{
    // where a component begins (see "COMPONENTS" above)
    ALIA_SUBSTRATE_MARKER_COMPONENT_BEGIN,
    // where the most recent component that began and hasn't ended ends
    ALIA_SUBSTRATE_MARKER_COMPONENT_END
} alia_substrate_marker_kind;

// a component marker of a block, as the walk reports it
typedef struct alia_substrate_marker_info
{
    alia_substrate_marker_kind kind;
    // index of the field that the marker comes before (or the block's field
    // count, if it comes after all of them) - Markers at the same place are
    // listed in the order that they were reached.
    uint32_t field_index;
    // where the component marked its beginning, with the component's name as
    // its label (empty for the end of a component)
    alia_substrate_site site;
    // module that the component belongs to (for a component's beginning), or
    // null for the application's components
    alia_module const* module;
} alia_substrate_marker_info;

// a child block of a field, as the walk reports it
typedef struct alia_substrate_child_info
{
    // the child block, or null if a key's entry has none
    alia_substrate_block const* block;
    // the child's key (null for the child of a mount point or the branch of a
    // conditional, whose site identifies it, and for a switch's default case)
    alia_id_view key;
    // whether the field retains the child in the block store (see
    // `retained_count` in `alia_substrate_field_info`)
    bool retained;
    // size in bytes of the block store entry that holds the child (including
    // its captured key), or 0 if it has none (as for the child of a mount
    // point or the current branch of a conditional or switch)
    uint32_t entry_size;
} alia_substrate_child_info;

// Get the root block of `system`, or null if it has none (e.g., because no
// pass has run yet).
alia_substrate_block const*
alia_substrate_root_block(alia_substrate_system const* system);

// Get information about `block`, which belongs to `system`.
void
alia_substrate_get_block_info(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    alia_substrate_block_info* info);

// Get information about the field at `index` in `block`. (Fields are listed
// in the order of the code that uses them.)
void
alia_substrate_get_field_info(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    uint32_t index,
    alia_substrate_field_info* info);

// Get information about the component marker at `index` in `block`.
// (Markers are listed in the order that they were reached.)
void
alia_substrate_get_marker_info(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    uint32_t index,
    alia_substrate_marker_info* info);

// Fill `children` with up to `capacity` of the child blocks held by the field
// at `field_index` in `block`, starting with child `first`, and return how
// many were written. A key scope lists its children in the order of the most
// recent refresh, followed by the entries that it didn't visit. A
// conditional lists its current branch, followed by the branches that it
// retains, in the order that it stopped taking them. A switch lists its
// current case, followed by the cases that it retains, in the order that it
// stopped entering them.
uint32_t
alia_substrate_list_children(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    uint32_t field_index,
    uint32_t first,
    alia_substrate_child_info* children,
    uint32_t capacity);

ALIA_EXTERN_C_END

#endif // ALIA_ABI_KERNEL_SUBSTRATE_H
