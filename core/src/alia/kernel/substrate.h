#pragma once

#include <alia/abi/base/arena.h>
#include <alia/abi/base/ids.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/prelude.h>
#include <alia/kernel/block_store.h>

#include <atomic>

#include <stddef.h>
#include <stdint.h>

struct alia_substrate_system;
struct alia_substrate_key_scope_record;

// a component marker of a block type, as recorded in development builds
struct alia_substrate_marker
{
    // number of fields that come before the marker
    uint32_t field_index;
    // whether the marker begins a component (rather than ending one)
    bool begin;
    // where the component marked its beginning, with the component's name as
    // its label (empty for the end of a component)
    alia_substrate_site site;
    // module that the component belongs to (null for the application's)
    alia_module const* module;
};

// `alia_substrate_block_type` describes every block that's begun with one
// slot. (See "Block types" in `docs/design/substrate.md`.) A block type is
// immutable once it's published, except that the fields of a type that was
// created with only its layout (e.g., a precompiled one) are recorded by the
// first traversal that finishes a block of it. A static type is never freed. A
// dynamic one is freed once its slot and all of its blocks are gone.
struct alia_substrate_block_type
{
    // Creating blocks is sensitive to the size of their types, so what's
    // empty outside of development builds is only kept in them.

    // size and alignment of a block of this type, including its header
    uint32_t size;
    uint32_t align;
    // number of instance IDs owned by each block of this type - Each field
    // has one, so this is the number of fields, except in a type that was
    // created with only its layout. That declares the most fields that it can
    // record (which might be more than it records).
    uint32_t id_count;
    // number of fields in a block of this type
    uint32_t field_count;
    // all fields, in order - This is null until the fields are recorded. The
    // list ends with an extra entry whose type is null, so that a use past
    // the last field fails the same check as a use of the wrong type.
    alia_substrate_field* fields;
    // indices (within `fields`) of the fields that need cleaning up, in
    // order - Cleanup runs them in reverse. This also lists the fields whose
    // types have no cleanup function but that a cache clear or a deactivation
    // resets, or that a deactivation checks for modified state.
    uint32_t* cleanups;
    uint32_t cleanup_count;
    // whether the fields have been recorded - A type that was created with
    // only its layout has no fields until a block of it is initialized.
    bool fields_recorded;
    // whether this is a standalone type (owned by the caller rather than the
    // table)
    bool standalone;
    // whether this is a dynamic type
    bool dynamic;
    // size of the allocation that holds this type (and its arrays)
    uint32_t allocation_size;
    // number of references to this type, if it's dynamic - Its slot holds one
    // (until the slot is destroyed), and so does each of its blocks.
    uint32_t reference_count;

#if ALIA_DEVELOPMENT
    // where each field is used, in the same order as `fields`
    alia_substrate_site* field_sites;
    // component markers, in the order that they're reached
    uint32_t marker_count;
    alia_substrate_marker* markers;
    // where blocks of this type begin
    alia_substrate_site site;
    // index of the conditional branch that blocks of this type are, or
    // `UINT32_MAX` if no conditional has taken one - It's set by the first
    // conditional that takes a block of the type, which might be on any
    // thread. A conditional tells its branches apart by their types, so this
    // catches two branches that share a slot.
    std::atomic<uint32_t> branch_index;
#endif
};

#if !ALIA_DEVELOPMENT
static_assert(
    sizeof(void*) != 8 || sizeof(alia_substrate_block_type) == 48,
    "substrate block type size changed");
#endif

// Block type indices with this bit set refer to inactive blocks (see the
// `type_bits` field of `alia_substrate_block`).
#define ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT 0x80000000u

// This bit is set in the `type_bits` of an inactive block that held modified
// state when it was deactivated.
#define ALIA_SUBSTRATE_BLOCK_MODIFIED_BIT 0x40000000u

// This bit is set in the `type_bits` of a block whose caches were cleared
// since its last traversal. (It stays set if the block is then deactivated, so
// its reactivation reports both.)
#define ALIA_SUBSTRATE_BLOCK_CACHE_CLEARED_BIT 0x20000000u

// the bits of `type_bits` that hold the block's type index
#define ALIA_SUBSTRATE_BLOCK_TYPE_INDEX_MASK 0x1fffffffu

// This block type index means that the block is standalone, so a pointer to
// its type is stored just before the block's header.
#define ALIA_SUBSTRATE_STANDALONE_TYPE_INDEX 0x1fffffffu

// the type index that's left in a dynamic slot that was destroyed, so that
// beginning a block with it is caught - No type has this index.
#define ALIA_SUBSTRATE_DESTROYED_SLOT_INDEX 0x1ffffffeu

// An `alia_substrate_block` represents the basic block of the substrate
// system. During a single traversal of the substrate system:
// 1. Either all fields in the block are used or all fields are bypassed.
// 2. If used, they are always used in the same order.
//
// The block is a contiguous region of memory allocated from the substrate's
// allocator. It stores the block's header and then its fields. Everything
// else about the block (its size, its instance ID count and the fields that
// need cleaning up) comes from its type.
struct alia_substrate_block
{
    // first instance ID owned by this block - Field `i` of the block has ID
    // `alia_instance_id_at(id_base, i)`. The IDs are allocated when the block
    // is created (from the type's ID count, so a type without any leaves this
    // as `ALIA_INSTANCE_ID_NONE`). A block that's being discovered gets IDs
    // from the traversal's discovery range instead.
    alia_instance_id id_base;
    // the index of the block's type, with `ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT`
    // set if the block has been deactivated since it was last traversed,
    // `ALIA_SUBSTRATE_BLOCK_MODIFIED_BIT` set if it held modified state then,
    // and `ALIA_SUBSTRATE_BLOCK_CACHE_CLEARED_BIT` set if its caches have been
    // cleared since it was last traversed - The inactive and cache-cleared
    // bits record which of the block's fields have been reset, so they aren't
    // cleaned up again, and they become the lifetime and lifecycle bits of the
    // block's next traversal. The modified bit lets repeated deactivations
    // report the block's state without walking it again. Blocks that are
    // being discovered have an index of 0.
    uint32_t type_bits;
    // sequence number of the block's most recent entry in the deactivation
    // log - This is used to retract the entry if the block is reactivated
    // before the entry is trimmed. It's only meaningful while the block is
    // inactive.
    uint32_t log_entry;
};

static_assert(
    sizeof(alia_substrate_block) == 16, "substrate block header size changed");

// `alia_substrate_key_scope_record` is the retained record of a key scope.
// It's a field of the block where the scope opens, and it owns the active
// entries that it visited most recently. (The entries are in the block store,
// which indexes them by the scope's key space and their keys. The entries
// that the scope keeps are in the store's list for the record's address.)
struct alia_substrate_key_scope_record
{
    // the scope's key space
    alia_instance_id space;
    // entries that the scope owns, in last-visited order - The entries that
    // the most recent refresh visited come first, in the order it visited
    // them, followed by the ones that it didn't visit (until the sweep after
    // that refresh).
    alia_substrate_store_entry* first;
    alia_substrate_store_entry* last;
    // number of entries in the list
    uint32_t count;
    // index of the scope in the system's sweep list, or `UINT32_MAX` if it
    // isn't there - This is only meaningful if `sweep_pass` is the system's.
    uint32_t sweep_index;
    // serial number of the refresh whose sweep list the scope is in
    uint64_t sweep_pass;
    // what the scope does with the blocks of keys that it stops visiting
    alia_substrate_retention_policy policy;
    // whether the scope is under discovery - Its entries are then in scratch
    // memory rather than the block store, and nothing indexes them.
    bool transient;
};

// `alia_substrate_key_scope` is one traversal of a key scope. It's on the
// context's stack from `alia_substrate_begin_key_scope` to
// `alia_substrate_end_key_scope`.
struct alia_substrate_key_scope
{
    // retained record of the scope
    alia_substrate_key_scope_record* record;
    // entry most recently visited in the traversal, or null if there isn't
    // one yet - Prediction expects the entry after it.
    alia_substrate_store_entry* cursor;
};

// the state of the system's sweep list, which depends on the most recent
// traversal
enum alia_substrate_sweep_state : uint8_t
{
    // nothing to sweep - The traversal wasn't a refresh, or its list was
    // already swept.
    ALIA_SUBSTRATE_SWEEP_NONE,
    // a refresh that's in progress, which is filling the list
    ALIA_SUBSTRATE_SWEEP_COLLECTING,
    // a complete refresh, whose list can be swept
    ALIA_SUBSTRATE_SWEEP_READY,
    // a refresh that discovered something, whose list can't be swept
    ALIA_SUBSTRATE_SWEEP_INCOMPLETE
};

// a key scope that a refresh traversed without visiting all of its entries,
// which the sweep after the refresh will look at
struct alia_substrate_sweep_item
{
    // the scope's record, or null if the scope was destroyed before the sweep
    alia_substrate_key_scope_record* scope;
    // the last entry that the refresh visited, or null if it visited none -
    // The entries after it weren't visited.
    alia_substrate_store_entry* last_visited;
};

// the key scopes that the most recent refresh traversed without visiting all
// of their entries, in the order that they ended (see "Keyed blocks" in
// `docs/design/substrate.md`) - Storage comes from the system's allocator.
struct alia_substrate_sweep_list
{
    alia_substrate_sweep_item* items;
    uint32_t count;
    uint32_t capacity;
    // serial number of the traversal that the list is for
    uint64_t pass;
    // what the list holds
    alia_substrate_sweep_state state;
};

// the conditionals and switches that have set blocks aside since the last
// sweep (see "Conditionals" in `docs/design/substrate.md`) - Unlike the sweep
// list, this carries over from one pass to the next, since a refresh that
// follows an incomplete one doesn't see that its conditionals changed. Storage
// comes from the system's allocator.
struct alia_substrate_set_aside_list
{
    // the owners' identities (the addresses of their records) - An owner can
    // be listed more than once, and it can be gone by the time of the sweep
    // (or its address can belong to something else), so these are only used to
    // look for set-aside blocks in the block store.
    void const** owners;
    uint32_t count;
    uint32_t capacity;
};

// `alia_substrate_deactivation_log` records the ID ranges of the blocks that
// have been deactivated. (See the deactivation log in
// `alia/abi/kernel/substrate.h`.)
struct alia_substrate_deactivation_log
{
    // fixed-size buffer of entries - Storage comes from the system's
    // allocator.
    alia_instance_id_range* entries;
    // number of entries in the log
    uint32_t count;
    // number of entries that `entries` has room for
    uint32_t capacity;
    // sequence number of `entries[0]` - Entry `i` has sequence number
    // `base + i`.
    uint32_t base;
};

struct alia_substrate_system
{
    alia_general_allocator allocator;
    // the root block, which is standalone, and its type
    alia_substrate_mount_point root_mount;
    alia_substrate_block_type* root_type;
    // instance ID pool used by this system - This is owned by the kernel.
    alia_instance_id_pool* instance_ids;
    alia_substrate_deactivation_log deactivation_log;
    // key scopes to sweep after the most recent refresh
    alia_substrate_sweep_list sweep_list;
    // conditionals and switches whose set-aside blocks are waiting for the
    // next sweep
    alia_substrate_set_aside_list set_aside_list;
    // the entries of keyed blocks and the blocks that scopes and conditionals
    // keep or set aside
    alia_substrate_block_store block_store;
    // serial number of the most recent traversal - Each traversal takes the
    // next one. It's 64 bits so that it never wraps, since stamps that hold
    // it can sit untouched for any number of passes (e.g., in kept entries).
    uint64_t pass_serial;
    // whether a traversal is in progress - Development builds check this
    // before walking the system.
    bool traversing;
};

// a field recorded while a block is traversed for discovery (or while the
// fields of a type that only has its layout are recorded) - These live in
// the traversal's scratch memory.
struct alia_substrate_field_record
{
    alia_substrate_field field;
    alia_substrate_site site;
    // the field's memory in discovery, or null otherwise - In discovery,
    // fields aren't contiguous, so this is needed to clean them up.
    void* ptr;
    // previous record in the block
    alia_substrate_field_record* prev;
};

// a component marker recorded while a block is traversed for discovery (or
// while the fields of a type that only has its layout are recorded) - These
// live in the traversal's scratch memory.
struct alia_substrate_marker_record
{
    alia_substrate_marker marker;
    // previous record in the block
    alia_substrate_marker_record* prev;
};

// `alia_substrate_type_recorder` records the fields of a block as it's
// traversed. It lives in the traversal's scratch memory.
struct alia_substrate_type_recorder
{
    // the most recently recorded field
    alia_substrate_field_record* last;
    uint32_t field_count;
    uint32_t cleanup_count;
    // the most recently recorded component marker (in development builds)
    alia_substrate_marker_record* last_marker;
    uint32_t marker_count;
    // layout measured so far - When the fields of a type that only has its
    // layout are recorded, this places them within the type's size.
    size_t size;
    size_t align;
    // where a discovered block's type is published when the block ends -
    // Exactly one of these is set for a block that's being discovered. For a
    // type that only has its layout, both are null.
    alia_substrate_block_type_slot* slot;
    alia_substrate_block_type** standalone_type;
    // next recorder in the traversal's list of discovered blocks, whose
    // cleanup is deferred to the end of the pass
    alia_substrate_type_recorder* next_discovered;
};

// what holds a block, which the paths to its objects depend on (see
// `alia_substrate_path_for_object`) - It's a property of the traversal rather
// than of the block's type, since blocks of one type can be held by different
// things.
enum class alia_substrate_block_holder : uint8_t
{
    // a mount point field (or the root mount point)
    mount_point,
    // a conditional, as one of its branches
    branch,
    // a switch, as one of its cases
    switch_case,
    // a key scope, as a keyed block
    key_scope
};

// `alia_substrate_block_traversal_state` is the state of the traversal of
// one block. The current block's state lives in the traversal, and beginning
// a block pushes a copy of its parent's onto the context's stack, so this is
// kept small.
struct alia_substrate_block_traversal_state
{
    // the part that every use reads - This comes first, since the current
    // block's state is at the start of the traversal, and inline uses find
    // the cursor there (see `alia_ctx_substrate_cursor`).
    alia_substrate_cursor cursor;

    // the block's type - This is null in discovery mode.
    alia_substrate_block_type* type;

    // recorder for the block's fields - This is used in discovery mode and
    // when recording the fields of a type that only has its layout.
    // Otherwise, it's null.
    alia_substrate_type_recorder* recorder;

    // the mount point that holds the block
    alia_substrate_mount_point* mount;

    // the parent block's state, as it was when this block began - This is
    // used for reconstructing the full path to nodes in this block. The
    // block's position in its parent is the parent's `field_index`, which is
    // the number of fields that the parent had used.
    alia_substrate_block_traversal_state* parent;

#if ALIA_DEVELOPMENT
    // where the block begins - Sites are empty outside of development
    // builds, so this is only kept in them.
    alia_substrate_site site;

    // number of components that began in this block and haven't ended
    uint32_t component_depth;

    // index of the next component marker within this block
    uint32_t marker_index;
#endif
};

#if !ALIA_DEVELOPMENT
static_assert(
    sizeof(void*) != 8 || sizeof(alia_substrate_block_traversal_state) == 64,
    "substrate block traversal state size changed");
#endif

// `alia_substrate_traversal` is the state associated with a single traversal
// of an `alia_substrate_system`.
struct alia_substrate_traversal
{
    // the current block's state - This comes first, since it starts with the
    // cursor that inline uses read.
    alia_substrate_block_traversal_state block;
    alia_bump_allocator scratch;
    alia_substrate_system* system;
    // serial number of this traversal (from the system's `pass_serial`)
    uint64_t pass;
    // blocks that were discovered in this pass, whose fields are cleaned up
    // at the end of the pass (see `substrate_traversal_finish`)
    alia_substrate_type_recorder* discovered;
    // first instance ID of the next block that's discovered - These come
    // from a range that the instance ID pool never reaches, so they can't
    // alias real IDs. Each discovered block takes enough of it for any number
    // of fields.
    uint64_t next_discovery_id;
};

// Inline uses find the cursor at the start of the traversal, by converting a
// pointer to the traversal.
static_assert(offsetof(alia_substrate_traversal, block) == 0);
static_assert(offsetof(alia_substrate_block_traversal_state, cursor) == 0);

namespace alia {

void
substrate_system_init(
    alia_substrate_system& system,
    alia_general_allocator allocator,
    alia_instance_id_pool* instance_ids);

void
substrate_system_destroy(alia_substrate_system& system);

// Reset the system, destroying the root block (and its type) if it exists.
// This is mainly intended for test/harness usage.
void
substrate_system_reset(alia_substrate_system& system);

// Begin a traversal of `system`, using `scratch` for anything that the pass
// discovers. `refresh` says whether the pass is a refresh, which must match
// the context that the traversal runs under.
void
substrate_traversal_init(
    alia_substrate_traversal& traversal,
    alia_substrate_system& system,
    alia_bump_allocator* scratch,
    bool refresh);

// Finish a traversal. This cleans up the fields of the blocks that were
// discovered during it, so it must be called at the end of every pass
// (before the traversal's scratch memory is released).
void
substrate_traversal_finish(alia_substrate_traversal& traversal);

void
substrate_reset_mount_point(
    alia_substrate_system* system, alia_substrate_mount_point* mount);

// Destroy `block`, which no mount point holds.
void
substrate_destroy_block(
    alia_substrate_system* system, alia_substrate_block* block);

// Create a block type that has only its layout (as a precompiled one would),
// and return its index. Its fields are recorded by the first traversal that
// initializes a block of it, and they have to fit within `size` bytes and
// `max_fields` fields. (Each block of the type owns `max_fields` instance
// IDs.)
uint32_t
substrate_create_block_type(size_t size, size_t align, uint32_t max_fields);

// Get the block type with the given index (which must be valid).
alia_substrate_block_type const*
substrate_block_type(uint32_t index);

// Get the type of `block`.
alia_substrate_block_type const*
substrate_block_type_of(alia_substrate_block const* block);

} // namespace alia
