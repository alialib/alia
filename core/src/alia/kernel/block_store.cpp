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
entry_hash(alia_instance_id space, alia_id_view key)
{
    return mix(space.value * 0x9e3779b97f4a7c15ull ^ alia_id_view_hash(key));
}

uint32_t
owner_hash(alia_instance_id owner)
{
    return mix(owner.value);
}

alia_captured_id const*
entry_key(alia_substrate_store_entry const* entry)
{
    return reinterpret_cast<alia_captured_id const*>(
        reinterpret_cast<char const*>(entry) + entry->key_offset);
}

uint32_t
hash_of(alia_substrate_store_entry const* entry)
{
    return entry->hash;
}

uint32_t
hash_of(alia_substrate_store_owner const* owner)
{
    return owner_hash(owner->id);
}

// HASH TABLES

// Find the slot that holds the element of `table` that has `hash` and
// satisfies `match`, or the empty slot where such an element would go. The
// table must have an empty slot, since that's what ends the search when
// nothing matches. (Keeping it at most half full guarantees one.)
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
    if ((table.count + 1) * 2 > table.capacity)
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
    uint32_t hash)
{
    return find<alia_substrate_store_entry>(
        store.entries, hash, [&](alia_substrate_store_entry* entry) {
            return entry->hash == hash && entry->space.value == space.value
                && alia_id_view_equal(entry_key(entry)->view, key);
        });
}

alia_substrate_store_owner*
find_owner(alia_substrate_block_store const& store, alia_instance_id owner)
{
    return find<alia_substrate_store_owner>(
        store.owners,
        owner_hash(owner),
        [&](alia_substrate_store_owner* header) {
            return header->id.value == owner.value;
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

// Get the size and alignment of the allocation that holds an entry whose
// captured key has `key_spec`, and the offset of the key within it.
alia_struct_spec
entry_spec(alia_struct_spec key_spec, uint32_t* key_offset)
{
    size_t const offset = alia::align_offset(
        sizeof(alia_substrate_store_entry), key_spec.align);
    *key_offset = static_cast<uint32_t>(offset);
    return {
        offset + key_spec.size,
        (std::max) (alignof(alia_substrate_store_entry), key_spec.align)};
}

// Release `entry`, which must already be out of the store and its owner's
// list. This doesn't touch its block.
void
free_entry(
    alia_general_allocator const& allocator, alia_substrate_store_entry* entry)
{
    auto* key = const_cast<alia_captured_id*>(entry_key(entry));
    uint32_t key_offset;
    alia_struct_spec const spec
        = entry_spec(alia_captured_id_spec(key->view), &key_offset);
    ALIA_ASSERT(key_offset == entry->key_offset);
    alia_captured_id_release(key);
    allocator.free(allocator.user_data, entry, spec.size, spec.align);
}

bool
block_is_modified(alia_substrate_block const* block)
{
    return (block->type_bits & ALIA_SUBSTRATE_BLOCK_MODIFIED_BIT) != 0;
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

void
block_store_keep(
    alia_substrate_system* system,
    alia_instance_id owner,
    alia_instance_id space,
    alia_id_view key,
    alia_substrate_block* block)
{
    ALIA_ASSERT(block);
    ALIA_ASSERT(block->type_bits & ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT);
    alia_substrate_block_store& store = system->block_store;
    alia_general_allocator const& allocator = system->allocator;
    uint32_t const hash = entry_hash(space, key);
    ALIA_ASSERT(!find_entry(store, space, key, hash));

    alia_substrate_store_owner* header = find_owner(store, owner);
    if (!header)
    {
        header = allocate<alia_substrate_store_owner>(allocator);
        *header = alia_substrate_store_owner{
            .id = owner,
            .first = nullptr,
            .last = nullptr,
            .count = 0,
            .modified_count = 0};
        insert(allocator, store.owners, header);
    }

    alia_struct_spec const key_spec = alia_captured_id_spec(key);
    uint32_t key_offset;
    alia_struct_spec const spec = entry_spec(key_spec, &key_offset);
    void* mem = allocator.alloc(allocator.user_data, spec.size, spec.align);
    ALIA_ASSERT(mem);
    alia_captured_id_capture_into(
        key, static_cast<char*>(mem) + key_offset, key_spec.size);

    auto* entry = static_cast<alia_substrate_store_entry*>(mem);
    *entry = alia_substrate_store_entry{
        .space = space,
        .hash = hash,
        .key_offset = key_offset,
        .block = block,
        .owner = header,
        .prev = header->last,
        .next = nullptr};
    if (header->last)
        header->last->next = entry;
    else
        header->first = entry;
    header->last = entry;
    ++header->count;
    if (block_is_modified(block))
        ++header->modified_count;

    insert(allocator, store.entries, entry);
}

alia_substrate_block*
block_store_take(
    alia_substrate_system* system, alia_instance_id space, alia_id_view key)
{
    alia_substrate_block_store& store = system->block_store;
    alia_general_allocator const& allocator = system->allocator;
    alia_substrate_store_entry* entry
        = find_entry(store, space, key, entry_hash(space, key));
    if (!entry)
        return nullptr;
    erase(store.entries, entry);

    alia_substrate_store_owner* header = entry->owner;
    if (entry->prev)
        entry->prev->next = entry->next;
    else
        header->first = entry->next;
    if (entry->next)
        entry->next->prev = entry->prev;
    else
        header->last = entry->prev;
    --header->count;
    if (block_is_modified(entry->block))
        --header->modified_count;
    if (header->count == 0)
    {
        erase(store.owners, header);
        release(allocator, header);
    }

    alia_substrate_block* block = entry->block;
    free_entry(allocator, entry);
    return block;
}

void
block_store_destroy_owner(
    alia_substrate_system* system, alia_instance_id owner)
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
        alia_substrate_block* block = entry->block;
        free_entry(allocator, entry);
        substrate_destroy_block(system, block);
        entry = next;
    }
}

alia_substrate_store_owner const*
block_store_find_owner(
    alia_substrate_system const* system, alia_instance_id owner)
{
    return find_owner(system->block_store, owner);
}

bool
block_store_owner_is_modified(
    alia_substrate_system const* system, alia_instance_id owner)
{
    alia_substrate_store_owner const* header
        = find_owner(system->block_store, owner);
    return header && header->modified_count != 0;
}

} // namespace alia
