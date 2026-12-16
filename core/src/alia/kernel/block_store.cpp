#include <alia/kernel/block_store.h>

#include <alia/abi/base/memory.h>
#include <alia/abi/panic.h>
#include <alia/impl/base/prelude.hpp>
#include <alia/kernel/substrate.h>

#include <algorithm>
#include <utility>

namespace {

// Mix the bits of `x` into a 32-bit hash. (This is the finalizer of
// MurmurHash3's 64-bit hash.)
uint32_t
mix(uint64_t x)
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ull;
    x ^= x >> 33;
    return static_cast<uint32_t>(x);
}

uint32_t
address_hash(void const* address)
{
    return mix(reinterpret_cast<uintptr_t>(address));
}

uint32_t
entry_hash(alia_instance_id space, alia_id_view key, uint32_t occurrence = 0)
{
    // The occurrence is almost always 0, which leaves the hash as it is.
    return mix(space.value * 0x9e3779b97f4a7c15ull ^ alia_id_hash(key))
         + occurrence * 0x9e3779b9u;
}

// Round `offset` up to a multiple of `align` (a power of two).
constexpr size_t
round_up(size_t offset, size_t align)
{
    return (offset + align - 1) & ~(align - 1);
}

// The key's view follows the entry, and the storage for its out-of-line data
// (if any) follows that.
constexpr size_t entry_key_offset
    = round_up(sizeof(alia_substrate_store_entry), alignof(alia_id_view));
constexpr size_t entry_storage_offset
    = round_up(entry_key_offset + sizeof(alia_id_view), ALIA_ID_STORAGE_ALIGN);
constexpr size_t entry_align = (std::max) (alignof(alia_substrate_store_entry),
                                           size_t(ALIA_ID_STORAGE_ALIGN));

alia_id_view const*
entry_key(alia_substrate_store_entry const* entry)
{
    return reinterpret_cast<alia_id_view const*>(
        reinterpret_cast<char const*>(entry) + entry_key_offset);
}

// Get the size of the allocation that holds an entry whose key's
// out-of-line data takes `storage_size` bytes.
size_t
entry_size(size_t storage_size)
{
    return entry_storage_offset + storage_size;
}

uint32_t
hash_of(alia_substrate_store_entry const* entry)
{
    return entry->hash;
}

uint32_t
hash_of(alia_substrate_store_owner const* owner)
{
    return address_hash(owner->owner);
}

// HASH TABLES

// Find the slot that holds the element of `table` that has `hash` and
// satisfies `match`, or the empty slot where such an element would go. The
// table must have an empty slot, since that's what ends the search when
// nothing matches. (Keeping it at most a quarter full guarantees one.)
template<class T, class Match>
uint32_t
probe(alia_substrate_store_table const& table, uint32_t hash, Match&& match)
{
    uint32_t const mask = table.capacity - 1;
    for (uint32_t i = hash & mask;; i = (i + 1) & mask)
    {
        void* slot = table.slots[i];
        if (!slot || match(static_cast<T*>(slot)))
            return i;
    }
}

// Find the element of `table` that has `hash` and satisfies `match`, or
// return null.
template<class T, class Match>
T*
find(alia_substrate_store_table const& table, uint32_t hash, Match&& match)
{
    if (table.capacity == 0)
        return nullptr;
    return static_cast<T*>(
        table.slots[probe<T>(table, hash, std::forward<Match>(match))]);
}

void
free_slots(
    alia_general_allocator const& allocator, alia_substrate_store_table& table)
{
    if (table.slots)
    {
        allocator.free(
            allocator.user_data,
            table.slots,
            sizeof(void*) * table.capacity,
            alignof(void*));
    }
    table.slots = nullptr;
    table.capacity = 0;
}

// Add `element` (which isn't in `table`) to `table`, growing it if needed.
template<class T>
void
insert(
    alia_general_allocator const& allocator,
    alia_substrate_store_table& table,
    T* element)
{
    // The table grows once it's a quarter full. Linear probing makes long runs
    // at higher loads, and in the substrate benchmarks, growing at half full
    // made key changes and branch changes about 6% slower. A table is at its
    // fullest at the end of a pass, when it holds the keys that were added
    // as well as the ones that the sweep will remove.
    if ((table.count + 1) * 4 > table.capacity)
    {
        uint32_t const capacity
            = table.capacity == 0 ? 16u : table.capacity * 2;
        auto** slots = static_cast<void**>(allocator.alloc(
            allocator.user_data, sizeof(void*) * capacity, alignof(void*)));
        ALIA_ASSERT(slots);
        for (uint32_t i = 0; i != capacity; ++i)
            slots[i] = nullptr;
        alia_substrate_store_table grown{
            .slots = slots, .capacity = capacity, .count = table.count};
        for (uint32_t i = 0; i != table.capacity; ++i)
        {
            if (void* slot = table.slots[i])
            {
                T* existing = static_cast<T*>(slot);
                grown.slots[probe<T>(grown, hash_of(existing), [](T*) {
                    return false;
                })] = existing;
            }
        }
        free_slots(allocator, table);
        table = grown;
    }
    table.slots[probe<T>(table, hash_of(element), [](T*) { return false; })]
        = element;
    ++table.count;
}

// Remove `element` (which is in `table`) from `table`. The elements after it
// in its run are shifted back, so that the table never needs markers for
// removed elements.
template<class T>
void
erase(alia_substrate_store_table& table, T* element)
{
    uint32_t const mask = table.capacity - 1;
    uint32_t hole = probe<T>(
        table, hash_of(element), [&](T* e) { return e == element; });
    ALIA_ASSERT(table.slots[hole] == element);
    table.slots[hole] = nullptr;
    --table.count;
    for (uint32_t i = (hole + 1) & mask; table.slots[i]; i = (i + 1) & mask)
    {
        uint32_t const home = hash_of(static_cast<T*>(table.slots[i])) & mask;
        // The element at `i` can stay if its home is (cyclically) after the
        // hole, since a probe from there never passes the hole.
        bool const stays = hole <= i ? (hole < home && home <= i)
                                     : (hole < home || home <= i);
        if (!stays)
        {
            table.slots[hole] = table.slots[i];
            table.slots[i] = nullptr;
            hole = i;
        }
    }
}

// ENTRIES AND OWNERS

alia_substrate_store_entry*
find_entry(
    alia_substrate_block_store const& store,
    alia_instance_id space,
    alia_id_view key,
    uint32_t hash,
    uint32_t occurrence = 0)
{
    return find<alia_substrate_store_entry>(
        store.entries, hash, [&](alia_substrate_store_entry* entry) {
            return entry->hash == hash && entry->space.value == space.value
                && entry->occurrence == occurrence
                && alia_id_equal_inline(*entry_key(entry), key);
        });
}

alia_substrate_store_owner*
find_owner(alia_substrate_block_store const& store, void const* owner)
{
    return find<alia_substrate_store_owner>(
        store.owners,
        address_hash(owner),
        [&](alia_substrate_store_owner* header) {
            return header->owner == owner;
        });
}

template<class T>
T*
allocate(alia_general_allocator const& allocator)
{
    void* mem = allocator.alloc(allocator.user_data, sizeof(T), alignof(T));
    ALIA_ASSERT(mem);
    return static_cast<T*>(mem);
}

template<class T>
void
release(alia_general_allocator const& allocator, T* object)
{
    allocator.free(allocator.user_data, object, sizeof(T), alignof(T));
}

// Allocate an entry for the first occurrence of `key` under `space`, with
// `hash`, and capture the key into it. Everything else in the entry is empty.
alia_substrate_store_entry*
allocate_entry(
    alia_general_allocator const& allocator,
    alia_instance_id space,
    alia_id_view key,
    uint32_t hash)
{
    size_t const storage_size = alia_id_storage_size(key);
    void* mem = allocator.alloc(
        allocator.user_data, entry_size(storage_size), entry_align);
    ALIA_ASSERT(mem);
    char* const bytes = static_cast<char*>(mem);
    *reinterpret_cast<alia_id_view*>(bytes + entry_key_offset)
        = alia_id_copy_into(key, bytes + entry_storage_offset, storage_size);
    auto* entry = static_cast<alia_substrate_store_entry*>(mem);
    *entry = alia_substrate_store_entry{
        .mount = {.block = nullptr},
        .space = space,
        .hash = hash,
        .deleted = false,
        .set_aside = false,
        .policy = 0,
        .occurrence = 0,
        .scope = nullptr,
        .owner = nullptr,
        .prev = nullptr,
        .next = nullptr,
        .last_pass = 0};
    return entry;
}

// Release `entry`, which must already be out of the store and its owner's
// list. This doesn't touch its block.
void
free_entry(
    alia_general_allocator const& allocator, alia_substrate_store_entry* entry)
{
    alia_id_view const key = *entry_key(entry);
    alia_id_release_copy(key);
    allocator.free(
        allocator.user_data,
        entry,
        entry_size(alia_id_storage_size(key)),
        entry_align);
}

bool
block_is_modified(alia_substrate_block const* block)
{
    return (block->type_bits & ALIA_SUBSTRATE_BLOCK_MODIFIED_BIT) != 0;
}

// Does `entry` count towards its owner's modified blocks? A block that's set
// aside doesn't, since it isn't known yet whether its owner retains it.
bool
counts_as_modified(alia_substrate_store_entry const* entry)
{
    return !entry->set_aside && block_is_modified(entry->mount.block);
}

// Add `entry` (which is in no list) to the list of `owner`, creating the
// owner's header if it doesn't have one.
void
link_to_owner(
    alia_substrate_block_store& store,
    alia_general_allocator const& allocator,
    void const* owner,
    alia_substrate_store_entry* entry)
{
    ALIA_ASSERT(!entry->scope && !entry->owner);
    alia_substrate_block* block = entry->mount.block;
    ALIA_ASSERT(block);
    ALIA_ASSERT(
        entry->set_aside
        || (block->type_bits & ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT));
    (void) block;
    alia_substrate_store_owner* header = find_owner(store, owner);
    if (!header)
    {
        header = allocate<alia_substrate_store_owner>(allocator);
        *header = alia_substrate_store_owner{
            .owner = owner,
            .first = nullptr,
            .last = nullptr,
            .count = 0,
            .modified_count = 0};
        insert(allocator, store.owners, header);
    }
    entry->owner = header;
    entry->prev = header->last;
    entry->next = nullptr;
    if (header->last)
        header->last->next = entry;
    else
        header->first = entry;
    header->last = entry;
    ++header->count;
    if (counts_as_modified(entry))
        ++header->modified_count;
}

// Remove `entry` from its owner's list, releasing the owner's header if it
// has nothing left.
void
unlink_from_owner(
    alia_substrate_block_store& store,
    alia_general_allocator const& allocator,
    alia_substrate_store_entry* entry)
{
    alia_substrate_store_owner* header = entry->owner;
    ALIA_ASSERT(header);
    if (entry->prev)
        entry->prev->next = entry->next;
    else
        header->first = entry->next;
    if (entry->next)
        entry->next->prev = entry->prev;
    else
        header->last = entry->prev;
    entry->owner = nullptr;
    entry->prev = nullptr;
    entry->next = nullptr;
    --header->count;
    if (counts_as_modified(entry))
        --header->modified_count;
    if (header->count == 0)
    {
        erase(store.owners, header);
        release(allocator, header);
    }
}

} // namespace

namespace alia {

void
block_store_destroy(alia_substrate_system* system)
{
    alia_substrate_block_store& store = system->block_store;
    ALIA_ASSERT(store.entries.count == 0 && store.owners.count == 0);
    free_slots(system->allocator, store.entries);
    free_slots(system->allocator, store.owners);
}

alia_substrate_store_entry*
block_store_find_entry(
    alia_substrate_system const* system,
    alia_instance_id space,
    alia_id_view key,
    uint32_t occurrence)
{
    return find_entry(
        system->block_store,
        space,
        key,
        entry_hash(space, key, occurrence),
        occurrence);
}

alia_substrate_store_entry*
block_store_add_entry(
    alia_substrate_system* system,
    alia_instance_id space,
    alia_id_view key,
    uint32_t occurrence)
{
    alia_substrate_block_store& store = system->block_store;
    uint32_t const hash = entry_hash(space, key, occurrence);
    ALIA_ASSERT(!find_entry(store, space, key, hash, occurrence));
    alia_substrate_store_entry* entry
        = allocate_entry(system->allocator, space, key, hash);
    entry->occurrence = occurrence;
    insert(system->allocator, store.entries, entry);
    return entry;
}

void
block_store_remove_entry(
    alia_substrate_system* system, alia_substrate_store_entry* entry)
{
    ALIA_ASSERT(!entry->scope && !entry->owner);
    erase(system->block_store.entries, entry);
}

void
block_store_free_entry(
    alia_substrate_system* system, alia_substrate_store_entry* entry)
{
    free_entry(system->allocator, entry);
}

alia_id_view
block_store_entry_key(alia_substrate_store_entry const* entry)
{
    return *entry_key(entry);
}

uint32_t
block_store_entry_size(alia_substrate_store_entry const* entry)
{
    return static_cast<uint32_t>(
        entry_size(alia_id_storage_size(*entry_key(entry))));
}

alia_substrate_store_entry*
block_store_set_aside(
    alia_substrate_system* system,
    void const* owner,
    alia_instance_id space,
    alia_id_view key,
    alia_substrate_retention_policy policy,
    alia_substrate_block* block)
{
    ALIA_ASSERT(block);
    alia_substrate_store_entry* entry
        = block_store_add_entry(system, space, key);
    entry->mount.block = block;
    entry->set_aside = true;
    entry->policy = policy;
    link_to_owner(system->block_store, system->allocator, owner, entry);
    return entry;
}

void
block_store_retain_set_aside_entry(alia_substrate_store_entry* entry)
{
    ALIA_ASSERT(entry->owner && entry->set_aside);
    ALIA_ASSERT(
        entry->mount.block->type_bits & ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT);
    entry->set_aside = false;
    if (counts_as_modified(entry))
        ++entry->owner->modified_count;
}

alia_substrate_block*
block_store_reclaim(
    alia_substrate_system* system, alia_instance_id space, alia_id_view key)
{
    alia_substrate_block_store& store = system->block_store;
    alia_general_allocator const& allocator = system->allocator;
    alia_substrate_store_entry* entry
        = find_entry(store, space, key, entry_hash(space, key));
    if (!entry)
        return nullptr;
    erase(store.entries, entry);
    unlink_from_owner(store, allocator, entry);
    alia_substrate_block* block = entry->mount.block;
    free_entry(allocator, entry);
    return block;
}

void
block_store_retain_entry(
    alia_substrate_system* system,
    void const* owner,
    alia_substrate_store_entry* entry)
{
    link_to_owner(system->block_store, system->allocator, owner, entry);
}

void
block_store_detach_entry(
    alia_substrate_system* system, alia_substrate_store_entry* entry)
{
    unlink_from_owner(system->block_store, system->allocator, entry);
}

void
block_store_destroy_owner(alia_substrate_system* system, void const* owner)
{
    alia_substrate_block_store& store = system->block_store;
    alia_general_allocator const& allocator = system->allocator;
    alia_substrate_store_owner* header = find_owner(store, owner);
    if (!header)
        return;
    // Take the owner's blocks out of the store before destroying any of
    // them, since destroying a block can destroy owners nested in it, which
    // remove their own blocks from the store.
    erase(store.owners, header);
    for (alia_substrate_store_entry* entry = header->first; entry;
         entry = entry->next)
    {
        erase(store.entries, entry);
    }
    alia_substrate_store_entry* entry = header->first;
    release(allocator, header);
    while (entry)
    {
        alia_substrate_store_entry* next = entry->next;
        alia_substrate_block* block = entry->mount.block;
        free_entry(allocator, entry);
        substrate_destroy_block(system, block);
        entry = next;
    }
}

alia_substrate_store_owner const*
block_store_find_owner(alia_substrate_system const* system, void const* owner)
{
    return find_owner(system->block_store, owner);
}

bool
block_store_owner_is_modified(
    alia_substrate_system const* system, void const* owner)
{
    alia_substrate_store_owner const* header
        = find_owner(system->block_store, owner);
    return header && header->modified_count != 0;
}

} // namespace alia
