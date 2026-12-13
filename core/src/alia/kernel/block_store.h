#pragma once

#include <alia/abi/kernel/ids.h>
#include <alia/abi/kernel/instance_ids.h>

#include <stdint.h>

// The block store holds the inactive blocks that scopes and conditionals
// keep, indexed by a key space and a key, along with a header for each owner
// that lists its blocks and counts the modified ones. (See "The block store
// and key spaces" in `docs/design/substrate.md`.) It's only used when
// something changes, so a pass in which nothing changes never touches it.
//
// Owners are identified by the addresses of their records (e.g., a
// conditional's field). Blocks never move, and an owner's blocks are gone from
// the store before its record's memory is freed, so an address can't be reused
// while the store still refers to it. Key spaces are identified by the
// instance IDs of the fields that declare them.

struct alia_substrate_block;
struct alia_substrate_system;
struct alia_substrate_store_owner;

// a block in the store - The entry and its captured key share one
// allocation, with the key after the entry.
struct alia_substrate_store_entry
{
    // key space that the block is stored under
    alia_instance_id space;
    // hash of the space and the key
    uint32_t hash;
    // offset of the captured key from the start of the entry
    uint32_t key_offset;
    alia_substrate_block* block;
    // owner that kept the block
    alia_substrate_store_owner* owner;
    // links within the owner's list of blocks
    alia_substrate_store_entry* prev;
    alia_substrate_store_entry* next;
};

// the header of an owner (a scope or a conditional) that keeps blocks in the
// store
struct alia_substrate_store_owner
{
    // the owner's identity (the address of its record)
    void const* owner;
    // the owner's blocks, in the order that they were kept
    alia_substrate_store_entry* first;
    alia_substrate_store_entry* last;
    // number of blocks that the owner keeps
    uint32_t count;
    // number of those blocks that held modified state when they were
    // deactivated
    uint32_t modified_count;
};

// an open-addressed hash table of pointers, which grows to keep its load
// factor at or below one half - Slots that hold null are empty.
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

// Keep `block` (which must be inactive) in the store for `owner`, under
// `space` and `key`. Nothing else may be stored under them.
void
block_store_keep(
    alia_substrate_system* system,
    void const* owner,
    alia_instance_id space,
    alia_id_view key,
    alia_substrate_block* block);

// Take the block stored under `space` and `key` out of the store, and return
// it, or return null if there isn't one. The block stays inactive. Whoever
// reclaims it owns it, whichever owner kept it.
alia_substrate_block*
block_store_reclaim(
    alia_substrate_system* system, alia_instance_id space, alia_id_view key);

// Destroy the blocks that `owner` keeps in the store (and its header).
void
block_store_destroy_owner(alia_substrate_system* system, void const* owner);

// Get the header of `owner`, or null if it keeps nothing in the store.
alia_substrate_store_owner const*
block_store_find_owner(alia_substrate_system const* system, void const* owner);

// Does `owner` keep any blocks that held modified state when they were
// deactivated?
bool
block_store_owner_is_modified(
    alia_substrate_system const* system, void const* owner);

} // namespace alia
