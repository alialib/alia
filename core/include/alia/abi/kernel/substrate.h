#ifndef ALIA_ABI_KERNEL_SUBSTRATE_H
#define ALIA_ABI_KERNEL_SUBSTRATE_H

#include <alia/abi/base/allocator.h>
#include <alia/abi/base/arena.h>
#include <alia/abi/kernel/context.h>
#include <alia/abi/kernel/ids.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/prelude.h>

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

enum alia_substrate_block_traversal_mode
{
    // normal mode
    ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL = 0,
    // initialization mode - This is set for the first pass over a freshly
    // allocated block.
    ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT = 1,
    // discovery mode - This is used to discover the shape of the graph.
    // Specifically, when traversing a block, this is used to measure the
    // memory layout and identity slot count of the block.
    ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY = 2,
};

// `alia_substrate_block_spec` is the memoized layout of a substrate block.
// It combines the opaque memory layout with the number of identity slots the
// block consumes from the instance ID pool.
typedef struct alia_substrate_block_spec
{
    // contiguous memory layout of the block payload
    alia_struct_spec memory;
    // number of instance IDs owned by this block
    uint32_t identity_count;
} alia_substrate_block_spec;

typedef struct alia_substrate_usage_result
{
    // pointer to the used memory
    void* ptr;
    enum alia_substrate_block_traversal_mode mode;
} alia_substrate_usage_result;

// 'Use' memory from the current substrate block.
//
// The `mode` field in the result indicates how the memory should be treated:
// - `NORMAL`: This is a normal usage. The pointer points to an existing node
//   that has been seen before.
// - `INIT`: This is a new usage. The pointer points to newly allocated memory
//   that should be initialized.
// - `DISCOVERY`: This is a discovery usage. The pointer points to newly
//   allocated memory that will be discarded once discovery is complete. You
//   only need to initialize the memory to the extent that the calling function
//   and/or the associated destructor require it.
//
alia_substrate_usage_result
alia_substrate_use_memory(
    alia_kernel_context* ctx, size_t size, size_t alignment);

// 'Use' a single instance ID (with no associated memory).
alia_instance_id
alia_substrate_use_id(alia_kernel_context* ctx);

// the level of cleanup that an object is asked to perform - Each level
// includes everything that the levels before it do.
typedef enum
{
    // Drop data that can be regenerated. The object stays live and keeps its
    // state. Nested blocks are cleared at the same level.
    ALIA_SUBSTRATE_CLEAR_CACHE,
    // Drop cached data and reset transient state, since the object's block
    // has left the UI. The block is kept for possible reactivation.
    ALIA_SUBSTRATE_DEACTIVATE,
    // Release everything. The object's memory is about to be freed.
    ALIA_SUBSTRATE_DESTROY
} alia_substrate_cleanup_mode;

// 'Use' an 'object' from the current substrate block.
//
// By using an object, you are both using memory to store that object and
// providing a cleanup function that will be called when the memory is freed.
//
// Note that currently, the cleanup function is called even when cleaning up
// after discovery. TODO: Maybe the caller can pass a null cleanup function to
// disable this.
//
alia_substrate_usage_result
alia_substrate_use_object(
    alia_kernel_context* ctx,
    size_t size,
    size_t alignment,
    void (*cleanup)(
        alia_substrate_system*, void*, alia_substrate_cleanup_mode mode));

// An anchor is a point of attachment for a substrate block. - Technically it's
// just a pointer to a block, but it tends to act as a slot where blocks
// (especially conditional blocks) can attach to the substrate.
typedef struct alia_substrate_anchor
{
    alia_substrate_block* block;
} alia_substrate_anchor;

// 'Use' an anchor from the current substrate block.
alia_substrate_anchor*
alia_substrate_use_anchor(alia_kernel_context* ctx);

// Reset an anchor, detaching any block that was attached to it.
void
alia_substrate_reset_anchor(
    alia_substrate_system* system, alia_substrate_anchor* anchor);

// Deactivate an anchor. If a block is attached to the anchor, any cached data
// will be cleared from it (and from the blocks nested within it), but the
// block itself will be retained for possible reactivation. Deactivating a
// block that's already inactive does nothing. The block becomes active again
// when it's next traversed. (See the deactivation log below.)
void
alia_substrate_deactivate_anchor(
    alia_substrate_system* system, alia_substrate_anchor* anchor);

// Clear the cached data in every active block of `system`. Objects get
// `ALIA_SUBSTRATE_CLEAR_CACHE`. Unlike deactivation, this doesn't change which
// blocks are active, it doesn't touch the deactivation log and it keeps
// transient state. (Inactive blocks are skipped, since deactivation already
// cleared them.) This can be called outside of any pass, e.g., to make caches
// release resources that are about to be destroyed.
void
alia_substrate_clear_caches(alia_substrate_system* system);

// DEACTIVATION LOG
//
// Whenever a block goes from active to inactive (or is destroyed while
// active), the substrate system records the block's range of instance IDs in
// its deactivation log. This lets consumers of content that's keyed by
// instance IDs (e.g., retained display trees) learn which content has gone
// away without searching for it.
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

// Determine if a block needs to be discovered.
// `spec` is the memoized block layout specification.
inline bool
alia_substrate_block_needs_discovery(alia_substrate_block_spec* spec)
{
    return spec->memory.align == 0;
}

// Begin the scope of a child substrate block.
// `spec` is the memoized block layout specification.
// If `alia_substrate_block_needs_discovery` returns true on the spec, the
// traversal will enter discovery mode for the block.
void
alia_substrate_begin_block(
    alia_kernel_context* ctx,
    alia_substrate_anchor* anchor,
    alia_substrate_block_spec* spec);

// End the scope of the current substrate block.
// Returns the layout specification of the block. - If the block was in
// discovery mode, this should be used to update the memoized spec value.
alia_substrate_block_spec
alia_substrate_end_block(alia_kernel_context* ctx);

// Get the structural path to `object` as an ID view.
//
// NOTES:
// - `object` must lie in the current substrate block).
// - This isn't intended to be used in discovery mode. It returns a null ID if
//   it detects discovery mode.
// - The returned ID view uses the context's scratch arena, so it should be
//   separately captured if it needs to persist.
alia_id_view
alia_substrate_path_for_object(alia_kernel_context* ctx, void* object);

// KEY TABLES AND SCOPES
//
// Key tables associate substrate blocks with explicit `alia_id_view` keys so
// keyed blocks can move within the evaluation order without losing state.
//
// A key table is a persistent object. Like most persistent objects, it can be
// retrieved from the substrate (similar to an anchor). Each traversal pass
// that uses keyed blocks should call `begin_key_scope` / `end_key_scope`
// around the keyed blocks.
//
// Garbage collection is explicit via `sweep_table_keys` / `sweep_system_keys`.
// By default, sweeping collects all blocks that haven't been seen in the
// most recent pass through the key table.
// This can be overridden by setting the `requires_explicit_delete` flag on the
// key table. When this flag is set, entries are only collected when they are
// explicitly marked for deletion (and are no longer in use).

typedef struct alia_substrate_key_table alia_substrate_key_table;
typedef struct alia_substrate_key_entry alia_substrate_key_entry;
typedef struct alia_substrate_key_scope alia_substrate_key_scope;

typedef enum alia_substrate_key_table_flags
{
    ALIA_SUBSTRATE_KEY_TABLE_NORMAL = 0,
    ALIA_SUBSTRATE_KEY_TABLE_REQUIRES_EXPLICIT_DELETE = 1,
} alia_substrate_key_table_flags;

enum
{
    ALIA_SUBSTRATE_KEY_EXPLICITLY_DELETED = 1u << 0,
};

// 'Use' a key table from the substrate.
alia_substrate_key_table*
alia_substrate_use_key_table(
    alia_kernel_context* ctx, alia_substrate_key_table_flags flags);

// Begin a key scope.
// This marks the beginning of the traversal through the keys in the table.
alia_substrate_key_scope*
alia_substrate_begin_key_scope(
    alia_kernel_context* ctx, alia_substrate_key_table* table);

// End a key scope.
void
alia_substrate_end_key_scope(
    alia_kernel_context* ctx, alia_substrate_key_scope* scope);

void
alia_substrate_begin_keyed_block(
    alia_kernel_context* ctx,
    alia_substrate_key_scope* scope,
    alia_id_view key,
    alia_substrate_block_spec* spec);

// End a keyed block and return the layout specification of the block. - If the
// block was in discovery mode, this should be used to update the memoized
// spec value.
alia_substrate_block_spec
alia_substrate_end_keyed_block(alia_kernel_context* ctx);

// Remove stale entries from a key table.
void
alia_substrate_sweep_table_keys(
    alia_kernel_context* ctx, alia_substrate_key_table* table);

// Remove stale entries from all key tables in the substrate system.
void
alia_substrate_sweep_system_keys(alia_substrate_system* system);

// Mark a key for deletion when it becomes stale.
// TODO: Add a scope-based version of this?
void
alia_substrate_delete_key(alia_substrate_key_table* table, alia_id_view key);

ALIA_EXTERN_C_END

#endif // ALIA_ABI_KERNEL_SUBSTRATE_H
