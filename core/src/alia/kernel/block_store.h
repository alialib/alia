#pragma once

#include <alia/abi/base/ids.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/substrate.h>

#include <stdint.h>

// The block store holds the entries of keyed blocks and the inactive blocks
// that scopes and conditionals retain, indexed by a key space and a key,
// along with a header for each owner that lists the blocks that it retains
// and counts the modified ones. (See "The block store and key spaces" in
// `docs/design/substrate.md`.) Conditionals only use it when something
// changes, so a pass in which nothing changes never touches it.
//
// The store also holds the blocks that conditionals have set aside, which are
// the ones that they've stopped using but whose fate waits for the next sweep.
// They're listed with the blocks that their owners retain.
//
// Owners are identified by the addresses of their records (e.g., a
// conditional's field). Blocks never move, and an owner's blocks are gone from
// the store before its record's memory is freed, so an address can't be reused
// while the store still refers to it. Key spaces are identified by the
// instance IDs of the fields that declare them.

struct alia_substrate_block;
struct alia_substrate_system;
struct alia_substrate_store_owner;
struct alia_substrate_key_scope_record;

// an entry of the store, which holds the block for one key in one key space
// - The entry and its key share one allocation, with the key's view after the
// entry, followed by the key's out-of-line data (if any). A keyed block's
// entry is in the store for as long as the block lives, and it's indexed while
// it's active too. A block that a conditional retains only has an entry
// while it's retained.
struct alia_substrate_store_entry
{
    // the entry's block - A keyed block is traversed through this mount point,
    // so it's empty until the block is created.
    alia_substrate_mount_point mount;
    // key space that the entry is under
    alia_instance_id space;
    // hash of the space, the key and the occurrence
    uint32_t hash;
    // whether the key was deleted while its block was active - The block is
    // then destroyed when its scope stops visiting it, regardless of the
    // scope's policy.
    uint32_t deleted : 1;
    // whether the block is set aside - Its owner stopped using it, and
    // `policy` hasn't been applied to it yet.
    uint32_t set_aside : 1;
    // retention policy (an `alia_substrate_retention_policy`) of the owner
    // that set the block aside - This is only meaningful if `set_aside` is
    // set.
    uint32_t policy : 2;
    // which occurrence of the key this is - This is 0 unless the key was
    // visited more than once in a pass (which development builds don't allow).
    uint32_t occurrence : 28;
    // key scope that owns the entry while it's active, or null
    alia_substrate_key_scope_record* scope;
    // owner that retains the entry or has set it aside, or null
    alia_substrate_store_owner* owner;
    // links within the scope's list or the owner's list
    alia_substrate_store_entry* prev;
    alia_substrate_store_entry* next;
    // serial number of the last pass that visited the entry - This catches
    // keys that are visited twice in one pass.
    uint64_t last_pass;
};

// The entry fills a cache line on 64-bit targets. (The fields are ordered
// and sized to keep it that way.)
static_assert(
    sizeof(void*) != 8 || sizeof(alia_substrate_store_entry) == 64,
    "substrate store entry size changed");

// the header of an owner (a scope or a conditional) that has blocks in the
// store
struct alia_substrate_store_owner
{
    // the owner's identity (the address of its record)
    void const* owner;
    // the owner's blocks, in the order that they were added - The ones that
    // are set aside come last.
    alia_substrate_store_entry* first;
    alia_substrate_store_entry* last;
    // number of blocks in the list
    uint32_t count;
    // number of those blocks that held modified state when they were
    // deactivated
    uint32_t modified_count;
};

// an open-addressed hash table of pointers, which grows to keep its load
// factor at or below one quarter - Slots that hold null are empty.
struct alia_substrate_store_table
{
    void** slots;
    // number of slots (zero or a power of two)
    uint32_t capacity;
    // number of slots in use
    uint32_t count;
};

// `alia_substrate_block_store` is the block store of a substrate system. Its
// memory comes from the system's allocator.
struct alia_substrate_block_store
{
    // entries, by space and key
    alia_substrate_store_table entries;
    // owner headers, by owner ID
    alia_substrate_store_table owners;
};

namespace alia {

// Release the store's memory. It must be empty, which it is once every
// owner has been destroyed.
void
block_store_destroy(alia_substrate_system* system);

// Find the entry for occurrence `occurrence` of `key` under `space`, or
// return null if there isn't one.
alia_substrate_store_entry*
block_store_find_entry(
    alia_substrate_system const* system,
    alia_instance_id space,
    alia_id_view key,
    uint32_t occurrence = 0);

// Add an entry for occurrence `occurrence` of `key` under `space` (where there
// must be none), and return it. It has no block, and it's in no scope's or
// owner's list.
alia_substrate_store_entry*
block_store_add_entry(
    alia_substrate_system* system,
    alia_instance_id space,
    alia_id_view key,
    uint32_t occurrence = 0);

// Take `entry` out of the store's index. It must already be out of every
// scope's and owner's list.
void
block_store_remove_entry(
    alia_substrate_system* system, alia_substrate_store_entry* entry);

// Release `entry`'s memory. It must already be out of the index. This
// doesn't touch its block.
void
block_store_free_entry(
    alia_substrate_system* system, alia_substrate_store_entry* entry);

// Get the key of `entry`.
alia_id_view
block_store_entry_key(alia_substrate_store_entry const* entry);

// Get the size in bytes of the allocation that holds `entry` (including its
// captured key).
uint32_t
block_store_entry_size(alia_substrate_store_entry const* entry);

// Retain `entry` (which is indexed but in no scope's or owner's list) for
// `owner`. Its block must already be inactive.
void
block_store_retain_entry(
    alia_substrate_system* system,
    void const* owner,
    alia_substrate_store_entry* entry);

// Take `entry` (which is retained) out of its owner's list, leaving it
// indexed.
void
block_store_detach_entry(
    alia_substrate_system* system, alia_substrate_store_entry* entry);

// Set `block` aside in the store for `owner`, under `space` and `key`, until
// `policy` is applied to it. Nothing else may be stored under them. The block
// is usually still active. Return its entry, which is the last one in the
// owner's list.
alia_substrate_store_entry*
block_store_set_aside(
    alia_substrate_system* system,
    void const* owner,
    alia_instance_id space,
    alia_id_view key,
    alia_substrate_retention_policy policy,
    alia_substrate_block* block);

// Retain the block of `entry`, which was set aside. It must be inactive by
// now.
void
block_store_retain_set_aside_entry(alia_substrate_store_entry* entry);

// Take the block stored under `space` and `key` out of the store, and return
// it, or return null if there isn't one. The block stays as it is (inactive,
// unless it was set aside). Whoever reclaims it owns it, whichever owner
// stored it.
alia_substrate_block*
block_store_reclaim(
    alia_substrate_system* system, alia_instance_id space, alia_id_view key);

// Destroy the blocks that `owner` has in the store (and its header).
void
block_store_destroy_owner(alia_substrate_system* system, void const* owner);

// Get the header of `owner`, or null if it has nothing in the store.
alia_substrate_store_owner const*
block_store_find_owner(alia_substrate_system const* system, void const* owner);

// Does `owner` retain any blocks that held modified state when they were
// deactivated?
bool
block_store_owner_is_modified(
    alia_substrate_system const* system, void const* owner);

} // namespace alia
