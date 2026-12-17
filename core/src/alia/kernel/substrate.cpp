#include <alia/abi/kernel/substrate.h>

#include <alia/abi/base/ids.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/kernel/context.h>
#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/panic.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/substrate.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

// `ALIA_THREADSAFE` allows UI systems on different threads to run at the same
// time. (See "THE TABLE OF BLOCK TYPES" below.) It's on by default. It can be
// turned off for applications that only use Alia from one thread, which saves
// a barrier for each block on some targets and avoids the need for
// `std::mutex`. Only the core uses it.
#ifndef ALIA_THREADSAFE
#define ALIA_THREADSAFE 1
#endif

#if ALIA_THREADSAFE
#include <mutex>
#endif

alia_substrate_field_type const alia_substrate_id_field_type = {
    .alignment = 1,
    .size = 0,
    .cleanup = nullptr,
    .module = &alia_core_module,
    .name = "instance_id",
    .describe = nullptr,
    .flags = ALIA_SUBSTRATE_USES_ID,
    .doc = "identifies one part of the UI for as long as its block lives"};

namespace {

// THE TABLE OF BLOCK TYPES
//
// Block types live in one table for the whole process, and its entries never
// move. Index 0 is never used, since a slot with index 0 hasn't been
// discovered. A static type stays in the table for good. A dynamic type leaves
// it once its slot and all of its blocks are gone, and then its index is
// reused. (Everything that holds a dynamic type's index is counted as a
// reference to the type, so nothing can hold the index of a type that's gone.)
//
// The table has room for `ALIA_SUBSTRATE_MAX_BLOCK_TYPES` types. When that
// fits in one chunk, the table is a static array. Otherwise, it's stored in
// chunks of pointers that are allocated as they're needed, and an index
// splits into a chunk and a position within it. The default leaves room for
// the types that a development build discovers as code is reloaded (and for
// plenty of dynamic types), and a small target can lower it.
//
// UI systems on different threads share the table (and the static slots that
// refer to it), so a lock guards every change to it. Looking up a type doesn't
// take the lock. A type is only looked up through the slot that it's published
// in (or a block whose type came from there), and publishing the slot orders
// the stores of the entry and its chunk before any load of them. (Without
// `ALIA_THREADSAFE`, there's no lock, and publishing a slot orders nothing.)

#ifndef ALIA_SUBSTRATE_MAX_BLOCK_TYPES
#define ALIA_SUBSTRATE_MAX_BLOCK_TYPES (1u << 20)
#endif

constexpr uint32_t max_block_types = ALIA_SUBSTRATE_MAX_BLOCK_TYPES;
static_assert(
    max_block_types >= 1
        && max_block_types < ALIA_SUBSTRATE_DESTROYED_SLOT_INDEX
        && max_block_types < ALIA_SUBSTRATE_STANDALONE_TYPE_INDEX,
    "ALIA_SUBSTRATE_MAX_BLOCK_TYPES is out of range");

// The size of a chunk is a power of two, with this many bits. It's a macro,
// since the preprocessor chooses the table's representation from it below.
#define ALIA_SUBSTRATE_TYPE_CHUNK_BITS 8

constexpr uint32_t type_chunk_bits = ALIA_SUBSTRATE_TYPE_CHUNK_BITS;
constexpr uint32_t type_chunk_size = 1u << type_chunk_bits;
constexpr uint32_t type_chunk_mask = type_chunk_size - 1;

// number of entries in the table (including the unused one at index 0)
constexpr uint32_t type_table_size = max_block_types + 1;

#if ALIA_THREADSAFE

std::mutex type_table_mutex;

// memory orders for reading slots and for publishing them
constexpr std::memory_order slot_load_order = std::memory_order_acquire;
constexpr std::memory_order slot_store_order = std::memory_order_release;

#else

// (These make accesses to slots the same as ordinary ones.)
constexpr std::memory_order slot_load_order = std::memory_order_relaxed;
constexpr std::memory_order slot_store_order = std::memory_order_relaxed;

#endif

// `type_table_lock` locks the table for as long as it exists. This is needed
// for changing the table and for publishing slots.
struct type_table_lock
{
    type_table_lock()
    {
#if ALIA_THREADSAFE
        type_table_mutex.lock();
#endif
    }

    ~type_table_lock()
    {
#if ALIA_THREADSAFE
        type_table_mutex.unlock();
#endif
    }

    type_table_lock(type_table_lock const&) = delete;
    type_table_lock&
    operator=(type_table_lock const&) = delete;
};

// number of indices that have been used
uint32_t type_count = 0;

// the most recently freed index, or 0 if there isn't one that can be reused
uint32_t first_free_index = 0;

// an entry of the table
union block_type_entry
{
    // the type with the entry's index
    alia_substrate_block_type* type;
    // if the entry is free, the index of the next free one (or 0)
    uint32_t next_free;
};

// allocator that `alia_substrate_set_block_type_allocator` gave for the
// types in the table (and the table's chunks), if any
alia_general_allocator type_allocator = {};

// Get the allocator for the types in the table (and the table's chunks). This
// is the one that was set, or the system heap. It's decided on first use, and
// the initialization of a local static is thread-safe.
alia_general_allocator const&
get_type_allocator()
{
    static alia_general_allocator const allocator
        = type_allocator.alloc ? type_allocator
                               : alia_memory_ops_system().heap;
    return allocator;
}

void*
type_alloc(size_t size, size_t align)
{
    alia_general_allocator const& allocator = get_type_allocator();
    return allocator.alloc(allocator.user_data, size, align);
}

void
type_free(void* ptr, size_t size, size_t align)
{
    alia_general_allocator const& allocator = get_type_allocator();
    allocator.free(allocator.user_data, ptr, size, align);
}

// The table fits in one chunk if it has room for the unused entry too.
#if ALIA_SUBSTRATE_MAX_BLOCK_TYPES < (1u << ALIA_SUBSTRATE_TYPE_CHUNK_BITS)

block_type_entry type_table[type_table_size];

block_type_entry&
get_type_entry(uint32_t index)
{
    return type_table[index];
}

// Make sure that there's memory for the entry with the given index.
void
reserve_type_entry(uint32_t)
{
}

#else

constexpr uint32_t max_type_chunks
    = (type_table_size + type_chunk_size - 1) / type_chunk_size;

block_type_entry* type_chunks[max_type_chunks];

block_type_entry&
get_type_entry(uint32_t index)
{
    return type_chunks[index >> type_chunk_bits][index & type_chunk_mask];
}

// Make sure that there's memory for the entry with the given index. The table
// must be locked.
void
reserve_type_entry(uint32_t index)
{
    block_type_entry*& chunk = type_chunks[index >> type_chunk_bits];
    if (chunk)
        return;
    size_t const size = sizeof(block_type_entry) * type_chunk_size;
    chunk = static_cast<block_type_entry*>(
        type_alloc(size, alignof(block_type_entry)));
    std::memset(chunk, 0, size);
}

#endif

// Add `type` to the table and return its index, or 0 if the table is full.
// The table must be locked.
uint32_t
add_block_type(alia_substrate_block_type* type)
{
    uint32_t index = first_free_index;
    if (index != 0)
    {
        first_free_index = get_type_entry(index).next_free;
    }
    else
    {
        if (type_count == max_block_types)
            return 0;
        index = ++type_count;
        reserve_type_entry(index);
    }
    get_type_entry(index).type = type;
    return index;
}

// Panic because the table is full. (The table mustn't be locked, in case the
// panic handler uses the substrate.)
[[noreturn]] void
report_full_type_table()
{
    alia_panic_info const info{
        .reason = ALIA_PANIC_INTERNAL,
        .subsystem = "substrate",
        .msg = "too many block types (see ALIA_SUBSTRATE_MAX_BLOCK_TYPES)"};
    alia_panic_now(&info);
}

alia_substrate_block_type*
lookup_block_type(uint32_t index)
{
    ALIA_ASSERT(
        index != 0 && index != ALIA_SUBSTRATE_DESTROYED_SLOT_INDEX
        && index != ALIA_SUBSTRATE_STANDALONE_TYPE_INDEX);
    return get_type_entry(index).type;
}

// Read the type index in `slot`, which is 0 if its type hasn't been
// discovered.
uint32_t
load_slot(alia_substrate_block_type_slot* slot)
{
    return std::atomic_ref<uint32_t>(slot->type_bits).load(slot_load_order)
         & ALIA_SUBSTRATE_BLOCK_TYPE_INDEX_MASK;
}

// Is `slot` a dynamic slot?
bool
slot_is_dynamic(alia_substrate_block_type_slot* slot)
{
    return (std::atomic_ref<uint32_t>(slot->type_bits)
                .load(std::memory_order_relaxed)
            & ALIA_SUBSTRATE_DYNAMIC_SLOT_BIT)
        != 0;
}

void
free_block_type(alia_substrate_block_type* type)
{
    type_free(type, type->allocation_size, alignof(alia_substrate_block_type));
}

// Add `type` to the table and publish its index in `slot`, unless the slot
// already has a type, in which case `type` is freed. The first type that's
// published for a slot is the one that every block that's begun with it uses.
// (Two threads can discover the same site at once, and content can be
// discovered inside itself.)
void
publish_block_type(
    alia_substrate_block_type_slot* slot, alia_substrate_block_type* type)
{
    {
        type_table_lock const lock;
        std::atomic_ref<uint32_t> bits(slot->type_bits);
        uint32_t const old_bits = bits.load(std::memory_order_relaxed);
        if ((old_bits & ALIA_SUBSTRATE_BLOCK_TYPE_INDEX_MASK) != 0)
        {
            free_block_type(type);
            return;
        }
        uint32_t const index = add_block_type(type);
        if (index != 0)
        {
            bits.store(old_bits | index, slot_store_order);
            return;
        }
    }
    report_full_type_table();
}

// Count a block of `type` as a reference to it. (Only dynamic types are
// counted. Their counts aren't atomic, since a dynamic slot and its blocks
// belong to one thread at a time.)
void
add_type_reference(alia_substrate_block_type* type)
{
    if (type->dynamic)
        ++type->reference_count;
}

// Release a reference to `type` (from its slot or a block), whose index is
// `index`. If that was the last one, free the type and its index.
void
release_type_reference(alia_substrate_block_type* type, uint32_t index)
{
    if (!type->dynamic)
        return;
    ALIA_ASSERT(type->reference_count != 0);
    if (--type->reference_count != 0)
        return;
    {
        type_table_lock const lock;
        get_type_entry(index).next_free = first_free_index;
        first_free_index = index;
    }
    free_block_type(type);
}

// BLOCKS

alia_substrate_block_type*
block_type_of(alia_substrate_block const* block)
{
    uint32_t const index
        = block->type_bits & ALIA_SUBSTRATE_BLOCK_TYPE_INDEX_MASK;
    if (index == ALIA_SUBSTRATE_STANDALONE_TYPE_INDEX)
    {
        return *reinterpret_cast<alia_substrate_block_type* const*>(
            reinterpret_cast<std::uint8_t const*>(block)
            - sizeof(alia_substrate_block_type*));
    }
    return lookup_block_type(index);
}

// Get the index of the type of `block` (which mustn't be standalone).
uint32_t
block_type_index(alia_substrate_block const* block)
{
    return block->type_bits & ALIA_SUBSTRATE_BLOCK_TYPE_INDEX_MASK;
}

bool
block_is_inactive(alia_substrate_block const* block)
{
    return (block->type_bits & ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT) != 0;
}

// Is `block` an inactive block that held modified state when it was
// deactivated?
bool
block_is_modified(alia_substrate_block const* block)
{
    return (block->type_bits & ALIA_SUBSTRATE_BLOCK_MODIFIED_BIT) != 0;
}

// Do fields of `type` hold nothing but their instance IDs? (A type that has a
// lifetime has something to reset, so it isn't one of these, even if its size
// was left out.)
bool
only_holds_id(alia_substrate_field_type const* type)
{
    return type->size == 0 && (type->flags & ALIA_SUBSTRATE_USES_ID)
        && !(type->flags & ALIA_SUBSTRATE_LIFETIME_BITS);
}

// Are `flags` the flags of a type of state with the block lifetime? Such state
// is always asked whether it's modified when its block is deactivated.
bool
is_block_lifetime_state(alia_substrate_field_flags_t flags)
{
    return alia_substrate_role_of(flags) == ALIA_SUBSTRATE_ROLE_STATE
        && (flags & ALIA_SUBSTRATE_LIFETIME_BLOCK);
}

// Get the bits that cleanups of fields of `type` can see: the type's flags,
// plus `ALIA_SUBSTRATE_DEACTIVATED` if it's state with the block lifetime.
alia_substrate_field_flags_t
cleanup_mask(alia_substrate_field_type const* type)
{
    alia_substrate_field_flags_t const flags = type->flags;
    return is_block_lifetime_state(flags) ? flags | ALIA_SUBSTRATE_DEACTIVATED
                                          : flags;
}

// Does a field of `type` need an entry in its block type's list of cleanups?
// That's every field with a cleanup function, every field that a cache clear
// or a deactivation resets (since the field is zeroed), and every field that
// hears about deactivation (since a state field without a cleanup function is
// then checked for modified state).
bool
field_needs_cleanup_entry(alia_substrate_field_type const* type)
{
    return type->cleanup
        || (cleanup_mask(type)
            & (ALIA_SUBSTRATE_LIFETIME_CACHE
               | ALIA_SUBSTRATE_LIFETIME_ACTIVATION
               | ALIA_SUBSTRATE_DEACTIVATED));
}

// Does the state field of `size` bytes at `field` (whose type has no
// cleanup function) hold modified state? It does if any of its bytes is
// nonzero, since new fields are zeroed.
bool
plain_state_is_modified(std::uint8_t const* field, size_t size)
{
    for (size_t i = 0; i != size; ++i)
    {
        if (field[i] != 0)
            return true;
    }
    return false;
}

// alignment of the allocation that holds a block of `type`
size_t
block_allocation_align(alia_substrate_block_type const* type)
{
    return (std::max) (size_t(type->align), alignof(alia_substrate_block*));
}

// number of bytes before the header of a block of `type` - For standalone
// blocks, this holds the pointer to the type (at its end), and it's padded to
// keep the block aligned.
size_t
block_prefix_size(alia_substrate_block_type const* type)
{
    if (!type->standalone)
        return 0;
    size_t const align = block_allocation_align(type);
    return (sizeof(alia_substrate_block_type*) + align - 1) / align * align;
}

// the first instance ID handed out to blocks under discovery (those that are
// being discovered and the shadow blocks within them) - The instance ID pool
// counts up from 1, so it never reaches this range.
constexpr uint64_t first_discovery_id = uint64_t(1) << 63;

// number of instance IDs that each block under discovery takes from the
// discovery range - A block can't have more fields than this, since field
// indices are 32 bits.
constexpr uint64_t discovery_id_stride = uint64_t(1) << 32;

// Determine whether `block` is a shadow block, which is a block of a known
// type that's nested in a block that's being discovered. Only blocks under
// discovery take their instance IDs from the discovery range, and a shadow
// block always takes them (even if its type has no fields).
bool
is_shadow_block(alia_substrate_block const* block)
{
    return block->id_base.value >= first_discovery_id;
}

// Allocate `size` bytes with alignment `align` from `scratch`.
void*
scratch_alloc(alia_bump_allocator* scratch, size_t size, size_t align)
{
    // The arena only hands out whole units of its minimum alignment.
    size_t const alignment = (std::max) (align, size_t(ALIA_MIN_ALIGN));
    return alia_arena_ptr(
        scratch,
        alia_arena_alloc_aligned(
            scratch, alia::align_offset(size, alignment), alignment));
}

// size of the allocation that holds a block of `type`
size_t
block_allocation_size(alia_substrate_block_type const* type)
{
    return block_prefix_size(type) + type->size;
}

// Set up a block of type `type`, whose index is `index`, at `base`, which is
// an allocation of `block_allocation_size(type)` bytes with
// `block_allocation_align(type)` alignment, and return the block. Its fields
// start out zeroed (see `alia_substrate_use`), and its first instance ID is
// `id_base`.
alia_substrate_block*
block_place(
    void* base,
    alia_substrate_block_type* type,
    uint32_t index,
    alia_instance_id id_base)
{
    std::memset(base, 0, block_allocation_size(type));
    auto* const block_bytes
        = static_cast<std::uint8_t*>(base) + block_prefix_size(type);
    if (type->standalone)
    {
        *reinterpret_cast<alia_substrate_block_type**>(
            block_bytes - sizeof(alia_substrate_block_type*)) = type;
    }
    add_type_reference(type);
    return new (block_bytes) alia_substrate_block{
        .id_base = id_base, .type_bits = index, .log_entry = 0};
}

// Release the memory of `block` and its reference to its type.
void
block_release(alia_substrate_system* system, alia_substrate_block* block)
{
    uint32_t const index
        = block->type_bits & ALIA_SUBSTRATE_BLOCK_TYPE_INDEX_MASK;
    alia_substrate_block_type* type = block_type_of(block);
    system->allocator.free(
        system->allocator.user_data,
        reinterpret_cast<std::uint8_t*>(block) - block_prefix_size(type),
        block_allocation_size(type),
        block_allocation_align(type));
    release_type_reference(type, index);
}

// the cleanup bits of a cache clear, a deactivation (which also clears caches)
// and a destruction (see "CLEANUPS" in `alia/abi/kernel/substrate.h`)
constexpr alia_substrate_field_flags_t cache_clear_bits
    = ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_CACHE_CLEARED;
constexpr alia_substrate_field_flags_t deactivation_bits
    = cache_clear_bits | ALIA_SUBSTRATE_LIFETIME_ACTIVATION
    | ALIA_SUBSTRATE_DEACTIVATED;
constexpr alia_substrate_field_flags_t destruction_bits
    = ALIA_SUBSTRATE_LIFETIME_BITS;

// Get the lifetime bits of the fields of `block` that have been reset since
// its last traversal (by deactivating it or by clearing its caches).
alia_substrate_field_flags_t
recorded_resets(alia_substrate_block const* block)
{
    alia_substrate_field_flags_t resets = 0;
    if (block->type_bits & ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT)
    {
        resets |= ALIA_SUBSTRATE_LIFETIME_CACHE
                | ALIA_SUBSTRATE_LIFETIME_ACTIVATION;
    }
    if (block->type_bits & ALIA_SUBSTRATE_BLOCK_CACHE_CLEARED_BIT)
        resets |= ALIA_SUBSTRATE_LIFETIME_CACHE;
    return resets;
}

// Clean up the fields of `block` (in reverse order) with the cleanup bits
// `bits`, and return whether any field still holds modified state (which only
// means something on a deactivation). This has to be called before the cleanup
// is recorded in the block's `type_bits`, since the bits that are already
// there say which fields were reset and are zeroed.
bool
invoke_cleanups(
    alia_substrate_system* system,
    alia_substrate_block* block,
    alia_substrate_field_flags_t bits)
{
    alia_substrate_block_type const* type = block_type_of(block);
    auto* const base = reinterpret_cast<std::uint8_t*>(block);
    alia_substrate_field_flags_t const already_reset = recorded_resets(block);
    // A destruction frees (or discards) the block's memory, so it doesn't
    // zero the fields that it resets.
    bool const zero_resets = (bits & ALIA_SUBSTRATE_LIFETIME_BLOCK) == 0;
    bool modified = false;
    for (uint32_t i = type->cleanup_count; i-- > 0;)
    {
        alia_substrate_field const& field = type->fields[type->cleanups[i]];
        if (field.type->flags & already_reset)
            continue;
        alia_substrate_field_flags_t const field_bits
            = bits & cleanup_mask(field.type);
        bool const reset = (field_bits & ALIA_SUBSTRATE_LIFETIME_BITS) != 0;
        // Only ask a field whether it's modified if this is a deactivation
        // that doesn't reset it. (If it is being reset, then whatever it holds
        // will be lost either way.)
        bool const asked = !reset && (field_bits & ALIA_SUBSTRATE_DEACTIVATED);
        std::uint8_t* const ptr = base + field.offset;
        if (field.type->cleanup)
        {
            if (field_bits != 0)
            {
                bool const field_modified
                    = field.type->cleanup(system, ptr, field_bits);
                if (asked)
                    modified |= field_modified;
            }
        }
        else if (asked && is_block_lifetime_state(field.type->flags))
        {
            modified |= plain_state_is_modified(ptr, field.size);
        }
        if (zero_resets && reset)
            std::memset(ptr, 0, field.size);
    }
    return modified;
}

// default capacity of the deactivation log
constexpr uint32_t default_deactivation_log_capacity = 1024;

// Discard the oldest `n` entries of `log`.
void
discard_log_entries(alia_substrate_deactivation_log& log, uint32_t n)
{
    ALIA_ASSERT(n <= log.count);
    std::copy(log.entries + n, log.entries + log.count, log.entries);
    log.count -= n;
    log.base += n;
}

// Record the ID range of `block` in `log`.
void
log_deactivation(
    alia_substrate_deactivation_log& log, alia_substrate_block* block)
{
    uint32_t const id_count = block_type_of(block)->id_count;
    if (id_count == 0 || log.capacity == 0)
        return;

    // Once the log is full, make room by evicting the oldest quarter of it.
    // (Readers that haven't seen those entries simply miss them.)
    if (log.count == log.capacity)
        discard_log_entries(log, (std::max) (log.capacity / 4, 1u));

    block->log_entry = log.base + log.count;
    log.entries[log.count++] = {.base = block->id_base, .count = id_count};
}

// Retract the entry of `block` (which is being reactivated) from `log`, if
// it's still there. Retracted entries are left in place with a count of 0, so
// sequence numbers don't change.
void
retract_deactivation(
    alia_substrate_deactivation_log& log, alia_substrate_block* block)
{
    if (block_type_of(block)->id_count == 0)
        return;
    // Note that this relies on unsigned wraparound. If the entry has been
    // trimmed, the index is out of range. (The base check guards against the
    // sequence numbers wrapping all the way around.)
    uint32_t const index = block->log_entry - log.base;
    if (index < log.count
        && alia_instance_id_equal(log.entries[index].base, block->id_base))
    {
        log.entries[index].count = 0;
    }
}

void
free_log_storage(
    alia_general_allocator const& allocator,
    alia_substrate_deactivation_log& log)
{
    if (log.entries)
    {
        allocator.free(
            allocator.user_data,
            log.entries,
            sizeof(alia_instance_id_range) * log.capacity,
            alignof(alia_instance_id_range));
    }
    log.entries = nullptr;
    log.count = 0;
    log.capacity = 0;
}

// Reallocate `log` with room for `capacity` entries. If there are more
// entries than that, only the newest ones are kept. Sequence numbers are
// preserved.
void
resize_log(
    alia_general_allocator const& allocator,
    alia_substrate_deactivation_log& log,
    uint32_t capacity)
{
    if (log.count > capacity)
        discard_log_entries(log, log.count - capacity);

    alia_instance_id_range* new_entries = nullptr;
    if (capacity != 0)
    {
        new_entries = static_cast<alia_instance_id_range*>(allocator.alloc(
            allocator.user_data,
            sizeof(alia_instance_id_range) * capacity,
            alignof(alia_instance_id_range)));
        std::copy_n(log.entries, log.count, new_entries);
    }

    uint32_t const count = log.count;
    free_log_storage(allocator, log);
    log.entries = new_entries;
    log.count = count;
    log.capacity = capacity;
}

// Free the storage of a list, which comes from `allocator` and has room for
// `capacity` items.
template<class Item>
void
free_list_storage(
    alia_general_allocator const& allocator, Item* items, uint32_t capacity)
{
    if (items)
    {
        allocator.free(
            allocator.user_data,
            items,
            sizeof(Item) * capacity,
            alignof(Item));
    }
}

// Make room for another item in a list whose storage is `items`, which comes
// from `allocator` and has `count` items and room for `capacity`.
template<class Item>
void
reserve_list_item(
    alia_general_allocator const& allocator,
    Item*& items,
    uint32_t count,
    uint32_t& capacity)
{
    if (count != capacity)
        return;
    uint32_t const new_capacity = capacity == 0 ? 16u : capacity * 2;
    auto* new_items = static_cast<Item*>(allocator.alloc(
        allocator.user_data, sizeof(Item) * new_capacity, alignof(Item)));
    ALIA_ASSERT(new_items);
    std::copy_n(items, count, new_items);
    free_list_storage(allocator, items, capacity);
    items = new_items;
    capacity = new_capacity;
}

// Deactivate `block`, and return whether it holds modified state. A block
// that's already inactive keeps the answer that it got when it was
// deactivated, since its state can't change while it's inactive.
bool
block_deactivate(alia_substrate_system* system, alia_substrate_block* block)
{
    if (block_is_inactive(block))
        return block_is_modified(block);
    log_deactivation(system->deactivation_log, block);
    bool const modified = invoke_cleanups(system, block, deactivation_bits);
    block->type_bits |= ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT;
    if (modified)
        block->type_bits |= ALIA_SUBSTRATE_BLOCK_MODIFIED_BIT;
    return modified;
}

// Clear the caches of `block`. A block that's inactive or whose caches were
// already cleared since its last traversal is skipped, and so are the blocks
// nested in it, since nothing in it has been traversed since.
void
block_clear_cache(alia_substrate_system* system, alia_substrate_block* block)
{
    if (block->type_bits
        & (ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT
           | ALIA_SUBSTRATE_BLOCK_CACHE_CLEARED_BIT))
    {
        return;
    }
    invoke_cleanups(system, block, cache_clear_bits);
    block->type_bits |= ALIA_SUBSTRATE_BLOCK_CACHE_CLEARED_BIT;
}

// Destroy `block`, cleaning up its fields.
void
block_destroy(alia_substrate_system* system, alia_substrate_block* block)
{
    // A shadow block's memory is scratch memory, and its instance IDs never
    // reached anything that's read, so it only has its fields cleaned up and
    // its type released.
    if (is_shadow_block(block))
    {
        invoke_cleanups(system, block, destruction_bits);
        release_type_reference(
            block_type_of(block),
            block->type_bits & ALIA_SUBSTRATE_BLOCK_TYPE_INDEX_MASK);
        return;
    }
    // An inactive block was already logged when it was deactivated.
    if (!block_is_inactive(block))
        log_deactivation(system->deactivation_log, block);
    invoke_cleanups(system, block, destruction_bits);
    block_release(system, block);
}

// the flags of the substrate's structural fields - They live as long as their
// block, and they hear about cache clears and deactivations, which they pass
// on to their blocks. (The ones that hold blocks by key also use their IDs, as
// their key spaces.)
constexpr alia_substrate_field_flags_t structure_flags
    = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_CACHE_CLEARED
    | ALIA_SUBSTRATE_DEACTIVATED | ALIA_SUBSTRATE_ROLE_STRUCTURE;

bool
mount_point_cleanup(
    alia_substrate_system* system,
    void* ptr,
    alia_substrate_field_flags_t bits)
{
    alia_substrate_mount_point* mount
        = static_cast<alia_substrate_mount_point*>(ptr);
    // It's possible that the mount point was never used.
    if (!mount->block)
        return false;
    if (bits & ALIA_SUBSTRATE_LIFETIME_BLOCK)
    {
        block_destroy(system, mount->block);
        mount->block = nullptr;
        return false;
    }
    if (bits & ALIA_SUBSTRATE_DEACTIVATED)
        return block_deactivate(system, mount->block);
    block_clear_cache(system, mount->block);
    return false;
}

// Apply `policy` to `block`, which its owner stopped using (as a branch or a
// case), and return whether to retain it. A block that's retained is
// deactivated.
bool
apply_retention(
    alia_substrate_system* system,
    alia_substrate_retention_policy policy,
    alia_substrate_block* block)
{
    switch (policy)
    {
        case ALIA_SUBSTRATE_RETAIN_NONE:
            return false;
        case ALIA_SUBSTRATE_RETAIN_MODIFIED:
            return block_deactivate(system, block);
        case ALIA_SUBSTRATE_RETAIN_ALL:
            block_deactivate(system, block);
            return true;
    }
    return false;
}

// Destroy `entry`, which is in its owner's list in the block store, and its
// block.
void
destroy_retained_entry(
    alia_substrate_system* system, alia_substrate_store_entry* entry)
{
    alia::block_store_detach_entry(system, entry);
    alia::block_store_remove_entry(system, entry);
    alia_substrate_block* block = entry->mount.block;
    alia::block_store_free_entry(system, entry);
    alia::substrate_destroy_block(system, block);
}

// Set `block` aside, since `owner` (a conditional or a switch) stopped using
// it as a branch or a case. `policy` is applied to it at the next sweep. Until
// then, it stays as it is, and it's in the block store under `space` and
// `key`, where `owner` can find it again.
//
// Applying the policy now would deactivate (or destroy) everything in the
// block, including keyed blocks that the rest of the refresh might move
// somewhere else.
void
set_block_aside(
    alia_substrate_system* system,
    void const* owner,
    alia_instance_id space,
    alia_id_view key,
    uint8_t policy,
    alia_substrate_block* block)
{
    alia_substrate_store_entry const* entry = alia::block_store_set_aside(
        system,
        owner,
        space,
        key,
        alia_substrate_retention_policy(policy),
        block);
    // An owner's set-aside blocks come last in its list, so if it already had
    // any, the one before this is one of them, and the owner is already on the
    // system's list.
    if (entry->prev && entry->prev->set_aside)
        return;
    alia_substrate_set_aside_list& list = system->set_aside_list;
    reserve_list_item(
        system->allocator, list.owners, list.count, list.capacity);
    list.owners[list.count++] = owner;
}

// Apply the retention policies of the blocks that `owner` has set aside (if
// any).
void
settle_set_aside_blocks(alia_substrate_system* system, void const* owner)
{
    alia_substrate_store_owner const* header
        = alia::block_store_find_owner(system, owner);
    alia_substrate_store_entry* entry = header ? header->last : nullptr;
    // Destroying the owner's last entry frees its header, so this only uses
    // the entries from here on.
    while (entry && entry->set_aside)
    {
        alia_substrate_store_entry* const prev = entry->prev;
        if (apply_retention(
                system,
                alia_substrate_retention_policy(entry->policy),
                entry->mount.block))
        {
            alia::block_store_retain_set_aside_entry(entry);
        }
        else
        {
            destroy_retained_entry(system, entry);
        }
        entry = prev;
    }
}

// Clean up the blocks that `owner` (a conditional or a switch) has in the
// block store, and return whether it retains any that hold modified state
// (which only means something on a deactivation).
bool
clean_up_stored_blocks(
    alia_substrate_system* system,
    void const* owner,
    alia_substrate_field_flags_t bits)
{
    if (bits & ALIA_SUBSTRATE_LIFETIME_BLOCK)
    {
        alia::block_store_destroy_owner(system, owner);
        return false;
    }
    // The only blocks here that are still active are the ones that are set
    // aside. There are normally none outside of a refresh.
    bool const any_set_aside = system->set_aside_list.count != 0;
    if (bits & ALIA_SUBSTRATE_DEACTIVATED)
    {
        if (any_set_aside)
            settle_set_aside_blocks(system, owner);
        return alia::block_store_owner_is_modified(system, owner);
    }
    if (any_set_aside)
    {
        alia_substrate_store_owner const* header
            = alia::block_store_find_owner(system, owner);
        for (alia_substrate_store_entry* entry
             = header ? header->last : nullptr;
             entry && entry->set_aside;
             entry = entry->prev)
        {
            block_clear_cache(system, entry->mount.block);
        }
    }
    return false;
}

// A conditional's record is the mount point that holds its current branch, and
// its address identifies the conditional as an owner in the block store, where
// the branches that it retains are.
bool
conditional_cleanup(
    alia_substrate_system* system,
    void* ptr,
    alia_substrate_field_flags_t bits)
{
    bool const current_modified = mount_point_cleanup(system, ptr, bits);
    bool const stored_modified = clean_up_stored_blocks(system, ptr, bits);
    return current_modified || stored_modified;
}

// Release the key of the current case in `record`, leaving it null.
void
release_switch_key(
    alia_substrate_system* system, alia_substrate_switch_record* record)
{
    alia_captured_id_release(&record->key, &system->allocator);
}

// A switch's record holds the current case and its key, and its address
// identifies the switch as an owner in the block store, where the cases that
// it retains are.
bool
switch_cleanup(
    alia_substrate_system* system,
    void* ptr,
    alia_substrate_field_flags_t bits)
{
    auto* record = static_cast<alia_substrate_switch_record*>(ptr);
    bool const current_modified
        = mount_point_cleanup(system, &record->mount, bits);
    bool const stored_modified = clean_up_stored_blocks(system, ptr, bits);
    if (bits & ALIA_SUBSTRATE_LIFETIME_BLOCK)
        release_switch_key(system, record);
    return current_modified || stored_modified;
}

bool
key_scope_cleanup(
    alia_substrate_system* system,
    void* ptr,
    alia_substrate_field_flags_t bits);

// Destroy a dynamic slot that's a field. (It has the block lifetime and
// nothing else, so this is only called when its block is destroyed.)
bool
dynamic_slot_cleanup(
    alia_substrate_system*, void* ptr, alia_substrate_field_flags_t)
{
    alia_substrate_destroy_dynamic_slot(
        static_cast<alia_substrate_block_type_slot*>(ptr));
    return false;
}

// BUILT-IN FIELD TYPES

alia_substrate_field_type const mount_point_field_type = {
    .alignment = alignof(alia_substrate_mount_point),
    .size = sizeof(alia_substrate_mount_point),
    .cleanup = mount_point_cleanup,
    .module = &alia_core_module,
    .name = "substrate_mount_point",
    .describe = nullptr,
    .flags = structure_flags,
    .doc = "holds the block of a conditional or other nested content"};

alia_substrate_field_type const dynamic_slot_field_type = {
    .alignment = alignof(alia_substrate_block_type_slot),
    .size = sizeof(alia_substrate_block_type_slot),
    .cleanup = dynamic_slot_cleanup,
    .module = &alia_core_module,
    .name = "substrate_dynamic_slot",
    .describe = nullptr,
    .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_STRUCTURE,
    .doc = "holds the block type of content that's chosen at run time"};

alia_substrate_field_type const key_scope_field_type = {
    .alignment = alignof(alia_substrate_key_scope_record),
    .size = sizeof(alia_substrate_key_scope_record),
    .cleanup = key_scope_cleanup,
    .module = &alia_core_module,
    .name = "substrate_key_scope",
    .describe = nullptr,
    .flags
    = structure_flags | ALIA_SUBSTRATE_DISCOVERY | ALIA_SUBSTRATE_USES_ID,
    .doc = "holds the blocks of the keys that it visited most recently"};

// BUILDING BLOCK TYPES

// Fill in the field arrays of `type` from `recorder`. `fields` must have room
// for all of the recorder's fields and the entry that ends them, `cleanups`
// must have room for its fields that need cleaning up, `sites` (which can be
// null) must have room for all of its fields, and `markers` (which can be
// null) must have room for all of its component markers.
void
fill_type_fields(
    alia_substrate_block_type* type,
    alia_substrate_type_recorder const* recorder,
    alia_substrate_field* fields,
    uint32_t* cleanups,
    alia_substrate_site* sites,
    alia_substrate_marker* markers)
{
    ALIA_ASSERT(fields && cleanups);
    type->field_count = recorder->field_count;
    type->fields = fields;
    type->cleanup_count = recorder->cleanup_count;
    type->cleanups = cleanups;
#if ALIA_DEVELOPMENT
    type->field_sites = sites;
#else
    ALIA_ASSERT(!sites && !markers);
#endif
    fields[recorder->field_count]
        = alia_substrate_field{.offset = 0, .size = 0, .type = nullptr};
    // The records are linked from last to first, so fill the arrays from the
    // end.
    uint32_t field_index = recorder->field_count;
    uint32_t cleanup_index = recorder->cleanup_count;
    for (alia_substrate_field_record const* record = recorder->last; record;
         record = record->prev)
    {
        --field_index;
        fields[field_index] = record->field;
        if (sites)
            sites[field_index] = record->site;
        if (field_needs_cleanup_entry(record->field.type))
            cleanups[--cleanup_index] = field_index;
    }
    ALIA_ASSERT(field_index == 0 && cleanup_index == 0);
#if ALIA_DEVELOPMENT
    type->marker_count = markers ? recorder->marker_count : 0;
    type->markers = markers;
#endif
    if (markers)
    {
        uint32_t marker_index = recorder->marker_count;
        for (alia_substrate_marker_record const* record
             = recorder->last_marker;
             record;
             record = record->prev)
        {
            markers[--marker_index] = record->marker;
        }
        ALIA_ASSERT(marker_index == 0);
    }
    type->fields_recorded = true;
}

// Create a block type from what `recorder` recorded during discovery. A
// standalone type is allocated from `system`'s allocator. Other types are
// allocated for the table. The type and its arrays share one allocation. (If
// the type is dynamic, it starts with one reference, for the slot that it's
// about to be published in.)
alia_substrate_block_type*
create_discovered_type(
    alia_substrate_system* system,
    alia_substrate_type_recorder const* recorder,
    alia_substrate_site const& site,
    bool standalone,
    bool dynamic)
{
    bool const record_sites = ALIA_DEVELOPMENT != 0;
    size_t const fields_offset = alia::align_offset(
        sizeof(alia_substrate_block_type), alignof(alia_substrate_field));
    bool const record_markers = record_sites && recorder->marker_count != 0;
    size_t const sites_offset = alia::align_offset(
        fields_offset
            + sizeof(alia_substrate_field) * (recorder->field_count + 1),
        alignof(alia_substrate_site));
    size_t const markers_offset = alia::align_offset(
        sites_offset
            + (record_sites
                   ? sizeof(alia_substrate_site) * recorder->field_count
                   : 0),
        alignof(alia_substrate_marker));
    size_t const cleanups_offset = alia::align_offset(
        markers_offset
            + (record_markers
                   ? sizeof(alia_substrate_marker) * recorder->marker_count
                   : 0),
        alignof(uint32_t));
    size_t const total
        = cleanups_offset + sizeof(uint32_t) * recorder->cleanup_count;

    auto* const memory = static_cast<std::uint8_t*>(
        standalone ? system->allocator.alloc(
                         system->allocator.user_data,
                         total,
                         alignof(alia_substrate_block_type))
                   : type_alloc(total, alignof(alia_substrate_block_type)));
    auto* const type = new (memory) alia_substrate_block_type{
        .size = static_cast<uint32_t>(
            alia::align_offset(recorder->size, recorder->align)),
        .align = static_cast<uint32_t>(recorder->align),
        .id_count = recorder->field_count,
        .field_count = 0,
        .fields = nullptr,
        .cleanups = nullptr,
        .cleanup_count = 0,
        .fields_recorded = false,
        .standalone = standalone,
        .dynamic = dynamic,
        .allocation_size = static_cast<uint32_t>(total),
        .reference_count = dynamic ? 1u : 0u,
#if ALIA_DEVELOPMENT
        .field_sites = nullptr,
        .marker_count = 0,
        .markers = nullptr,
        .site = site,
        .branch_index = UINT32_MAX,
#endif
    };
    (void) site;
    fill_type_fields(
        type,
        recorder,
        reinterpret_cast<alia_substrate_field*>(memory + fields_offset),
        reinterpret_cast<uint32_t*>(memory + cleanups_offset),
        record_sites
            ? reinterpret_cast<alia_substrate_site*>(memory + sites_offset)
            : nullptr,
        record_markers
            ? reinterpret_cast<alia_substrate_marker*>(memory + markers_offset)
            : nullptr);
    return type;
}

// Give `type` (which was created with only its layout) the fields that
// `recorder` recorded while a block of it was traversed.
void
attach_recorded_fields(
    alia_substrate_block_type* type,
    alia_substrate_type_recorder const* recorder)
{
    bool const record_sites = ALIA_DEVELOPMENT != 0;
    auto* fields = static_cast<alia_substrate_field*>(type_alloc(
        (recorder->field_count + 1) * sizeof(alia_substrate_field),
        alignof(alia_substrate_field)));
    auto* cleanups = static_cast<uint32_t*>(type_alloc(
        (std::max) (recorder->cleanup_count, 1u) * sizeof(uint32_t),
        alignof(uint32_t)));
    alia_substrate_site* sites = nullptr;
    alia_substrate_marker* markers = nullptr;
    if (record_sites)
    {
        sites = static_cast<alia_substrate_site*>(type_alloc(
            (std::max) (recorder->field_count, 1u)
                * sizeof(alia_substrate_site),
            alignof(alia_substrate_site)));
        if (recorder->marker_count != 0)
        {
            markers = static_cast<alia_substrate_marker*>(type_alloc(
                recorder->marker_count * sizeof(alia_substrate_marker),
                alignof(alia_substrate_marker)));
        }
    }
    fill_type_fields(type, recorder, fields, cleanups, sites, markers);
}

alia_substrate_type_recorder*
new_recorder(alia_substrate_traversal& traversal)
{
    auto* recorder = static_cast<alia_substrate_type_recorder*>(alia_arena_ptr(
        &traversal.scratch,
        alia_arena_alloc_aligned(
            &traversal.scratch,
            sizeof(alia_substrate_type_recorder),
            alignof(alia_substrate_type_recorder))));
    *recorder = alia_substrate_type_recorder{
        .last = nullptr,
        .field_count = 0,
        .cleanup_count = 0,
        .last_marker = nullptr,
        .marker_count = 0,
        .size = sizeof(alia_substrate_block),
        .align = alignof(alia_substrate_block),
        .slot = nullptr,
        .standalone_type = nullptr,
        .next_discovered = nullptr};
    return recorder;
}

void
record_field(
    alia_substrate_traversal& traversal,
    alia_substrate_type_recorder* recorder,
    alia_substrate_field const& field,
    alia_substrate_site const& site,
    void* ptr)
{
    auto* record = static_cast<alia_substrate_field_record*>(alia_arena_ptr(
        &traversal.scratch,
        alia_arena_alloc_aligned(
            &traversal.scratch,
            sizeof(alia_substrate_field_record),
            alignof(alia_substrate_field_record))));
    *record = alia_substrate_field_record{
        .field = field, .site = site, .ptr = ptr, .prev = recorder->last};
    recorder->last = record;
    ++recorder->field_count;
    if (field_needs_cleanup_entry(field.type))
        ++recorder->cleanup_count;
}

#if ALIA_DEVELOPMENT

void
record_marker(
    alia_substrate_traversal& traversal,
    alia_substrate_type_recorder* recorder,
    alia_substrate_marker const& marker)
{
    auto* record = static_cast<alia_substrate_marker_record*>(alia_arena_ptr(
        &traversal.scratch,
        alia_arena_alloc_aligned(
            &traversal.scratch,
            sizeof(alia_substrate_marker_record),
            alignof(alia_substrate_marker_record))));
    *record = alia_substrate_marker_record{
        .marker = marker, .prev = recorder->last_marker};
    recorder->last_marker = record;
    ++recorder->marker_count;
}

#endif

// Get the site where the block that `block` describes begins. (Sites are only
// kept in development builds. Otherwise, it's empty.)
alia_substrate_site
block_site(alia_substrate_block_traversal_state const& block)
{
#if ALIA_DEVELOPMENT
    return block.site;
#else
    (void) block;
    return alia_substrate_site{};
#endif
}

// Get where each field of `type` is used, or null if that wasn't recorded
// (which it never is outside of development builds).
alia_substrate_site const*
type_field_sites(alia_substrate_block_type const* type)
{
#if ALIA_DEVELOPMENT
    return type->field_sites;
#else
    (void) type;
    return nullptr;
#endif
}

// MISUSE REPORTS

#if ALIA_DEVELOPMENT || ALIA_HARDENED

// Format `site` into `buffer` (at most `capacity` bytes, including the
// terminator).
void
format_site(char* buffer, size_t capacity, alia_substrate_site const& site)
{
    if (!site.file)
    {
        std::snprintf(buffer, capacity, "(unknown site)");
        return;
    }
    std::snprintf(
        buffer,
        capacity,
        "%s:%u%s%s%s",
        site.file,
        site.line,
        site.label ? " (" : "",
        site.label ? site.label : "",
        site.label ? ")" : "");
}

// advice for panics about a traversal that didn't match its block's type,
// which follows the description of the mismatch
constexpr char const* varying_content_advice
    = " Every traversal of a block has to use the same fields, so content "
      "that can vary belongs in a conditional or a keyed block. If the "
      "content itself is chosen at run time (e.g., through a function "
      "pointer), each choice needs a block type slot of its own.";

#if ALIA_HARDENED

// advice for panics about a block whose type isn't its slot's, which follows
// the description of the mismatch
constexpr char const* changed_content_advice
    = " A key has to stay with one block type slot, so if the content that it "
      "stands for can change, the key has to change with it (e.g., by pairing "
      "it with an ID of the content). Content that has no key can go in a "
      "keyed block (or a case of a switch) whose key is an ID of the "
      "content.";

#endif

// Panic because the block that `block` describes was misused. `problem`
// describes the misuse, and the block's site is appended to it, followed by
// `advice`.
[[noreturn]] void
report_block_misuse(
    alia_substrate_block_traversal_state const& block,
    char const* problem,
    char const* advice = "")
{
    static char message[1024];
    char formatted_block_site[256];
    format_site(
        formatted_block_site, sizeof(formatted_block_site), block_site(block));
    std::snprintf(
        message,
        sizeof(message),
        "%s - The block is at %s.%s",
        problem,
        formatted_block_site,
        advice);
    alia_panic_info const info{
        .reason = ALIA_PANIC_API_MISUSE,
        .subsystem = "substrate",
        .msg = message};
    alia_panic_now(&info);
}

// Panic because a conditional took a second branch or a switch entered a
// second case (at `site`) in one pass. `problem` says which, and `block` is
// the block of the first one, which is still open.
[[noreturn]] void
report_second_choice(
    alia_substrate_block_traversal_state const& block,
    char const* problem,
    alia_substrate_site const& site)
{
    char formatted_site[256];
    format_site(formatted_site, sizeof(formatted_site), site);
    char message[384];
    std::snprintf(
        message, sizeof(message), "%s, at %s", problem, formatted_site);
    report_block_misuse(block, message);
}

#endif

// IDENTITY VALIDATION

#if ALIA_DEVELOPMENT || ALIA_HARDENED

bool
same_string(char const* a, char const* b)
{
    if (a == b)
        return true;
    if (!a || !b)
        return false;
    return std::strcmp(a, b) == 0;
}

// Two field types match if they're the same static or if they're copies of one
// (e.g., a static in an inline function that was duplicated across DLLs).
// Types that only differ in their flags don't match, since a field's resets go
// by its recorded type, while its uses report them by the type that they pass.
// (So allowing them to differ would cause lifetime issues.)
bool
same_field_type(
    alia_substrate_field_type const* a, alia_substrate_field_type const* b)
{
    return a == b
        || (a->alignment == b->alignment && a->size == b->size
            && a->cleanup == b->cleanup && a->describe == b->describe
            && a->flags == b->flags && alia_module_equal(a->module, b->module)
            && same_string(a->name, b->name));
}

// Panic because the field at `index` in the block that `block` describes was
// used as a field of type `type` and size `size` at `site`, which doesn't
// match the block's type. `problem` describes the mismatch.
[[noreturn]] void
report_field_mismatch(
    alia_substrate_block_traversal_state const& block,
    uint32_t index,
    alia_substrate_field_type const* type,
    size_t size,
    alia_substrate_site const& site,
    char const* problem)
{
    static char message[1536];
    char formatted_block_site[256];
    char used_site[256];
    char recorded[512];
    format_site(
        formatted_block_site, sizeof(formatted_block_site), block_site(block));
    format_site(used_site, sizeof(used_site), site);
    if (block.cursor.fields[index].type)
    {
        alia_substrate_field const& field = block.cursor.fields[index];
        alia_substrate_site const* const sites = type_field_sites(block.type);
        char recorded_site[256];
        if (sites)
            format_site(recorded_site, sizeof(recorded_site), sites[index]);
        std::snprintf(
            recorded,
            sizeof(recorded),
            "a %s of %u bytes (flags 0x%x)%s%s",
            field.type->name ? field.type->name : "field",
            unsigned(field.size),
            unsigned(field.type->flags),
            sites ? " at " : "",
            sites ? recorded_site : "");
    }
    else
    {
        std::snprintf(recorded, sizeof(recorded), "no such field");
    }
    std::snprintf(
        message,
        sizeof(message),
        "%s - In the block at %s, field %u was used as a %s of %u bytes "
        "(flags 0x%x) at %s, but its type has %s.%s",
        problem,
        formatted_block_site,
        index,
        type->name ? type->name : "field",
        unsigned(size),
        unsigned(type->flags),
        used_site,
        recorded,
        varying_content_advice);
    alia_panic_info const info{
        .reason = ALIA_PANIC_API_MISUSE,
        .subsystem = "substrate",
        .msg = message};
    alia_panic_now(&info);
}

// Check a use of the field at `index` (as a field of type `type` and size
// `size`, at `site`) whose type or size isn't the one that the block's type
// records (which includes a use of the entry that ends the fields). Return if
// the use matches anyway (because it passes a copy of the recorded field
// type). Otherwise, panic.
ALIA_NEVER_INLINE void
check_field_mismatch(
    alia_substrate_block_traversal_state const& block,
    uint32_t index,
    alia_substrate_field_type const* type,
    size_t size,
    alia_substrate_site const& site)
{
    alia_substrate_field const& field = block.cursor.fields[index];
    if (!field.type)
    {
        report_field_mismatch(
            block,
            index,
            type,
            size,
            site,
            "A block used more fields than its type has");
    }
    if (field.size != size || !same_field_type(field.type, type))
    {
        report_field_mismatch(
            block,
            index,
            type,
            size,
            site,
            "A block's fields don't match its type");
    }
}

#endif

#if ALIA_DEVELOPMENT

// Two sites match if they're the same place in the code. An empty site
// matches anything, since it comes from code that doesn't record sites.
bool
same_site(alia_substrate_site const& a, alia_substrate_site const& b)
{
    if (!a.file || !b.file)
        return true;
    return a.line == b.line && a.column == b.column
        && same_string(a.file, b.file) && same_string(a.label, b.label);
}

// Check the site of a use of the field at `index` (as a field of type `type`
// and size `size`) against the block's type.
void
validate_site(
    alia_substrate_block_traversal_state const& block,
    uint32_t index,
    alia_substrate_field_type const* type,
    size_t size,
    alia_substrate_site const& site)
{
    alia_substrate_site const* const sites = block.type->field_sites;
    if (sites && !same_site(sites[index], site))
    {
        report_field_mismatch(
            block,
            index,
            type,
            size,
            site,
            "A block's fields don't match its type");
    }
}

// Two component markers match if they're the same kind of marker at the same
// place among the block's fields, and (for a beginning) if they're for the
// same component.
bool
same_marker(alia_substrate_marker const& a, alia_substrate_marker const& b)
{
    return a.begin == b.begin && a.field_index == b.field_index
        && same_site(a.site, b.site) && alia_module_equal(a.module, b.module);
}

// Format a description of `marker` into `buffer` (at most `capacity` bytes,
// including the terminator).
void
format_marker(
    char* buffer, size_t capacity, alia_substrate_marker const& marker)
{
    if (!marker.begin)
    {
        std::snprintf(
            buffer,
            capacity,
            "the end of a component before field %u",
            marker.field_index);
        return;
    }
    char site[256];
    format_site(site, sizeof(site), marker.site);
    std::snprintf(
        buffer,
        capacity,
        "the beginning of component %s%s%s at %s before field %u",
        marker.module ? marker.module->name : "",
        marker.module ? "/" : "",
        marker.site.label ? marker.site.label : "(unnamed)",
        site,
        marker.field_index);
}

// Panic because the block that `block` describes reached `marker` where its
// type has the marker at `index` (or no marker).
[[noreturn]] void
report_marker_mismatch(
    alia_substrate_block_traversal_state const& block,
    uint32_t index,
    alia_substrate_marker const& marker)
{
    static char message[1536];
    char formatted_block_site[256];
    char used[384];
    char recorded[384];
    format_site(
        formatted_block_site, sizeof(formatted_block_site), block_site(block));
    format_marker(used, sizeof(used), marker);
    if (index < block.type->marker_count)
        format_marker(recorded, sizeof(recorded), block.type->markers[index]);
    else
        std::snprintf(recorded, sizeof(recorded), "no such marker");
    std::snprintf(
        message,
        sizeof(message),
        "A block's component markers don't match its type - In the block at "
        "%s, marker %u was %s, but its type has %s.%s",
        formatted_block_site,
        index,
        used,
        recorded,
        varying_content_advice);
    alia_panic_info const info{
        .reason = ALIA_PANIC_API_MISUSE,
        .subsystem = "substrate",
        .msg = message};
    alia_panic_now(&info);
}

// Reach a component marker in the current block: the beginning of a
// component (at `site`, with `module`) if `begin` is set, or the end of the
// current one. A block whose fields are being recorded records it. Otherwise,
// it's checked against the block's type.
void
use_marker(
    alia_substrate_traversal& traversal,
    bool begin,
    alia_substrate_site const& site,
    alia_module const* module)
{
    alia_substrate_block_traversal_state& block = traversal.block;
    alia_substrate_marker const marker{
        .field_index = block.cursor.field_index,
        .begin = begin,
        .site = site,
        .module = module};
    if (!block.cursor.fields)
    {
        record_marker(traversal, block.recorder, marker);
        return;
    }
    uint32_t const index = block.marker_index++;
    if (index >= block.type->marker_count
        || !same_marker(block.type->markers[index], marker))
    {
        report_marker_mismatch(block, index, marker);
    }
}

#endif

// Use a field of type `type` and size `size` in a block whose fields are
// being recorded, because the block is being discovered or because its type
// only has its layout.
ALIA_NEVER_INLINE alia_substrate_field_use
use_recording_field(
    alia_substrate_traversal& traversal,
    alia_substrate_field_type const* type,
    size_t size,
    alia_substrate_site const& site)
{
    alia_substrate_block_traversal_state& block = traversal.block;
    alia_substrate_type_recorder* const recorder = block.recorder;
    ALIA_ASSERT(recorder);
    // A type that fixes its size has that size in every entry of a field
    // table, which is what lets inline uses of it skip comparing sizes. Only
    // fields that just hold their instance IDs are empty, so an empty field of
    // another type means that its type's size was left out.
    bool const variable = type->size == ALIA_SUBSTRATE_VARIABLE_SIZE;
    // Only plain data can go without a lifetime. A field without one is never
    // reported as new or cleaned up on destruction, so state might never be
    // initialized, and a field with a cleanup function would leak. (The
    // type's lifetime was probably left out by mistake.)
    bool const lacks_lifetime
        = !(type->flags & ALIA_SUBSTRATE_LIFETIME_BITS)
       && (type->cleanup
           || alia_substrate_role_of(type->flags)
                  == ALIA_SUBSTRATE_ROLE_STATE);
#if ALIA_HARDENED
    if (!variable && size != type->size)
    {
        report_block_misuse(
            block, "A use passed a size that its field type doesn't have");
    }
    if (size == ALIA_SUBSTRATE_VARIABLE_SIZE)
    {
        report_block_misuse(
            block, "A field type with a variable size was used without one");
    }
    if (size == 0 && !only_holds_id(type))
    {
        report_block_misuse(
            block, "A field type that isn't for instance IDs has no size");
    }
    if (lacks_lifetime)
    {
        report_block_misuse(
            block,
            "A field type that's state or has a cleanup function has no "
            "lifetime");
    }
#else
    ALIA_ASSERT(variable || size == type->size);
    ALIA_ASSERT(size != ALIA_SUBSTRATE_VARIABLE_SIZE);
    ALIA_ASSERT(size != 0 || only_holds_id(type));
    ALIA_ASSERT(!lacks_lifetime);
    (void) variable;
    (void) lacks_lifetime;
#endif
    size_t const alignment = type->alignment;
    size_t const offset = alia::align_offset(recorder->size, alignment);
    recorder->size = offset + size;
    recorder->align = (std::max) (alignment, recorder->align);
    void* ptr = nullptr;
    // the field's memory, if it has to be cleaned up separately
    void* discovered = nullptr;
    if (!block.type)
    {
        // A block that's being discovered has no memory of its own yet, so
        // each field gets its own scratch memory.
        if (size != 0)
        {
            ptr = scratch_alloc(&traversal.scratch, size, alignment);
            // Fields start out zeroed, as they do in real blocks.
            std::memset(ptr, 0, size);
        }
        discovered = ptr;
    }
    else
    {
        // The block's type only has its layout, so the fields that this
        // traversal records have to fit within its size and its number of
        // fields (which is how many instance IDs its blocks have).
#if ALIA_HARDENED
        if (recorder->size > block.type->size)
        {
            report_block_misuse(
                block, "A block used more memory than its type declares");
        }
        if (block.cursor.field_index >= block.type->id_count)
        {
            report_block_misuse(
                block, "A block used more fields than its type declares");
        }
#else
        ALIA_ASSERT(recorder->size <= block.type->size);
        ALIA_ASSERT(block.cursor.field_index < block.type->id_count);
#endif
        ptr = reinterpret_cast<std::uint8_t*>(block.cursor.block) + offset;
    }
    record_field(
        traversal,
        recorder,
        alia_substrate_field{
            .offset = static_cast<uint32_t>(offset),
            .size = static_cast<uint32_t>(size),
            .type = type},
        site,
        discovered);
    uint32_t const index = block.cursor.field_index++;
    return {
        ptr,
        alia_substrate_field_flags_t(block.cursor.bits & type->flags),
        alia_instance_id_at(block.cursor.id_base, index)};
}

// Use a field of type `type` and size `size` in the current block.
alia_substrate_field_use
use_field(
    alia_substrate_traversal& traversal,
    alia_substrate_field_type const* type,
    size_t size,
    alia_substrate_site const& site)
{
    alia_substrate_block_traversal_state& block = traversal.block;
    if (!block.cursor.fields) [[unlikely]]
        return use_recording_field(traversal, type, size, site);
    uint32_t const index = block.cursor.field_index++;
#if ALIA_DEVELOPMENT || ALIA_HARDENED
    // Each use has to match its field in the block's type. Otherwise, its
    // value would be read as the wrong type, or a cleanup would run on
    // memory that holds something else. (A use past the last field reaches
    // the entry that ends the fields, whose type is null.)
    if (block.cursor.fields[index].type != type
        || block.cursor.fields[index].size != size) [[unlikely]]
    {
        check_field_mismatch(block, index, type, size, site);
    }
#else
    ALIA_ASSERT(block.cursor.fields[index].type);
    (void) type;
    (void) size;
#endif
#if ALIA_DEVELOPMENT
    validate_site(block, index, type, size, site);
#else
    (void) site;
#endif
    return {
        reinterpret_cast<std::uint8_t*>(block.cursor.block)
            + block.cursor.fields[index].offset,
        alia_substrate_field_flags_t(block.cursor.bits & type->flags),
        alia_instance_id_at(block.cursor.id_base, index)};
}

// the bits of a block under discovery (one that's being discovered or a shadow
// block), whose fields are all new and discarded at the end of the pass
constexpr uint8_t discovery_block_bits
    = ALIA_SUBSTRATE_LIFETIME_BITS | ALIA_SUBSTRATE_CREATED
    | ALIA_SUBSTRATE_DISCOVERY;

// Begin a block. Exactly one of `slot` and `standalone_type` is non-null.
// `holder` says what holds the block (i.e., what `mount` is part of), and if
// that's a conditional, `branch_index` says which branch the block is.
void
begin_block(
    alia_kernel_context* ctx,
    alia_substrate_mount_point* mount,
    alia_substrate_block_holder holder,
    uint16_t branch_index,
    alia_substrate_block_type_slot* slot,
    alia_substrate_block_type** standalone_type,
    alia_substrate_site const& site)
{
    auto& parent_scope
        = alia::stack_push<alia_substrate_block_traversal_state>(ctx);

    auto& traversal = *alia_ctx_substrate(ctx);
    parent_scope = traversal.block;
    // Everything under a block that's being discovered is traversed in
    // discovery mode too, since the pass discards all of it.
    bool const under_discovery
        = (parent_scope.cursor.bits & ALIA_SUBSTRATE_DISCOVERY) != 0;
    alia_substrate_block_traversal_state& block = traversal.block;
    block.parent = &parent_scope;
    block.cursor.fields = nullptr;
    block.cursor.field_index = 0;
    block.cursor.holder = uint8_t(holder);
    block.cursor.branch_index = branch_index;
    block.recorder = nullptr;
    block.mount = mount;
#if ALIA_DEVELOPMENT
    block.site = site;
    block.component_depth = 0;
    block.marker_index = 0;
#else
    (void) site;
#endif

    alia_substrate_block_type* type = nullptr;
    uint32_t index = 0;
    if (slot)
    {
        index = load_slot(slot);
#if ALIA_HARDENED
        if (index == ALIA_SUBSTRATE_DESTROYED_SLOT_INDEX) [[unlikely]]
            report_block_misuse(block, "A block began with a destroyed slot");
#endif
        if (index != 0)
            type = lookup_block_type(index);
    }
    else
    {
        type = *standalone_type;
        index = ALIA_SUBSTRATE_STANDALONE_TYPE_INDEX;
    }
#if ALIA_HARDENED
    // A mount point that holds a block of a different type would have its
    // block's memory misread. (If the slot hasn't been discovered, then the
    // block can't be of its type.)
    if (mount->block && block_type_of(mount->block) != type) [[unlikely]]
    {
        report_block_misuse(
            block,
            "A mount point holds a block of a different type",
            changed_content_advice);
    }
#else
    ALIA_ASSERT(!mount->block || block_type_of(mount->block) == type);
#endif

    if (!type)
    {
        // Discovery is only allowed on refresh passes, since it makes the
        // pass incomplete. A block that appears on another pass means that
        // the UI's structure changed without a refresh, which development
        // builds report. Otherwise, it's still traversed in discovery mode
        // (since its content has to run), but a refresh is requested instead.
        if (alia_is_refresh_pass(ctx))
        {
            alia::as_refresh_event(*ctx).incomplete = true;
        }
        else
        {
#if ALIA_DEVELOPMENT
            report_block_misuse(
                block, "A block was discovered outside of a refresh pass");
#endif
            if (alia_kernel* kernel = alia_ctx_object(ctx))
                alia_kernel_mark_dirty(kernel);
        }
        block.cursor.block = new (alia_arena_ptr(
            &traversal.scratch,
            alia_arena_alloc_aligned(
                &traversal.scratch,
                sizeof(alia_substrate_block),
                alignof(alia_substrate_block)))) alia_substrate_block{
            .id_base = {traversal.next_discovery_id},
            .type_bits = 0,
            .log_entry = 0};
        block.cursor.id_base = block.cursor.block->id_base;
        traversal.next_discovery_id += discovery_id_stride;
        block.type = nullptr;
        block.recorder = new_recorder(traversal);
        block.recorder->slot = slot;
        block.recorder->standalone_type = standalone_type;
        block.cursor.bits = discovery_block_bits;
        return;
    }

    block.type = type;
    if (under_discovery)
    {
        // A block of a known type that's nested in a block that's being
        // discovered is a shadow block. Its fields are fresh, as a new block's
        // are, but it's in scratch memory, and its instance IDs come from the
        // discovery range, so the pass leaves no trace of it. Its fields are
        // cleaned up at the end of the pass, with the discovered field that
        // holds it (or the shadow block that does). (Its mount point is always
        // empty, since the mount point is in memory that's as fresh.)
        ALIA_ASSERT(mount->block == nullptr);
        alia_substrate_block* fresh = block_place(
            scratch_alloc(
                &traversal.scratch,
                block_allocation_size(type),
                block_allocation_align(type)),
            type,
            index,
            {traversal.next_discovery_id});
        traversal.next_discovery_id += discovery_id_stride;
        mount->block = fresh;
        block.cursor.bits = discovery_block_bits;
    }
    else if (mount->block == nullptr)
    {
        // Only refresh passes decide what the UI consists of (see "Only
        // refresh passes make lifecycle decisions" in
        // docs/design/substrate.md).
#if ALIA_DEVELOPMENT
        if (!alia_is_refresh_pass(ctx))
        {
            report_block_misuse(
                block, "A block was created outside of a refresh pass");
        }
#endif
        alia_general_allocator const& allocator = traversal.system->allocator;
        // Allocate an instance ID for each of the block's fields. (A type
        // without fields leaves `id_base` as `ALIA_INSTANCE_ID_NONE`.)
        alia_instance_id id_base = ALIA_INSTANCE_ID_NONE;
        if (type->id_count != 0)
        {
            ALIA_ASSERT(traversal.system->instance_ids);
            id_base = alia_instance_id_alloc_range(
                traversal.system->instance_ids, type->id_count);
        }
        alia_substrate_block* fresh = block_place(
            allocator.alloc(
                allocator.user_data,
                block_allocation_size(type),
                block_allocation_align(type)),
            type,
            index,
            id_base);
        mount->block = fresh;
        block.cursor.bits
            = ALIA_SUBSTRATE_LIFETIME_BITS | ALIA_SUBSTRATE_CREATED;
    }
    else
    {
        // The block's bits report what happened to it since its last
        // traversal, which is usually nothing.
        block.cursor.bits = 0;
        uint32_t const recorded = mount->block->type_bits
                                & (ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT
                                   | ALIA_SUBSTRATE_BLOCK_CACHE_CLEARED_BIT);
        if (recorded != 0) [[unlikely]]
        {
            // The block's caches were cleared, on their own or by deactivating
            // the block.
            block.cursor.bits
                = ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_CACHE_CLEARED;
            // Traversing an inactive block reactivates it.
            if (recorded & ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT)
            {
#if ALIA_DEVELOPMENT
                if (!alia_is_refresh_pass(ctx))
                {
                    report_block_misuse(
                        block,
                        "A block was reactivated outside of a refresh pass");
                }
#endif
                retract_deactivation(
                    traversal.system->deactivation_log, mount->block);
                block.cursor.bits |= ALIA_SUBSTRATE_LIFETIME_ACTIVATION
                                   | ALIA_SUBSTRATE_REACTIVATED;
            }
            // A traversal that begins a block uses all of its fields (since
            // no pass is abandoned partway), so they all see these bits.
            mount->block->type_bits &= ~(
                ALIA_SUBSTRATE_BLOCK_INACTIVE_BIT
                | ALIA_SUBSTRATE_BLOCK_MODIFIED_BIT
                | ALIA_SUBSTRATE_BLOCK_CACHE_CLEARED_BIT);
        }
    }
    block.cursor.block = mount->block;
    block.cursor.id_base = mount->block->id_base;
    // A type that only has its layout gets its fields from the first block
    // of it that's traversed to its end. Until then, its blocks record them.
    if (type->fields_recorded)
        block.cursor.fields = type->fields;
    else
        block.recorder = new_recorder(traversal);
}

alia_id_pair*
scratch_alloc_pair(alia_bump_allocator* scratch)
{
    return static_cast<alia_id_pair*>(alia_arena_ptr(
        scratch,
        alia_arena_alloc_aligned(
            scratch, sizeof(alia_id_pair), alignof(alia_id_pair))));
}

alia_id_view
fold_id_segments(
    alia_bump_allocator* scratch, alia_id_view const* segments, size_t count)
{
    ALIA_ASSERT(count > 0);
    alia_id_view acc = segments[count - 1];
    for (size_t i = count - 1; i > 0; --i)
    {
        acc = alia_id_make_pair(
            scratch_alloc_pair(scratch), acc, segments[i - 1]);
    }
    return acc;
}

// Determine whether `state` actually contains a block. At the start of the
// traversal, the block state is all zeroes. The root block's `parent` points
// to that state, so this is testing that we are still haven't gotten back to
// the beginning of the traversal yet.
bool
is_block(alia_substrate_block_traversal_state const* state)
{
    return state != nullptr && state->cursor.block != nullptr;
}

// Determine whether the block of `state` owns the instance ID `id`.
bool
owns_id(alia_substrate_block_traversal_state const* state, uint64_t id)
{
    uint64_t const base = state->cursor.id_base.value;
    return id >= base && id - base < state->type->id_count;
}

// Count the blocks in the traversal from the root to `block`, which is the
// most segments that a path to an object in `block` can have, apart from
// the object's offset.
size_t
count_path_blocks(alia_substrate_block_traversal_state const* block)
{
    size_t count = 0;
    for (auto const* state = block; is_block(state->parent);
         state = state->parent)
    {
        ++count;
    }
    return count;
}

// Get the segment of a path that says where `state`'s block is within its
// parent, and advance `state` to the state of the block that the path
// continues from. That's usually the parent, but a keyed block's path goes
// through the field that's its key space, so that it doesn't depend on which
// scope owns the block. (See "Path IDs" in `docs/design/ids_and_routing.md`.)
alia_id_view
block_path_segment(
    alia_bump_allocator* scratch,
    alia_substrate_block_traversal_state const*& state)
{
    alia_substrate_block_traversal_state const* const parent = state->parent;
    // the index of the parent's field that holds the block (Nothing in the
    // parent is used between that field and the block.)
    uint64_t const field = parent->cursor.field_index - 1;
    switch (alia_substrate_block_holder(state->cursor.holder))
    {
        case alia_substrate_block_holder::mount_point:
        default:
            state = parent;
            return alia_id_make_u64(field);
        case alia_substrate_block_holder::branch: {
            uint32_t const index = state->cursor.branch_index;
            state = parent;
            return alia_id_make_pair(
                scratch_alloc_pair(scratch),
                alia_id_make_u64(field),
                alia_id_make_u32(index));
        }
        case alia_substrate_block_holder::switch_case: {
            // The case's mount point is the start of its switch's record.
            auto const* record
                = reinterpret_cast<alia_substrate_switch_record const*>(
                    state->mount);
            state = parent;
            return alia_id_make_pair(
                scratch_alloc_pair(scratch),
                alia_id_make_u64(field),
                record->key.view);
        }
        case alia_substrate_block_holder::key_scope: {
            // The keyed block's mount point is the start of its entry.
            auto const* entry
                = reinterpret_cast<alia_substrate_store_entry const*>(
                    state->mount);
            // The space is the ID of a field in a block that encloses the
            // scope, so it's on the traversal stack.
            uint64_t const space = entry->space.value;
            alia_substrate_block_traversal_state const* table = parent;
            while (!owns_id(table, space))
            {
                table = table->parent;
                ALIA_ASSERT(is_block(table));
            }
            state = table;
            alia_id_view space_segment
                = alia_id_make_u64(space - table->cursor.id_base.value);
            // Blocks that share a key still need paths of their own. (The
            // occurrence goes with the space so that the result can't match
            // the path of another key.)
            if (entry->occurrence != 0)
            {
                space_segment = alia_id_make_pair(
                    scratch_alloc_pair(scratch),
                    space_segment,
                    alia_id_make_u32(entry->occurrence));
            }
            return alia_id_make_pair(
                scratch_alloc_pair(scratch),
                space_segment,
                alia::block_store_entry_key(entry));
        }
    }
}

// Build the segments of the path to `object`, which is in `block`, from the
// object's offset in its block to the root. Return them, and set `*out_count`
// to how many there are.
alia_id_view*
push_path_segments_for_object(
    alia_kernel_context* ctx,
    void* object,
    alia_substrate_block_traversal_state const* block,
    size_t* out_count)
{
    alia_bump_allocator* scratch = &alia_ctx_substrate(ctx)->scratch;
    size_t const capacity = 1 + count_path_blocks(block);
    alia_id_view* segments = static_cast<alia_id_view*>(alia_arena_ptr(
        scratch,
        alia_arena_alloc_aligned(
            scratch, capacity * sizeof(alia_id_view), alignof(alia_id_view))));

    size_t count = 0;
    segments[count++] = alia_id_make_u64(
        static_cast<uint64_t>(
            static_cast<std::uint8_t*>(object)
            - static_cast<std::uint8_t*>(
                static_cast<void*>(block->cursor.block))));

    alia_substrate_block_traversal_state const* state = block;
    while (is_block(state->parent))
        segments[count++] = block_path_segment(scratch, state);

    ALIA_ASSERT(count <= capacity);
    *out_count = count;
    return segments;
}

// KEY SCOPES

// Remove `entry` from the list of the scope that owns it.
void
unlink_key_entry(alia_substrate_store_entry* entry)
{
    alia_substrate_key_scope_record* scope = entry->scope;
    ALIA_ASSERT(scope);
    if (entry->prev)
        entry->prev->next = entry->next;
    else
        scope->first = entry->next;
    if (entry->next)
        entry->next->prev = entry->prev;
    else
        scope->last = entry->prev;
    --scope->count;
    entry->scope = nullptr;
    entry->prev = nullptr;
    entry->next = nullptr;
}

// Make `scope` the owner of `entry` (which isn't in any scope's list), and
// put it after `scope`'s cursor (or first, if the scope has no cursor).
void
link_key_entry(
    alia_substrate_key_scope const& scope, alia_substrate_store_entry* entry)
{
    ALIA_ASSERT(!entry->scope);
    alia_substrate_key_scope_record* const record = scope.record;
    alia_substrate_store_entry* const prev = scope.cursor;
    alia_substrate_store_entry* const next = prev ? prev->next : record->first;
    entry->prev = prev;
    entry->next = next;
    if (prev)
        prev->next = entry;
    else
        record->first = entry;
    if (next)
        next->prev = entry;
    else
        record->last = entry;
    ++record->count;
    entry->scope = record;
}

// `entries_to_destroy` is a list of entries that are detached from everything
// else and waiting to be destroyed. It's linked through the entries' own
// `next` pointers, which detached entries don't otherwise use.
struct entries_to_destroy
{
    alia_substrate_store_entry* first = nullptr;
    alia_substrate_store_entry* last = nullptr;
};

// Add `entry` (which is detached) to the end of `to_destroy`.
void
add_entry_to_destroy(
    entries_to_destroy& to_destroy, alia_substrate_store_entry* entry)
{
    ALIA_ASSERT(!entry->scope && !entry->owner);
    entry->prev = nullptr;
    entry->next = nullptr;
    if (to_destroy.last)
        to_destroy.last->next = entry;
    else
        to_destroy.first = entry;
    to_destroy.last = entry;
}

// Take the entries of `scope`'s list from `first` on out of the list (and,
// unless the scope is transient, out of the store's index), and add them to
// `to_destroy`, so that they can be destroyed once nothing else refers to
// them.
void
detach_key_entries(
    alia_substrate_system* system,
    alia_substrate_key_scope_record* scope,
    alia_substrate_store_entry* first,
    entries_to_destroy& to_destroy)
{
    while (first)
    {
        alia_substrate_store_entry* next = first->next;
        unlink_key_entry(first);
        if (!scope->transient)
            alia::block_store_remove_entry(system, first);
        add_entry_to_destroy(to_destroy, first);
        first = next;
    }
}

// Destroy the blocks of the entries in `to_destroy`, and free the entries
// (unless they're `transient`, in which case they're in scratch memory).
// The entries must already be detached, since destroying a block can destroy
// scopes that are nested in it, which detach their own entries.
void
destroy_key_entries(
    alia_substrate_system* system,
    entries_to_destroy const& to_destroy,
    bool transient)
{
    alia_substrate_store_entry* entry = to_destroy.first;
    while (entry)
    {
        alia_substrate_store_entry* next = entry->next;
        alia::substrate_reset_mount_point(system, &entry->mount);
        if (!transient)
            alia::block_store_free_entry(system, entry);
        entry = next;
    }
}

// Add `scope` to the system's sweep list, since the refresh that's
// traversing it didn't visit the entries after `last_visited` (or any of
// them, if it's null).
void
add_to_sweep_list(
    alia_substrate_system* system,
    alia_substrate_key_scope_record* scope,
    alia_substrate_store_entry* last_visited)
{
    alia_substrate_sweep_list& list = system->sweep_list;
    reserve_list_item(
        system->allocator, list.items, list.count, list.capacity);
    scope->sweep_index = list.count;
    scope->sweep_pass = list.pass;
    list.items[list.count++] = alia_substrate_sweep_item{
        .scope = scope, .last_visited = last_visited};
}

// Take `scope` out of the system's sweep list, if it's there, since it's
// being destroyed.
void
remove_from_sweep_list(
    alia_substrate_system* system,
    alia_substrate_key_scope_record const* scope)
{
    alia_substrate_sweep_list& list = system->sweep_list;
    if (scope->sweep_index < list.count && scope->sweep_pass == list.pass
        && list.items[scope->sweep_index].scope == scope)
    {
        list.items[scope->sweep_index].scope = nullptr;
    }
}

// A scope holds modified state if any of its active entries' blocks does or if
// it retains a block that does.
bool
key_scope_cleanup(
    alia_substrate_system* system,
    void* ptr,
    alia_substrate_field_flags_t bits)
{
    auto* scope = static_cast<alia_substrate_key_scope_record*>(ptr);
    if (bits & ALIA_SUBSTRATE_LIFETIME_BLOCK)
    {
        // A scope's entries (active and retained) die with it.
        remove_from_sweep_list(system, scope);
        bool const transient = scope->transient;
        entries_to_destroy to_destroy;
        detach_key_entries(system, scope, scope->first, to_destroy);
        if (!transient)
            alia::block_store_destroy_owner(system, scope);
        destroy_key_entries(system, to_destroy, transient);
        return false;
    }
    if (bits & ALIA_SUBSTRATE_DEACTIVATED)
    {
        bool modified = false;
        for (alia_substrate_store_entry* entry = scope->first; entry;
             entry = entry->next)
        {
            if (entry->mount.block)
                modified |= block_deactivate(system, entry->mount.block);
        }
        return modified || alia::block_store_owner_is_modified(system, scope);
    }
    // Otherwise, the scope's caches are being cleared, which doesn't reach the
    // blocks that it retains.
    for (alia_substrate_store_entry* entry = scope->first; entry;
         entry = entry->next)
    {
        if (entry->mount.block)
            block_clear_cache(system, entry->mount.block);
    }
    return false;
}

// Add an entry to `scope`, which is under discovery, and return it. The
// entry is in the traversal's scratch memory, and nothing indexes it, so the
// scope never touches the entries of other scopes, and its blocks are
// destroyed with it when the pass finishes. (A key that's moving into the
// scope stays with its owner until the scope is real.)
alia_substrate_store_entry*
add_transient_entry(
    alia_substrate_traversal& traversal, alia_substrate_key_scope& scope)
{
    auto* entry = new (alia_arena_ptr(
        &traversal.scratch,
        alia_arena_alloc_aligned(
            &traversal.scratch,
            sizeof(alia_substrate_store_entry),
            alignof(alia_substrate_store_entry)))) alia_substrate_store_entry{
        .mount = {.block = nullptr},
        .space = scope.record->space,
        .hash = 0,
        .deleted = false,
        .set_aside = false,
        .policy = 0,
        .occurrence = 0,
        .scope = nullptr,
        .owner = nullptr,
        .prev = nullptr,
        .next = nullptr,
        .last_pass = traversal.pass};
    link_key_entry(scope, entry);
    scope.cursor = entry;
    return entry;
}

#if !ALIA_DEVELOPMENT

// Find an entry for `key` under `space` that the current pass hasn't visited,
// given that it already visited the entry for the key's first occurrence. If
// there isn't one, add one. (This tries the occurrences in order, so a pass
// that visits a key `n` times can take time proportional to `n` squared.
// However, once they're all in a scope's list, prediction finds them.)
ALIA_NEVER_INLINE alia_substrate_store_entry*
resolve_repeated_key(
    alia_substrate_traversal const& traversal,
    alia_instance_id space,
    alia_id_view key)
{
    for (uint32_t occurrence = 1;; ++occurrence)
    {
        alia_substrate_store_entry* entry = alia::block_store_find_entry(
            traversal.system, space, key, occurrence);
        if (!entry)
        {
            return alia::block_store_add_entry(
                traversal.system, space, key, occurrence);
        }
        if (entry->last_pass != traversal.pass)
            return entry;
    }
}

#endif

// Find (or create) the entry for `key` in `scope`'s key space, and record
// that `scope` visited it.
alia_substrate_store_entry*
resolve_key_entry(
    alia_kernel_context* ctx,
    alia_substrate_key_scope& scope,
    alia_id_view key)
{
    alia_substrate_traversal& traversal = *alia_ctx_substrate(ctx);
    alia_substrate_key_scope_record* const record = scope.record;
    if (record->transient)
        return add_transient_entry(traversal, scope);

    // The scope's list is in last-visited order, so the entry after the
    // cursor is the one that's expected next.
    alia_substrate_store_entry* const predicted
        = scope.cursor ? scope.cursor->next : record->first;
    bool is_predicted
        = predicted
       && alia_id_equal_inline(alia::block_store_entry_key(predicted), key);
    alia_substrate_store_entry* entry
        = is_predicted ? predicted
                       : alia::block_store_find_entry(
                             traversal.system, record->space, key);

    // If the key was already visited in this pass, using its entry again would
    // traverse its block twice (or, if it's open, enter it again), and moving
    // the entry could leave the cursor of an enclosing scope in the wrong
    // list. Development builds report the key. Other builds give each repeated
    // visit an entry (and so a block) of its own, since keys often come from
    // the application's data, and a duplicate there shouldn't be fatal.
    if (entry && entry->last_pass == traversal.pass) [[unlikely]]
    {
#if ALIA_DEVELOPMENT
        report_block_misuse(
            traversal.block,
            "A key was visited twice in one pass (in any scope of its key "
            "space)");
#else
        entry = resolve_repeated_key(traversal, record->space, key);
        is_predicted = false;
#endif
    }

    if (!is_predicted)
    {
        if (!entry)
        {
            entry = alia::block_store_add_entry(
                traversal.system, record->space, key);
        }
        if (entry->owner)
        {
            // The entry was retained, so it comes back to an active scope
            // (this one), and its block is reactivated when it begins. A pass
            // that isn't a refresh can only get here by misusing the API,
            // which development builds report when the block begins.
            alia::block_store_detach_entry(traversal.system, entry);
            link_key_entry(scope, entry);
        }
        // Only refresh passes decide which scope owns an entry and the order
        // of a scope's entries. A new entry needs an owner regardless.
        else if (alia_is_refresh_pass(ctx) || !entry->scope)
        {
            if (entry->scope)
                unlink_key_entry(entry);
            link_key_entry(scope, entry);
        }
    }

    entry->last_pass = traversal.pass;
    if (entry->scope == record)
        scope.cursor = entry;
    return entry;
}

// Destroy the entries of `scope`'s list from `first` on (which the most
// recent refresh didn't visit), except for the ones that its policy retains.
// Those are deactivated and retained in the block store.
void
sweep_key_scope(
    alia_substrate_system* system,
    alia_substrate_key_scope_record* scope,
    alia_substrate_store_entry* first)
{
    entries_to_destroy to_destroy;
    while (first)
    {
        alia_substrate_store_entry* next = first->next;
        unlink_key_entry(first);
        alia_substrate_block* block = first->mount.block;
        bool retain = false;
        if (block && !first->deleted)
        {
            switch (scope->policy)
            {
                case ALIA_SUBSTRATE_RETAIN_NONE:
                    break;
                case ALIA_SUBSTRATE_RETAIN_MODIFIED:
                    retain = block_deactivate(system, block);
                    break;
                case ALIA_SUBSTRATE_RETAIN_ALL:
                    block_deactivate(system, block);
                    retain = true;
                    break;
            }
        }
        if (retain)
        {
            alia::block_store_retain_entry(system, scope, first);
        }
        else
        {
            alia::block_store_remove_entry(system, first);
            add_entry_to_destroy(to_destroy, first);
        }
        first = next;
    }
    destroy_key_entries(system, to_destroy, false);
}

// WALKING

// Panic if `system` is being traversed, since it can only be walked between
// passes.
void
check_walk_allowed(alia_substrate_system const* system)
{
    ALIA_ASSERT(system);
#if ALIA_DEVELOPMENT
    if (system->traversing)
    {
        alia_panic_info const info{
            .reason = ALIA_PANIC_API_MISUSE,
            .subsystem = "substrate",
            .msg = "A substrate was walked while a pass was traversing it"};
        alia_panic_now(&info);
    }
#endif
}

// Get the number of child blocks held by a field of type `type` whose value
// is at `value`.
uint32_t
field_child_count(
    alia_substrate_system const* system,
    alia_substrate_field_type const* type,
    void const* value)
{
    // A switch's record begins with the mount point of its current case, like
    // a conditional's.
    if (type == &alia_substrate_conditional_field_type
        || type == &alia_substrate_switch_field_type)
    {
        alia_substrate_store_owner const* header
            = alia::block_store_find_owner(system, value);
        return (static_cast<alia_substrate_mount_point const*>(value)->block
                    ? 1u
                    : 0u)
             + (header ? header->count : 0u);
    }
    if (type == &mount_point_field_type)
    {
        return static_cast<alia_substrate_mount_point const*>(value)->block
                 ? 1u
                 : 0u;
    }
    if (type == &key_scope_field_type)
    {
        alia_substrate_store_owner const* header
            = alia::block_store_find_owner(system, value);
        return static_cast<alia_substrate_key_scope_record const*>(value)
                   ->count
             + (header ? header->count : 0u);
    }
    return 0;
}

// Get the kind of a field of type `type`.
alia_substrate_field_kind
field_kind(alia_substrate_field_type const* type)
{
    if (only_holds_id(type))
        return ALIA_SUBSTRATE_FIELD_INSTANCE_ID;
    if (type == &mount_point_field_type)
        return ALIA_SUBSTRATE_FIELD_MOUNT_POINT;
    if (type == &key_scope_field_type)
        return ALIA_SUBSTRATE_FIELD_KEY_SCOPE;
    if (type == &alia_substrate_conditional_field_type)
        return ALIA_SUBSTRATE_FIELD_CONDITIONAL;
    if (type == &alia_substrate_switch_field_type)
        return ALIA_SUBSTRATE_FIELD_SWITCH;
    return ALIA_SUBSTRATE_FIELD_DATA;
}

// CONDITIONALS

// Get the key that a branch of type index `type_index` is under in the block
// store while its conditional isn't taking it. (A conditional tells its
// branches apart by their types, so their indices aren't needed.)
alia_id_view
branch_key(uint32_t type_index)
{
    return alia_id_make_u32(type_index);
}

// Set aside the current branch of `cond`, which it stopped taking, and empty
// its mount point.
void
set_branch_aside(
    alia_substrate_system* system, alia_substrate_conditional& cond)
{
    alia_substrate_block* block = cond.mount->block;
    cond.mount->block = nullptr;
    set_block_aside(
        system,
        cond.mount,
        cond.id,
        branch_key(block_type_index(block)),
        cond.policy,
        block);
}

// SWITCHES

// Set aside the current case of `sw`, which it stopped entering, and empty its
// record.
void
set_case_aside(alia_substrate_system* system, alia_substrate_switch& sw)
{
    alia_substrate_switch_record* record = sw.record;
    alia_substrate_block* block = record->mount.block;
    record->mount.block = nullptr;
    set_block_aside(system, record, sw.id, record->key.view, sw.policy, block);
    release_switch_key(system, record);
}

#if ALIA_DEVELOPMENT

// Record that blocks of `type` are branch `index` of a conditional, and report
// it if they were another branch before, since conditionals tell their
// branches apart by their types. `block` is the block that holds the
// conditional.
void
check_branch_index(
    alia_substrate_block_traversal_state const& block,
    alia_substrate_block_type* type,
    uint16_t index)
{
    uint32_t recorded = UINT32_MAX;
    if (!type->branch_index.compare_exchange_strong(
            recorded, index, std::memory_order_relaxed)
        && recorded != index)
    {
        report_block_misuse(
            block,
            "Two branches of a conditional with different indices share a "
            "block type slot");
    }
}

#endif

} // namespace

// (This is defined here, after the anonymous namespace, so that it's
// exported. Its cleanup function is above.)
alia_substrate_field_type const alia_substrate_conditional_field_type = {
    .alignment = alignof(alia_substrate_mount_point),
    .size = sizeof(alia_substrate_mount_point),
    .cleanup = conditional_cleanup,
    .module = &alia_core_module,
    .name = "substrate_conditional",
    .describe = nullptr,
    .flags = structure_flags | ALIA_SUBSTRATE_USES_ID,
    .doc
    = "holds a conditional's current branch and the branches that it "
      "retains"};

alia_substrate_field_type const alia_substrate_switch_field_type = {
    .alignment = alignof(alia_substrate_switch_record),
    .size = sizeof(alia_substrate_switch_record),
    .cleanup = switch_cleanup,
    .module = &alia_core_module,
    .name = "substrate_switch",
    .describe = nullptr,
    .flags = structure_flags | ALIA_SUBSTRATE_USES_ID,
    .doc
    = "holds a switch's current case and its key, along with the cases "
      "that it retains"};

namespace alia {

void
substrate_system_init(
    alia_substrate_system& system,
    alia_general_allocator allocator,
    alia_instance_id_pool* instance_ids)
{
    ALIA_ASSERT(instance_ids);
    memset(&system, 0, sizeof(system));
    system.allocator = allocator;
    system.instance_ids = instance_ids;
    resize_log(
        system.allocator,
        system.deactivation_log,
        default_deactivation_log_capacity);
}

void
substrate_system_destroy(alia_substrate_system& system)
{
    substrate_system_reset(system);
    block_store_destroy(&system);
    free_list_storage(
        system.allocator, system.sweep_list.items, system.sweep_list.capacity);
    free_list_storage(
        system.allocator,
        system.set_aside_list.owners,
        system.set_aside_list.capacity);
    free_log_storage(system.allocator, system.deactivation_log);
}

void
substrate_system_reset(alia_substrate_system& system)
{
    if (system.root_mount.block)
    {
        block_destroy(&system, system.root_mount.block);
        system.root_mount.block = nullptr;
    }
    // Every conditional and switch is gone, along with what it set aside.
    system.set_aside_list.count = 0;
    // The root's type goes too, since whatever runs next may be different.
    alia_substrate_release_block_type(&system, system.root_type);
    system.root_type = nullptr;
}

void
substrate_traversal_init(
    alia_substrate_traversal& traversal,
    alia_substrate_system& system,
    alia_bump_allocator* scratch,
    bool refresh)
{
    memset(&traversal, 0, sizeof(traversal));
    traversal.system = &system;
    system.traversing = true;
    traversal.scratch = *scratch;
    traversal.pass = ++system.pass_serial;
    traversal.next_discovery_id = first_discovery_id;
    // Only the most recent traversal's sweep list can be swept, and only if
    // it's a refresh.
    alia_substrate_sweep_list& list = system.sweep_list;
    list.count = 0;
    list.pass = traversal.pass;
    list.state = refresh ? ALIA_SUBSTRATE_SWEEP_COLLECTING
                         : ALIA_SUBSTRATE_SWEEP_NONE;
}

void
substrate_traversal_finish(alia_substrate_traversal& traversal)
{
    // If this traversal is a refresh, it filled the sweep list, and the list
    // can be swept only if the refresh is complete, which it is if it didn't
    // discover anything. (The list belongs to the most recent traversal, so
    // if another one began before this one finished, it's that one's now.)
    alia_substrate_sweep_list& list = traversal.system->sweep_list;
    if (list.state == ALIA_SUBSTRATE_SWEEP_COLLECTING
        && list.pass == traversal.pass)
    {
        list.state = traversal.discovered ? ALIA_SUBSTRATE_SWEEP_INCOMPLETE
                                          : ALIA_SUBSTRATE_SWEEP_READY;
    }
    // The fields of discovered blocks are cleaned up here rather than when
    // their blocks end, since other code may refer to them until the end of
    // the pass (e.g., layout nodes that borrow a text block).
    for (alia_substrate_type_recorder* recorder = traversal.discovered;
         recorder;
         recorder = recorder->next_discovered)
    {
        for (alia_substrate_field_record* record = recorder->last; record;
             record = record->prev)
        {
            alia_substrate_field_type const* type = record->field.type;
            alia_substrate_field_flags_t const bits
                = destruction_bits & type->flags;
            if (type->cleanup && record->ptr && bits != 0)
                type->cleanup(traversal.system, record->ptr, bits);
        }
    }
    traversal.discovered = nullptr;
    traversal.system->traversing = false;
}

void
substrate_reset_mount_point(
    alia_substrate_system* system, alia_substrate_mount_point* mount)
{
    if (mount->block)
    {
        block_destroy(system, mount->block);
        mount->block = nullptr;
    }
}

void
substrate_destroy_block(
    alia_substrate_system* system, alia_substrate_block* block)
{
    block_destroy(system, block);
}

uint32_t
substrate_create_block_type(size_t size, size_t align, uint32_t max_fields)
{
    ALIA_ASSERT(size >= sizeof(alia_substrate_block));
    ALIA_ASSERT(size <= UINT32_MAX);
    auto* type = new (type_alloc(
        sizeof(alia_substrate_block_type),
        alignof(alia_substrate_block_type))) alia_substrate_block_type{
        .size = static_cast<uint32_t>(size),
        .align = static_cast<uint32_t>(
            (std::max) (align, alignof(alia_substrate_block))),
        .id_count = max_fields,
        .field_count = 0,
        .fields = nullptr,
        .cleanups = nullptr,
        .cleanup_count = 0,
        .fields_recorded = false,
        .standalone = false,
        .dynamic = false,
        .allocation_size = sizeof(alia_substrate_block_type),
        .reference_count = 0,
#if ALIA_DEVELOPMENT
        .field_sites = nullptr,
        .marker_count = 0,
        .markers = nullptr,
        .site = {},
        .branch_index = UINT32_MAX,
#endif
    };
    uint32_t index;
    {
        type_table_lock const lock;
        index = add_block_type(type);
    }
    if (index == 0)
        report_full_type_table();
    return index;
}

alia_substrate_block_type const*
substrate_block_type(uint32_t index)
{
    return lookup_block_type(index);
}

alia_substrate_block_type const*
substrate_block_type_of(alia_substrate_block const* block)
{
    return block_type_of(block);
}

} // namespace alia

ALIA_EXTERN_C_BEGIN

alia_substrate_system*
alia_ctx_substrate_system(alia_kernel_context* ctx)
{
    ALIA_ASSERT(
        ctx && alia_ctx_substrate(ctx) && alia_ctx_substrate(ctx)->system);
    return alia_ctx_substrate(ctx)->system;
}

alia_general_allocator*
alia_substrate_system_allocator(alia_substrate_system* system)
{
    ALIA_ASSERT(system);
    return &system->allocator;
}

void
alia_substrate_set_block_type_allocator(alia_general_allocator allocator)
{
    ALIA_ASSERT(type_count == 0);
    type_allocator = allocator;
}

alia_substrate_field_use
alia_substrate_use(
    alia_kernel_context* ctx,
    alia_substrate_field_type const* type,
    alia_substrate_site site)
{
    return use_field(*alia_ctx_substrate(ctx), type, type->size, site);
}

alia_substrate_field_use
alia_substrate_use_sized(
    alia_kernel_context* ctx,
    alia_substrate_field_type const* type,
    size_t size,
    alia_substrate_site site)
{
    return use_field(*alia_ctx_substrate(ctx), type, size, site);
}

alia_instance_id
alia_substrate_use_id(alia_kernel_context* ctx, alia_substrate_site site)
{
    return use_field(
               *alia_ctx_substrate(ctx),
               &alia_substrate_id_field_type,
               0,
               site)
        .id;
}

void
alia_substrate_begin_component(
    alia_kernel_context* ctx,
    alia_module const* module,
    alia_substrate_site site)
{
#if ALIA_DEVELOPMENT
    auto& traversal = *alia_ctx_substrate(ctx);
    use_marker(traversal, true, site, module);
    ++traversal.block.component_depth;
#else
    (void) ctx;
    (void) module;
    (void) site;
#endif
}

void
alia_substrate_end_component(alia_kernel_context* ctx)
{
#if ALIA_DEVELOPMENT
    auto& traversal = *alia_ctx_substrate(ctx);
    if (traversal.block.component_depth == 0)
    {
        report_block_misuse(
            traversal.block,
            "A component ended in a block that it didn't begin in");
    }
    --traversal.block.component_depth;
    use_marker(traversal, false, alia_substrate_site{}, nullptr);
#else
    (void) ctx;
#endif
}

alia_substrate_mount_point*
alia_substrate_use_mount_point(
    alia_kernel_context* ctx, alia_substrate_site site)
{
    alia_substrate_field_use r = use_field(
        *alia_ctx_substrate(ctx),
        &mount_point_field_type,
        sizeof(alia_substrate_mount_point),
        site);
    auto* mount = static_cast<alia_substrate_mount_point*>(r.ptr);
    if (alia_substrate_field_is_new(r))
        new (mount) alia_substrate_mount_point{.block = nullptr};
    return mount;
}

void
alia_substrate_reset_mount_point(
    alia_substrate_system* system, alia_substrate_mount_point* mount)
{
    alia::substrate_reset_mount_point(system, mount);
}

void
alia_substrate_deactivate_mount_point(
    alia_substrate_system* system, alia_substrate_mount_point* mount)
{
    if (mount->block)
        block_deactivate(system, mount->block);
}

void
alia_substrate_clear_caches(alia_substrate_system* system)
{
    if (system->root_mount.block)
        block_clear_cache(system, system->root_mount.block);
}

uint32_t
alia_substrate_deactivation_log_end(alia_substrate_system const* system)
{
    ALIA_ASSERT(system);
    return system->deactivation_log.base + system->deactivation_log.count;
}

alia_instance_id_range const*
alia_substrate_read_deactivations(
    alia_substrate_system const* system, uint32_t cursor, uint32_t* count)
{
    ALIA_ASSERT(system && count);
    // If entries that the reader hasn't seen have already been discarded,
    // `cursor` precedes the oldest remaining entry, so the (unsigned)
    // subtraction wraps around to a value beyond the end of the log. (It
    // can't legitimately be beyond the end, since cursors never are.) In that
    // case, reading starts with the oldest remaining entry.
    alia_substrate_deactivation_log const& log = system->deactivation_log;
    uint32_t offset = cursor - log.base;
    if (offset > log.count)
        offset = 0;
    *count = log.count - offset;
    return log.entries + offset;
}

void
alia_substrate_trim_deactivation_log(
    alia_substrate_system* system, uint32_t cursor)
{
    ALIA_ASSERT(system);
    // Similar to `alia_substrate_read_deactivations`, if `cursor` precedes the
    // oldest remaining entry (because the entries before it have already been
    // discarded), the (unsigned) subtraction wraps around to a value beyond
    // the end of the log. In that case, there's nothing to trim.
    alia_substrate_deactivation_log& log = system->deactivation_log;
    uint32_t const offset = cursor - log.base;
    if (offset <= log.count)
        discard_log_entries(log, offset);
}

void
alia_substrate_set_deactivation_log_capacity(
    alia_substrate_system* system, uint32_t capacity)
{
    ALIA_ASSERT(system);
    if (capacity != system->deactivation_log.capacity)
        resize_log(system->allocator, system->deactivation_log, capacity);
}

void
alia_substrate_begin_block(
    alia_kernel_context* ctx,
    alia_substrate_mount_point* mount,
    alia_substrate_block_type_slot* slot,
    alia_substrate_site site)
{
    ALIA_ASSERT(slot);
    begin_block(
        ctx,
        mount,
        alia_substrate_block_holder::mount_point,
        0,
        slot,
        nullptr,
        site);
}

void
alia_substrate_begin_standalone_block(
    alia_kernel_context* ctx,
    alia_substrate_mount_point* mount,
    alia_substrate_block_type** type,
    alia_substrate_site site)
{
    ALIA_ASSERT(type);
    begin_block(
        ctx,
        mount,
        alia_substrate_block_holder::mount_point,
        0,
        nullptr,
        type,
        site);
}

void
alia_substrate_release_block_type(
    alia_substrate_system* system, alia_substrate_block_type* type)
{
    if (!type)
        return;
    ALIA_ASSERT(type->standalone);
    system->allocator.free(
        system->allocator.user_data,
        type,
        type->allocation_size,
        alignof(alia_substrate_block_type));
}

void
alia_substrate_init_dynamic_slot(alia_substrate_block_type_slot* slot)
{
    ALIA_ASSERT(slot);
    slot->type_bits = ALIA_SUBSTRATE_DYNAMIC_SLOT_BIT;
}

void
alia_substrate_destroy_dynamic_slot(alia_substrate_block_type_slot* slot)
{
    ALIA_ASSERT(slot && slot_is_dynamic(slot));
    uint32_t const index = load_slot(slot);
    ALIA_ASSERT(index != ALIA_SUBSTRATE_DESTROYED_SLOT_INDEX);
    if (index != 0)
        release_type_reference(lookup_block_type(index), index);
    slot->type_bits = ALIA_SUBSTRATE_DYNAMIC_SLOT_BIT
                    | ALIA_SUBSTRATE_DESTROYED_SLOT_INDEX;
}

alia_substrate_block_type_slot*
alia_substrate_use_dynamic_slot(
    alia_kernel_context* ctx, alia_substrate_site site)
{
    alia_substrate_field_use r = use_field(
        *alia_ctx_substrate(ctx),
        &dynamic_slot_field_type,
        sizeof(alia_substrate_block_type_slot),
        site);
    auto* slot = static_cast<alia_substrate_block_type_slot*>(r.ptr);
    if (alia_substrate_field_is_new(r))
        alia_substrate_init_dynamic_slot(slot);
    return slot;
}

void
alia_substrate_end_block(alia_kernel_context* ctx)
{
    auto& traversal = *alia_ctx_substrate(ctx);
    alia_substrate_block_traversal_state& block = traversal.block;
#if ALIA_DEVELOPMENT
    if (block.component_depth != 0)
    {
        report_block_misuse(
            block, "A component that began in a block didn't end in it");
    }
    if (block.cursor.fields && block.marker_index != block.type->marker_count)
    {
        report_block_misuse(
            block,
            "A block's traversal didn't reach all of its component markers",
            varying_content_advice);
    }
#endif
    // A block that's being discovered has no type yet. (A shadow block is
    // also traversed in discovery mode, but its type is known.)
    if (!block.type)
    {
        alia_substrate_type_recorder* recorder = block.recorder;
        bool const standalone = recorder->standalone_type != nullptr;
        bool const dynamic = !standalone && slot_is_dynamic(recorder->slot);
        alia_substrate_block_type* type = create_discovered_type(
            traversal.system,
            recorder,
            block_site(block),
            standalone,
            dynamic);
        if (standalone)
            *recorder->standalone_type = type;
        else
            publish_block_type(recorder->slot, type);
        // The fields are cleaned up at the end of the pass.
        recorder->next_discovered = traversal.discovered;
        traversal.discovered = recorder;
    }
    else if (block.recorder)
    {
        // This block recorded the fields of a type that only had its layout.
        // (If another block of the type finished first, its record is the one
        // that's kept.) As with discovery, the record is trusted to be
        // complete, since nothing else says how many fields the type has. A
        // traversal that broke the block invariant by skipping its last uses
        // would leave a short record, and the error would be reported against
        // a later traversal that makes them.
        if (!block.type->fields_recorded)
            attach_recorded_fields(block.type, block.recorder);
    }
    else if (block.cursor.field_index < block.type->field_count)
    {
        // Every traversal of a block has to use all of its fields. Otherwise,
        // the fields that were new to this traversal and that it didn't reach
        // would never be initialized, and later uses and cleanups would read
        // them as if they were.
#if ALIA_DEVELOPMENT || ALIA_HARDENED
        report_block_misuse(
            block,
            "A block's traversal didn't reach all of its fields",
            varying_content_advice);
#endif
    }
    auto& parent_scope
        = alia::stack_pop<alia_substrate_block_traversal_state>(ctx);
    traversal.block = parent_scope;
}

alia_id_view
alia_substrate_path_for_object(alia_kernel_context* ctx, void* object)
{
    ALIA_ASSERT(ctx && alia_ctx_substrate(ctx) && object);

    alia_substrate_block_traversal_state const& block
        = alia_ctx_substrate(ctx)->block;
    // Whatever is under a block that's being discovered is discarded at the
    // end of the pass, so it has no path.
    if (block.cursor.bits & ALIA_SUBSTRATE_DISCOVERY)
        return alia_id_null();

    ALIA_ASSERT(block.cursor.block);
    auto* block_base
        = static_cast<std::uint8_t*>(static_cast<void*>(block.cursor.block));
    auto* block_end = block_base + block.type->size;
    auto* object_ptr = static_cast<std::uint8_t*>(object);
    ALIA_ASSERT(object_ptr >= block_base && object_ptr < block_end);
    (void) block_end;

    size_t count = 0;
    alia_id_view* segments
        = push_path_segments_for_object(ctx, object, &block, &count);
    return fold_id_segments(
        &alia_ctx_substrate(ctx)->scratch, segments, count);
}

alia_substrate_key_scope*
alia_substrate_begin_key_scope(
    alia_kernel_context* ctx,
    alia_instance_id space,
    alia_substrate_retention_policy policy,
    alia_substrate_site site)
{
    ALIA_ASSERT(ctx);
    alia_substrate_traversal& traversal = *alia_ctx_substrate(ctx);
    alia_substrate_field_use r = use_field(
        traversal,
        &key_scope_field_type,
        sizeof(alia_substrate_key_scope_record),
        site);
    auto* record = static_cast<alia_substrate_key_scope_record*>(r.ptr);
    if (space.value == ALIA_INSTANCE_ID_NONE.value)
        space = r.id;
    if (alia_substrate_field_is_new(r))
    {
        *record = alia_substrate_key_scope_record{
            .space = space,
            .first = nullptr,
            .last = nullptr,
            .count = 0,
            .sweep_index = UINT32_MAX,
            .sweep_pass = 0,
            .policy = policy,
            .transient = (r.flags & ALIA_SUBSTRATE_DISCOVERY) != 0};
    }
    // The scope's entries are under its space, so the scope can't switch
    // spaces. (Its policy can change, though.)
    ALIA_ASSERT(record->space.value == space.value);
    record->policy = policy;
    auto& scope = alia::stack_push<alia_substrate_key_scope>(ctx);
    scope = {.record = record, .cursor = nullptr};
    return &scope;
}

void
alia_substrate_end_key_scope(
    alia_kernel_context* ctx, alia_substrate_key_scope* scope)
{
    ALIA_ASSERT(ctx && scope && scope->record);
    alia_substrate_traversal& traversal = *alia_ctx_substrate(ctx);
    alia_substrate_key_scope_record* record = scope->record;
    // On a refresh, a scope that didn't visit all of its entries goes on the
    // sweep list, so that the sweep after the refresh can find the entries
    // that it didn't visit. (A scope under discovery is destroyed with its
    // entries when the pass finishes.)
    if (alia_is_refresh_pass(ctx) && !record->transient
        && (scope->cursor ? scope->cursor->next : record->first))
    {
        add_to_sweep_list(traversal.system, record, scope->cursor);
    }
    // The scope must be the last thing on the stack, or a block or another
    // scope inside it was left open.
    [[maybe_unused]] auto& popped
        = alia::stack_pop<alia_substrate_key_scope>(ctx);
    ALIA_ASSERT(&popped == scope);
}

void
alia_substrate_begin_keyed_block(
    alia_kernel_context* ctx,
    alia_substrate_key_scope* scope,
    alia_id_view key,
    alia_substrate_block_type_slot* slot,
    alia_substrate_site site)
{
    ALIA_ASSERT(ctx && scope && scope->record && slot);
    alia_substrate_store_entry* entry = resolve_key_entry(ctx, *scope, key);
    begin_block(
        ctx,
        &entry->mount,
        alia_substrate_block_holder::key_scope,
        0,
        slot,
        nullptr,
        site);
}

void
alia_substrate_end_keyed_block(alia_kernel_context* ctx)
{
    alia_substrate_end_block(ctx);
}

void
alia_substrate_begin_conditional(
    alia_kernel_context* ctx,
    alia_substrate_conditional* cond,
    alia_substrate_retention_policy policy,
    alia_substrate_site site)
{
    ALIA_ASSERT(ctx && cond);
    alia_substrate_field_use r = use_field(
        *alia_ctx_substrate(ctx),
        &alia_substrate_conditional_field_type,
        sizeof(alia_substrate_mount_point),
        site);
    auto* mount = static_cast<alia_substrate_mount_point*>(r.ptr);
    if (alia_substrate_field_is_new(r))
        new (mount) alia_substrate_mount_point{.block = nullptr};
    *cond = alia_substrate_conditional{
        .mount = mount,
        .id = r.id,
        .policy = uint8_t(policy),
        .branch_taken = false};
}

void
alia_substrate_end_conditional(
    alia_kernel_context* ctx, alia_substrate_conditional* cond)
{
    ALIA_ASSERT(ctx && cond);
    if (cond->branch_taken)
    {
        alia_substrate_end_block(ctx);
    }
    else if (cond->mount->block)
    {
        alia_substrate_traversal& traversal = *alia_ctx_substrate(ctx);
        if (alia_is_refresh_pass(ctx))
        {
            set_branch_aside(traversal.system, *cond);
        }
        else
        {
#if ALIA_DEVELOPMENT
            report_block_misuse(
                traversal.block,
                "A conditional didn't take the branch that the last refresh "
                "took");
#endif
        }
    }
}

void
alia_substrate_take_branch(
    alia_kernel_context* ctx,
    alia_substrate_conditional* cond,
    uint16_t index,
    alia_substrate_block_type_slot* slot,
    alia_substrate_site site)
{
    ALIA_ASSERT(ctx && cond && slot);
    alia_substrate_traversal& traversal = *alia_ctx_substrate(ctx);
    // A conditional takes at most one branch per pass.
#if ALIA_DEVELOPMENT
    if (cond->branch_taken)
    {
        report_second_choice(
            traversal.block,
            "A conditional took a second branch in one pass",
            site);
    }
#else
    ALIA_ASSERT(!cond->branch_taken);
#endif
    cond->branch_taken = true;
    uint32_t const type_index = load_slot(slot);
#if ALIA_DEVELOPMENT
    if (type_index != 0 && type_index != ALIA_SUBSTRATE_DESTROYED_SLOT_INDEX)
    {
        check_branch_index(
            traversal.block, lookup_block_type(type_index), index);
    }
#endif
    alia_substrate_block* current = cond->mount->block;
    // (A branch that hasn't been discovered can't be the current one.)
    if (!current || type_index == 0 || block_type_index(current) != type_index)
    {
#if ALIA_DEVELOPMENT
        if (!alia_is_refresh_pass(ctx))
        {
            report_block_misuse(
                traversal.block,
                "A conditional took a different branch outside of a refresh "
                "pass");
        }
#endif
        if (current)
            set_branch_aside(traversal.system, *cond);
        // A branch that the conditional retained or set aside comes back from
        // the block store. (If it was deactivated, it's reactivated when its
        // block begins.) Otherwise, the mount point stays empty, and the
        // branch's block is created.
        if (type_index != 0)
        {
            cond->mount->block = alia::block_store_reclaim(
                traversal.system, cond->id, branch_key(type_index));
        }
    }
    begin_block(
        ctx,
        cond->mount,
        alia_substrate_block_holder::branch,
        index,
        slot,
        nullptr,
        site);
}

void
alia_substrate_begin_switch(
    alia_kernel_context* ctx,
    alia_substrate_switch* sw,
    alia_substrate_retention_policy policy,
    alia_substrate_site site)
{
    ALIA_ASSERT(ctx && sw);
    alia_substrate_field_use r = use_field(
        *alia_ctx_substrate(ctx),
        &alia_substrate_switch_field_type,
        sizeof(alia_substrate_switch_record),
        site);
    auto* record = static_cast<alia_substrate_switch_record*>(r.ptr);
    if (alia_substrate_field_is_new(r))
    {
        new (record) alia_substrate_switch_record{
            .mount = {.block = nullptr}, .key = alia_captured_id_null()};
    }
    *sw = alia_substrate_switch{
        .record = record,
        .id = r.id,
        .policy = uint8_t(policy),
        .case_entered = false};
}

void
alia_substrate_end_switch(alia_kernel_context* ctx, alia_substrate_switch* sw)
{
    ALIA_ASSERT(ctx && sw);
    if (sw->case_entered)
    {
        alia_substrate_end_block(ctx);
    }
    else if (sw->record->mount.block)
    {
        alia_substrate_traversal& traversal = *alia_ctx_substrate(ctx);
        if (alia_is_refresh_pass(ctx))
        {
            set_case_aside(traversal.system, *sw);
        }
        else
        {
#if ALIA_DEVELOPMENT
            report_block_misuse(
                traversal.block,
                "A switch skipped the case that the last refresh entered");
#endif
        }
    }
}

void
alia_substrate_enter_case(
    alia_kernel_context* ctx,
    alia_substrate_switch* sw,
    alia_id_view key,
    alia_substrate_block_type_slot* slot,
    alia_substrate_site site)
{
    ALIA_ASSERT(ctx && sw && slot);
    alia_substrate_traversal& traversal = *alia_ctx_substrate(ctx);
    // A switch enters at most one case per pass.
#if ALIA_DEVELOPMENT
    if (sw->case_entered)
    {
        report_second_choice(
            traversal.block,
            "A switch entered a second case in one pass",
            site);
    }
#else
    ALIA_ASSERT(!sw->case_entered);
#endif
    sw->case_entered = true;
    alia_substrate_switch_record* record = sw->record;
    alia_substrate_block* current = record->mount.block;
    if (!current || !alia_id_equal_inline(record->key.view, key))
    {
#if ALIA_DEVELOPMENT
        if (!alia_is_refresh_pass(ctx))
        {
            report_block_misuse(
                traversal.block,
                "A switch entered a different case outside of a refresh pass");
        }
#endif
        // Setting the current case aside releases its key. Without a current
        // case, the record can still hold the key of a case that a pass
        // discovered.
        if (current)
            set_case_aside(traversal.system, *sw);
        else
            release_switch_key(traversal.system, record);
        // A switch under discovery is discarded at the end of the pass, and
        // nothing reads its key before then (since it enters at most one
        // case per pass), so it doesn't capture one. It has no cases in the
        // block store either.
        if (!(traversal.block.cursor.bits & ALIA_SUBSTRATE_DISCOVERY))
        {
            alia_captured_id_capture(
                &record->key, key, &traversal.system->allocator);
            // A case that the switch retained or set aside comes back from the
            // block store. (If it was deactivated, it's reactivated when its
            // block begins.) Otherwise, the mount point stays empty, and the
            // case's block is created. A case whose site hasn't been
            // discovered can't have a block yet.
            if (load_slot(slot) != 0)
            {
                record->mount.block
                    = alia::block_store_reclaim(traversal.system, sw->id, key);
            }
        }
    }
    begin_block(
        ctx,
        &record->mount,
        alia_substrate_block_holder::switch_case,
        0,
        slot,
        nullptr,
        site);
}

void
alia_substrate_sweep_system(alia_substrate_system* system)
{
    ALIA_ASSERT(system);
    alia_substrate_sweep_list& list = system->sweep_list;
    alia_substrate_sweep_state const state = list.state;
    list.state = ALIA_SUBSTRATE_SWEEP_NONE;
    if (state == ALIA_SUBSTRATE_SWEEP_INCOMPLETE)
    {
#if ALIA_DEVELOPMENT
        alia_panic_info const info{
            .reason = ALIA_PANIC_API_MISUSE,
            .subsystem = "substrate",
            .msg
            = "The substrate was swept after a refresh that discovered "
              "something - Only a complete refresh visits everything that's "
              "still in use."};
        alia_panic_now(&info);
#endif
        return;
    }
    if (state != ALIA_SUBSTRATE_SWEEP_READY)
        return;
    // The order doesn't matter. A scope on the list can't be in a block that
    // another scope's sweep destroys or deactivates, since that block wasn't
    // visited, so the scope in it wasn't traversed. (A scope that's destroyed
    // some other way takes itself off the list.)
    for (uint32_t i = 0; i != list.count; ++i)
    {
        alia_substrate_sweep_item const item = list.items[i];
        if (!item.scope)
            continue;
        item.scope->sweep_index = UINT32_MAX;
        sweep_key_scope(
            system,
            item.scope,
            item.last_visited ? item.last_visited->next : item.scope->first);
    }
    list.count = 0;
    // Whatever moved out of the branches and cases that were set aside has
    // left them by now. Settling them adds nothing to the list. (They don't
    // hold any of the scopes above, since they weren't traversed, so the order
    // doesn't matter here either.)
    alia_substrate_set_aside_list& set_aside = system->set_aside_list;
    for (uint32_t i = 0; i != set_aside.count; ++i)
        settle_set_aside_blocks(system, set_aside.owners[i]);
    set_aside.count = 0;
}

void
alia_substrate_delete_key(
    alia_kernel_context* ctx, alia_instance_id space, alia_id_view key)
{
    ALIA_ASSERT(ctx);
    alia_substrate_system* system = alia_ctx_substrate(ctx)->system;
    // This covers every occurrence of the key. (There's normally only one.)
    for (uint32_t occurrence = 0;; ++occurrence)
    {
        alia_substrate_store_entry* entry
            = alia::block_store_find_entry(system, space, key, occurrence);
        if (!entry)
            return;
        if (entry->owner)
            destroy_retained_entry(system, entry);
        else
            entry->deleted = true;
    }
}

alia_substrate_block const*
alia_substrate_root_block(alia_substrate_system const* system)
{
    check_walk_allowed(system);
    return system->root_mount.block;
}

void
alia_substrate_get_block_info(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    alia_substrate_block_info* info)
{
    check_walk_allowed(system);
    ALIA_ASSERT(block && info);
    alia_substrate_block_type const* type = block_type_of(block);
    *info = alia_substrate_block_info{
        .type = type,
#if ALIA_DEVELOPMENT
        .site = type->site,
#else
        .site = {},
#endif
        .ids = {.base = block->id_base, .count = type->id_count},
        .size = type->size,
        .field_count = type->fields_recorded ? type->field_count : 0,
#if ALIA_DEVELOPMENT
        .marker_count = type->marker_count,
#else
        .marker_count = 0,
#endif
        .active = !block_is_inactive(block),
        .modified = block_is_modified(block)};
}

void
alia_substrate_get_field_info(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    uint32_t index,
    alia_substrate_field_info* info)
{
    check_walk_allowed(system);
    ALIA_ASSERT(block && info);
    alia_substrate_block_type const* type = block_type_of(block);
    ALIA_ASSERT(type->fields_recorded && index < type->field_count);
    auto const* const base = reinterpret_cast<std::uint8_t const*>(block);
    alia_substrate_field const& field = type->fields[index];
    alia_substrate_site const* const site
        = type_field_sites(type) ? &type_field_sites(type)[index] : nullptr;
    void const* const value = base + field.offset;
    alia_substrate_field_kind const kind = field_kind(field.type);
    // Key scopes and conditionals retain their inactive children in the store,
    // under a header that their records identify.
    bool const retains = kind == ALIA_SUBSTRATE_FIELD_KEY_SCOPE
                      || kind == ALIA_SUBSTRATE_FIELD_CONDITIONAL
                      || kind == ALIA_SUBSTRATE_FIELD_SWITCH;
    alia_substrate_store_owner const* const header
        = retains ? alia::block_store_find_owner(system, value) : nullptr;
    *info = alia_substrate_field_info{
        .kind = kind,
        .type = field.type,
        .site = site ? *site : alia_substrate_site{},
        .offset = field.offset,
        .size = field.size,
        .value = value,
        .id = alia_instance_id_at(block->id_base, index),
        .child_count = field_child_count(system, field.type, value),
        .retained_count = header ? header->count : 0,
        .modified_count = header ? header->modified_count : 0,
        .header_size
        = header ? uint32_t(sizeof(alia_substrate_store_owner)) : 0,
        .space
        = kind == ALIA_SUBSTRATE_FIELD_KEY_SCOPE
            ? static_cast<alia_substrate_key_scope_record const*>(value)->space
            : ALIA_INSTANCE_ID_NONE};
}

void
alia_substrate_get_marker_info(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    uint32_t index,
    alia_substrate_marker_info* info)
{
    check_walk_allowed(system);
    ALIA_ASSERT(block && info);
#if ALIA_DEVELOPMENT
    alia_substrate_block_type const* type = block_type_of(block);
    ALIA_ASSERT(index < type->marker_count);
    alia_substrate_marker const& marker = type->markers[index];
    *info = alia_substrate_marker_info{
        .kind = marker.begin ? ALIA_SUBSTRATE_MARKER_COMPONENT_BEGIN
                             : ALIA_SUBSTRATE_MARKER_COMPONENT_END,
        .field_index = marker.field_index,
        .site = marker.site,
        .module = marker.module};
#else
    // Markers are only recorded in development builds, so every block's
    // marker count is 0.
    (void) index;
    (void) info;
    ALIA_ASSERT(false);
#endif
}

uint32_t
alia_substrate_list_children(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    uint32_t field_index,
    uint32_t first,
    alia_substrate_child_info* children,
    uint32_t capacity)
{
    alia_substrate_field_info field;
    alia_substrate_get_field_info(system, block, field_index, &field);
    if (first >= field.child_count || capacity == 0)
        return 0;
    ALIA_ASSERT(children);
    if (field.kind == ALIA_SUBSTRATE_FIELD_MOUNT_POINT)
    {
        children[0] = alia_substrate_child_info{
            .block
            = static_cast<alia_substrate_mount_point const*>(field.value)
                  ->block,
            .key = alia_id_null(),
            .retained = false,
            .entry_size = 0};
        return 1;
    }
    if (field.kind == ALIA_SUBSTRATE_FIELD_CONDITIONAL
        || field.kind == ALIA_SUBSTRATE_FIELD_SWITCH)
    {
        // The current branch or case comes first, followed by the ones that
        // the conditional or switch retains. (A switch's record begins with
        // the mount point of its current case.)
        alia_substrate_block const* current
            = static_cast<alia_substrate_mount_point const*>(field.value)
                  ->block;
        alia_substrate_switch_record const* const record
            = field.kind == ALIA_SUBSTRATE_FIELD_SWITCH
                ? static_cast<alia_substrate_switch_record const*>(field.value)
                : nullptr;
        uint32_t index = 0;
        uint32_t count = 0;
        // A case is listed with its key. A branch is listed without its key,
        // since the branch's site identifies it.
        auto add = [&](alia_substrate_block const* child,
                       alia_substrate_store_entry const* entry) {
            if (index++ >= first && count != capacity)
            {
                alia_id_view key = alia_id_null();
                if (record)
                {
                    key = entry ? alia::block_store_entry_key(entry)
                                : record->key.view;
                }
                children[count++] = alia_substrate_child_info{
                    .block = child,
                    .key = key,
                    .retained = entry != nullptr,
                    .entry_size
                    = entry ? alia::block_store_entry_size(entry) : 0};
            }
        };
        if (current)
            add(current, nullptr);
        if (alia_substrate_store_owner const* header
            = alia::block_store_find_owner(system, field.value))
        {
            for (alia_substrate_store_entry const* entry = header->first;
                 entry && count != capacity;
                 entry = entry->next)
            {
                add(entry->mount.block, entry);
            }
        }
        return count;
    }
    ALIA_ASSERT(field.kind == ALIA_SUBSTRATE_FIELD_KEY_SCOPE);
    // The scope's active entries come first, followed by the ones that it
    // retains.
    auto const* scope
        = static_cast<alia_substrate_key_scope_record const*>(field.value);
    alia_substrate_store_owner const* header
        = alia::block_store_find_owner(system, scope);
    alia_substrate_store_entry const* entry = scope->first;
    bool active = true;
    // Get the next entry to list, moving on to the retained entries after the
    // active ones.
    auto next_entry = [&]() {
        if (!entry && active)
        {
            entry = header ? header->first : nullptr;
            active = false;
        }
        return entry;
    };
    for (uint32_t i = 0; i != first && next_entry(); ++i)
        entry = entry->next;
    uint32_t count = 0;
    for (; count != capacity && next_entry(); entry = entry->next)
    {
        children[count++] = alia_substrate_child_info{
            .block = entry->mount.block,
            .key = alia::block_store_entry_key(entry),
            .retained = !active,
            .entry_size = alia::block_store_entry_size(entry)};
    }
    return count;
}

ALIA_EXTERN_C_END
