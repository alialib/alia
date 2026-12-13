#pragma once

#include <alia/abi/base/arena.h>
#include <alia/abi/kernel/ids.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/prelude.h>
#include <alia/kernel/block_store.h>

#include <atomic>

#include <stddef.h>
#include <stdint.h>

struct alia_substrate_system;
struct alia_substrate_key_map;
struct alia_substrate_key_table;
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
    // library that the component belongs to, or null
    char const* module;
};

// `alia_substrate_block_type` describes every block at one site. (See
// "Block types" in `docs/design/substrate.md`.) A block type is immutable once
// it's published, except that the fields of a type that was created with only
// its layout (e.g., a precompiled one) are recorded by the first traversal
// that finishes a block of it.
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
    // order - Cleanup runs them in reverse. This also lists the `STATE` and
    // `TRANSIENT` fields whose types have no cleanup function, since
    // deactivation checks the first for modified state and resets the second.
    uint32_t* cleanups;
    uint32_t cleanup_count;
    // whether the fields have been recorded - A type that was created with
    // only its layout has no fields until a block of it is initialized.
    bool fields_recorded;
    // whether this is a standalone type (owned by the caller rather than the
    // table)
    bool standalone;
    // size of the allocation that holds this type (and its arrays)
    uint32_t allocation_size;

#if ALIA_DEVELOPMENT
    // where each field is used, in the same order as `fields`
    alia_substrate_site* field_sites;
    // component markers, in the order that they're reached
    uint32_t marker_count;
    alia_substrate_marker* markers;
    // where blocks of this type begin
    alia_substrate_site site;
    // index of the switch case that blocks of this type are, or `UINT32_MAX`
    // if no switch has begun one - A switch tells its cases apart by their
    // types, so this checks that each index has a site of its own. It's set
    // by the first switch that begins a block of the type, which might be on
    // any thread.
    std::atomic<uint32_t> case_index;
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

// the bits of `type_bits` that hold the block's type index
#define ALIA_SUBSTRATE_BLOCK_TYPE_INDEX_MASK 0x3fffffffu

// This block type index means that the block is standalone, so a pointer to
// its type is stored just before the block's header.
#define ALIA_SUBSTRATE_STANDALONE_TYPE_INDEX 0x3fffffffu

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
    // set if the block has been deactivated since it was last traversed, and
    // `ALIA_SUBSTRATE_BLOCK_MODIFIED_BIT` set if it held modified state then -
    // The inactive bit keeps repeated deactivations from clearing the block's
    // caches (and logging its IDs) again, and the modified bit lets them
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

// an entry of a key table, which holds the block for one key (see "Keyed
// blocks" in `docs/design/substrate.md`)
struct alia_substrate_key_entry
{
    alia_substrate_anchor anchor;
    alia_captured_id key;
    void* key_storage;
    // scope that owns the entry (the one that last visited it on a refresh
    // pass), or null while the entry is being destroyed
    alia_substrate_key_scope_record* scope;
    // links within the owning scope's list of entries
    alia_substrate_key_entry* prev;
    alia_substrate_key_entry* next;
    // refresh counter value of the last pass that visited the entry
    uint32_t last_seen;
    // serial number of the last pass that visited the entry - This catches
    // keys that are visited twice in one pass.
    uint32_t last_pass;
    uint8_t flags;
};

// `alia_substrate_key_table` owns the keys of keyed blocks. It maps them to
// their entries. The entries' lifetimes are up to the scopes that own them.
struct alia_substrate_key_table
{
    bool requires_explicit_delete;
    alia_substrate_key_map* map;
    alia_substrate_system* system;
    alia_substrate_key_table* registry_next;
};

// `alia_substrate_key_scope_record` is the retained record of a key scope.
// It's a field of the block where the scope opens, and it owns the entries
// that it visited most recently.
struct alia_substrate_key_scope_record
{
    alia_substrate_key_table* table;
    // entries that the scope owns, in last-visited order - The entries that
    // the most recent refresh visited come first, in the order it visited
    // them, followed by the ones that it didn't visit.
    alia_substrate_key_entry* first;
    alia_substrate_key_entry* last;
    // number of entries in the list
    uint32_t count;
    // refresh counter value of the last pass that traversed the scope - An
    // entry that the scope owns is stale if it wasn't seen then.
    uint32_t last_seen;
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
    alia_substrate_key_entry* cursor;
    // whether the scope is under discovery - Such a scope is destroyed when
    // the pass finishes, so it doesn't take entries from other scopes.
    bool under_discovery;
};

// `alia_substrate_switch` is one traversal of a switch. It's on the
// context's stack from `alia_substrate_begin_switch` to
// `alia_substrate_end_switch`.
struct alia_substrate_switch
{
    // the switch's record, which holds its current case - Its address
    // identifies the switch as an owner in the block store.
    alia_substrate_anchor* anchor;
    // the switch's instance ID, which is the key space of its cases
    alia_instance_id id;
    alia_substrate_retention_policy policy;
    // whether the traversal has begun a case
    bool case_begun;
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
    alia_substrate_anchor root_anchor;
    alia_substrate_block_type* root_type;
    // instance ID pool used by this system - This is owned by the kernel.
    alia_instance_id_pool* instance_ids;
    alia_substrate_key_table* key_table_registry;
    alia_substrate_deactivation_log deactivation_log;
    // inactive blocks that scopes and switches keep
    alia_substrate_block_store block_store;
    // serial number of the most recent traversal - Each traversal takes the
    // next one.
    uint32_t pass_serial;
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

    // the anchor that holds the block
    alia_substrate_anchor* anchor;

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
    uint32_t current_refresh;
    // serial number of this traversal (from the system's `pass_serial`)
    uint32_t pass;
    // whether this is a refresh pass, which can change which scope owns a
    // keyed block and the order of a scope's entries - This is false on
    // partial passes.
    bool allow_prediction_updates;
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

void
substrate_traversal_init(
    alia_substrate_traversal& traversal,
    alia_substrate_system& system,
    alia_bump_allocator* scratch,
    uint32_t current_refresh,
    bool allow_prediction_updates);

// Finish a traversal. This cleans up the fields of the blocks that were
// discovered during it, so it must be called at the end of every pass
// (before the traversal's scratch memory is released).
void
substrate_traversal_finish(alia_substrate_traversal& traversal);

void
substrate_reset_anchor(
    alia_substrate_system* system, alia_substrate_anchor* anchor);

// Destroy `block`, which no anchor holds.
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
