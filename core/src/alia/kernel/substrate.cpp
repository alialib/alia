#include <alia/abi/kernel/substrate.h>

#include <alia/abi/kernel/context.h>
#include <alia/abi/kernel/ids.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/substrate.h>

#include <algorithm>
#include <unordered_map>
#include <vector>

struct alia_substrate_key_map
{
    struct view_key
    {
        alia_id_view view;
    };

    struct view_key_hash
    {
        size_t
        operator()(view_key const& key) const
        {
            return alia_id_view_hash(key.view);
        }
    };

    struct view_key_eq
    {
        bool
        operator()(view_key const& a, view_key const& b) const
        {
            return alia_id_view_equal(a.view, b.view);
        }
    };

    std::unordered_map<
        view_key,
        alia_substrate_key_entry*,
        view_key_hash,
        view_key_eq>
        entries;
};

// Visibility tiers in this file:
// 1. C ABI — alia_substrate_* inside ALIA_EXTERN_C_BEGIN…END
// 2. C++ cross-TU — namespace alia functions declared in substrate.h
// 3. File-local — anonymous namespace helpers

namespace {

void
invoke_cleanup_records(
    alia_substrate_system* system,
    alia_substrate_block* block,
    alia_substrate_cleanup_mode mode)
{
    for (alia_substrate_cleanup_record* d = block->cleanup_records;
         d != nullptr;
         d = d->next)
    {
        d->cleanup(system, d->ptr, mode);
    }
}

void
block_release(alia_substrate_system* system, alia_substrate_block* block)
{
    system->allocator.free(
        system->allocator.user_data, block, block->size, block->align);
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
    if (block->identity_count == 0 || log.capacity == 0)
        return;

    // Once the log is full, make room by evicting the oldest quarter of it.
    // (Readers that haven't seen those entries simply miss them.)
    if (log.count == log.capacity)
        discard_log_entries(log, (std::max) (log.capacity / 4, 1u));

    block->log_entry = log.base + log.count;
    log.entries[log.count++]
        = {.base = block->id_base, .count = block->identity_count};
}

// Retract the entry of `block` (which is being reactivated) from `log`, if
// it's still there. Retracted entries are left in place with a count of 0, so
// sequence numbers don't change.
void
retract_deactivation(
    alia_substrate_deactivation_log& log, alia_substrate_block* block)
{
    if (block->identity_count == 0)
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

void
block_deactivate(alia_substrate_system* system, alia_substrate_block* block)
{
    if (block->inactive)
        return;
    block->inactive = true;
    log_deactivation(system->deactivation_log, block);
    invoke_cleanup_records(system, block, ALIA_SUBSTRATE_DEACTIVATE);
}

void
block_clear_cache(alia_substrate_system* system, alia_substrate_block* block)
{
    if (block->inactive)
        return;
    invoke_cleanup_records(system, block, ALIA_SUBSTRATE_CLEAR_CACHE);
}

void
block_destroy(alia_substrate_system* system, alia_substrate_block* block)
{
    // An inactive block was already logged when it was deactivated.
    if (!block->inactive)
        log_deactivation(system->deactivation_log, block);
    invoke_cleanup_records(system, block, ALIA_SUBSTRATE_DESTROY);
    block_release(system, block);
}

void
anchor_cleanup(
    alia_substrate_system* system, void* ptr, alia_substrate_cleanup_mode mode)
{
    alia_substrate_anchor* anchor = static_cast<alia_substrate_anchor*>(ptr);
    // It's possible that the anchor was never used.
    if (!anchor->block)
        return;
    switch (mode)
    {
        case ALIA_SUBSTRATE_CLEAR_CACHE:
            block_clear_cache(system, anchor->block);
            break;
        case ALIA_SUBSTRATE_DEACTIVATE:
            block_deactivate(system, anchor->block);
            break;
        case ALIA_SUBSTRATE_DESTROY:
            block_destroy(system, anchor->block);
            break;
    }
}

alia_substrate_block*
init_block(alia_kernel_context* ctx, void* ptr, alia_struct_spec spec)
{
    (void) ctx;
    ALIA_ASSERT(spec.size <= UINT32_MAX);
    return new (ptr) alia_substrate_block{
        .cleanup_records = nullptr,
        .id_base = ALIA_INSTANCE_ID_NONE,
        .size = static_cast<uint32_t>(spec.size),
        .align = static_cast<uint16_t>(spec.align),
        .inactive = false,
        .identity_count = 0,
        .log_entry = 0};
}

// temporary ID base for discovery passes
static alia_instance_id const discovery_id_base
    = ALIA_BRACED_INIT(alia_instance_id, 1);

static alia_instance_id
block_id_base(alia_substrate_block_traversal_state const& block)
{
    return alia_instance_id_is_valid(block.block->id_base)
             ? block.block->id_base
             : discovery_id_base;
}

static alia_instance_id
take_identity_slot(alia_substrate_block_traversal_state& block)
{
    uint32_t const index = block.identity_index++;
    ALIA_ASSERT(
        block.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY
        || index < block.spec.identity_count);
    return alia_instance_id_at(block_id_base(block), index);
}

void
add_cleanup_record(
    alia_kernel_context* ctx,
    void* storage,
    void (*cleanup)(
        alia_substrate_system*, void*, alia_substrate_cleanup_mode mode),
    void* object)
{
    auto& traversal = *alia_ctx_substrate(ctx);
    alia_substrate_cleanup_record* record
        = new (storage) alia_substrate_cleanup_record{
            traversal.block.block->cleanup_records, cleanup, object};
    traversal.block.block->cleanup_records = record;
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
        acc = alia_id_view_make_pair(
            scratch_alloc_pair(scratch), acc, segments[i - 1]);
    }
    return acc;
}

size_t
count_path_segments(alia_substrate_block_traversal_state const* block)
{
    size_t count = 1;
    alia_substrate_block_traversal_state const* state = block;
    while (state->parent != nullptr && state->parent->block != nullptr)
    {
        ++count;
        state = state->parent;
    }
    return count;
}

alia_id_view*
push_path_segments_for_object(
    alia_kernel_context* ctx,
    void* object,
    alia_substrate_block_traversal_state const* block,
    size_t* out_count)
{
    alia_bump_allocator* scratch = &alia_ctx_substrate(ctx)->scratch;
    size_t const count = count_path_segments(block);
    alia_id_view* segments = static_cast<alia_id_view*>(alia_arena_ptr(
        scratch,
        alia_arena_alloc_aligned(
            scratch, count * sizeof(alia_id_view), alignof(alia_id_view))));

    size_t index = 0;
    segments[index++] = alia_id_view_make_u64(
        static_cast<uint64_t>(
            static_cast<std::uint8_t*>(object)
            - static_cast<std::uint8_t*>(static_cast<void*>(block->block))));

    alia_substrate_block_traversal_state const* state = block;
    while (state->parent != nullptr && state->parent->block != nullptr)
    {
        segments[index++] = alia_id_view_make_u64(
            static_cast<uint64_t>(state->offset_in_parent));
        state = state->parent;
    }

    ALIA_ASSERT(index == count);
    *out_count = count;
    return segments;
}

bool
entry_is_collectible(
    alia_substrate_key_table const* table,
    alia_substrate_key_entry const* entry)
{
    return entry->last_seen != table->last_seen
        && (!table->requires_explicit_delete
            || (entry->flags & ALIA_SUBSTRATE_KEY_EXPLICITLY_DELETED) != 0);
}

void
free_key_entry(alia_substrate_system* system, alia_substrate_key_entry* entry)
{
    alia::substrate_reset_anchor(system, &entry->anchor);
    if (entry->key_storage)
    {
        alia_captured_id_release(entry->key_storage);
        alia_struct_spec spec = alia_captured_id_spec(entry->key.view);
        system->allocator.free(
            system->allocator.user_data,
            entry->key_storage,
            spec.size,
            spec.align);
        entry->key_storage = nullptr;
    }
    system->allocator.free(
        system->allocator.user_data,
        entry,
        sizeof(alia_substrate_key_entry),
        alignof(alia_substrate_key_entry));
}

void
deactivate_key_map(alia_substrate_system* system, alia_substrate_key_map* map)
{
    ALIA_ASSERT(system && map);
    for (auto& [key, entry] : map->entries)
        alia_substrate_deactivate_anchor(system, &entry->anchor);
}

void
clear_key_map_cache(alia_substrate_system* system, alia_substrate_key_map* map)
{
    ALIA_ASSERT(system && map);
    for (auto& [key, entry] : map->entries)
    {
        if (entry->anchor.block)
            block_clear_cache(system, entry->anchor.block);
    }
}

void
destroy_key_map(alia_substrate_system* system, alia_substrate_key_map* map)
{
    if (!map)
        return;
    for (auto& i : map->entries)
        free_key_entry(system, i.second);
    map->entries.clear();
    system->allocator.free(
        system->allocator.user_data,
        map,
        sizeof(alia_substrate_key_map),
        alignof(alia_substrate_key_map));
}

void
unregister_key_table(
    alia_substrate_system* system, alia_substrate_key_table* table)
{
    alia_substrate_key_table** link = &system->key_table_registry;
    while (*link)
    {
        if (*link == table)
        {
            *link = table->registry_next;
            table->registry_next = nullptr;
            return;
        }
        link = &(*link)->registry_next;
    }
}

void
register_key_table(
    alia_substrate_system* system, alia_substrate_key_table* table)
{
    table->registry_next = system->key_table_registry;
    system->key_table_registry = table;
}

void
key_table_cleanup(
    alia_substrate_system* system, void* ptr, alia_substrate_cleanup_mode mode)
{
    auto* table = static_cast<alia_substrate_key_table*>(ptr);
    if (mode == ALIA_SUBSTRATE_CLEAR_CACHE)
    {
        if (table->map)
            clear_key_map_cache(system, table->map);
        return;
    }
    if (mode == ALIA_SUBSTRATE_DEACTIVATE)
    {
        if (table->map)
            deactivate_key_map(system, table->map);
        return;
    }

    destroy_key_map(system, table->map);
    table->map = nullptr;
    unregister_key_table(system, table);
    table->first = nullptr;
}

alia_substrate_key_map*
create_key_map(alia_substrate_system* system)
{
    void* mem = system->allocator.alloc(
        system->allocator.user_data,
        sizeof(alia_substrate_key_map),
        alignof(alia_substrate_key_map));
    return new (mem) alia_substrate_key_map();
}

alia_substrate_key_entry*
find_entry_by_view(alia_substrate_key_map* map, alia_id_view view)
{
    alia_substrate_key_map::view_key key{view};
    auto i = map->entries.find(key);
    return i == map->entries.end() ? nullptr : i->second;
}

alia_substrate_key_entry*
create_key_entry(
    alia_substrate_system* system,
    alia_substrate_key_table* table,
    alia_id_view key)
{
    alia_struct_spec key_spec = alia_captured_id_spec(key);
    void* key_storage = system->allocator.alloc(
        system->allocator.user_data, key_spec.size, key_spec.align);
    alia_captured_id_capture_into(key, key_storage, key_spec.size);

    void* entry_mem = system->allocator.alloc(
        system->allocator.user_data,
        sizeof(alia_substrate_key_entry),
        alignof(alia_substrate_key_entry));
    auto* entry = new (entry_mem) alia_substrate_key_entry{
        .anchor = {.block = nullptr},
        .key = *static_cast<alia_captured_id*>(key_storage),
        .key_storage = key_storage,
        .last_seen = 0,
        .flags = 0,
        .next = nullptr};

    alia_substrate_key_map::view_key map_key{entry->key.view};
    table->map->entries.emplace(map_key, entry);
    return entry;
}

void
append_to_prediction_list(
    alia_substrate_key_scope* scope, alia_substrate_key_entry* entry)
{
    alia_substrate_key_entry* const old_next = entry->next;
    *scope->prediction_tail = entry;
    entry->next = nullptr;
    scope->prediction_tail = &entry->next;
    scope->predicted = old_next;
}

alia_substrate_key_entry*
resolve_key_entry(
    alia_kernel_context* ctx,
    alia_substrate_key_scope* scope,
    alia_id_view key)
{
    alia_substrate_key_entry* entry = nullptr;
    if (scope->predicted
        && alia_captured_id_matches_view(&scope->predicted->key, key))
    {
        entry = scope->predicted;
        scope->predicted = entry->next;
        if (alia_ctx_substrate(ctx)->allow_prediction_updates)
            scope->prediction_tail = &entry->next;
    }
    else
    {
        entry = find_entry_by_view(scope->table->map, key);
        if (!entry)
        {
            entry = create_key_entry(
                alia_ctx_substrate(ctx)->system, scope->table, key);
        }
        if (alia_ctx_substrate(ctx)->allow_prediction_updates)
            append_to_prediction_list(scope, entry);
    }

    entry->last_seen = alia_ctx_substrate(ctx)->current_refresh;
    return entry;
}

void
sweep_key_table(alia_substrate_key_table* table)
{
    if (!table || !table->map)
        return;

    alia_substrate_system* system = table->system;
    std::vector<alia_substrate_key_entry*> to_remove;
    to_remove.reserve(table->map->entries.size());
    for (auto& i : table->map->entries)
    {
        if (entry_is_collectible(table, i.second))
            to_remove.push_back(i.second);
    }

    for (alia_substrate_key_entry* entry : to_remove)
    {
        alia_substrate_key_map::view_key map_key{entry->key.view};
        table->map->entries.erase(map_key);
        free_key_entry(system, entry);
    }
}

} // namespace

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
    if (system.root_anchor.block)
    {
        block_destroy(&system, system.root_anchor.block);
        system.root_anchor.block = nullptr;
    }
    free_log_storage(system.allocator, system.deactivation_log);
}

void
substrate_system_reset(alia_substrate_system& system)
{
    if (system.root_anchor.block)
    {
        block_destroy(&system, system.root_anchor.block);
        system.root_anchor.block = nullptr;
    }
}

void
substrate_traversal_init(
    alia_substrate_traversal& traversal,
    alia_substrate_system& system,
    alia_bump_allocator* scratch,
    uint32_t current_refresh,
    bool allow_prediction_updates)
{
    memset(&traversal, 0, sizeof(traversal));
    traversal.system = &system;
    traversal.scratch = *scratch;
    traversal.current_refresh = current_refresh;
    traversal.allow_prediction_updates = allow_prediction_updates;
}

void
substrate_reset_anchor(
    alia_substrate_system* system, alia_substrate_anchor* anchor)
{
    if (anchor->block)
    {
        block_destroy(system, anchor->block);
        anchor->block = nullptr;
    }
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

alia_substrate_usage_result
alia_substrate_use_memory(
    alia_kernel_context* ctx, size_t size, size_t alignment)
{
    auto& traversal = *alia_ctx_substrate(ctx);
    switch (traversal.block.mode)
    {
        case ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY: {
            alia_struct_spec& memory = traversal.block.spec.memory;
            memory.size = alia::align_offset(memory.size, alignment) + size;
            memory.align = std::max(alignment, memory.align);
            size_t arena_alignment
                = (std::max) (alignment, size_t(ALIA_MIN_ALIGN));
            size_t arena_size = alia::align_offset(size, arena_alignment);
            return {
                alia_arena_ptr(
                    &traversal.scratch,
                    alia_arena_alloc_aligned(
                        &traversal.scratch, arena_size, arena_alignment)),
                ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY};
        }
        case ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL:
        case ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT:
        default: {
            size_t aligned_offset = alia::align_offset(
                traversal.block.current_offset, alignment);
            traversal.block.current_offset = aligned_offset + size;
            return {
                reinterpret_cast<std::uint8_t*>(traversal.block.block)
                    + aligned_offset,
                traversal.block.mode};
        }
    }
}

alia_instance_id
alia_substrate_use_id(alia_kernel_context* ctx)
{
    auto& traversal = *alia_ctx_substrate(ctx);
    return take_identity_slot(traversal.block);
}

alia_substrate_usage_result
alia_substrate_use_object(
    alia_kernel_context* ctx,
    size_t size,
    size_t alignment,
    void (*cleanup)(
        alia_substrate_system*, void*, alia_substrate_cleanup_mode mode))
{
    // 'Use' the memory for the object.
    alia_substrate_usage_result mr
        = alia_substrate_use_memory(ctx, size, alignment);
    // 'Use' the memory for the destructor record.
    alia_substrate_usage_result dr = alia_substrate_use_memory(
        ctx,
        sizeof(alia_substrate_cleanup_record),
        alignof(alia_substrate_cleanup_record));
    // If the destructor record is new, initialize it and add it to the block's
    // destructor list.
    if (dr.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
        add_cleanup_record(ctx, dr.ptr, cleanup, mr.ptr);
    return mr;
}

alia_substrate_anchor*
alia_substrate_use_anchor(alia_kernel_context* ctx)
{
    // TODO: Combine these two allocations/conditions into one.
    alia_substrate_usage_result mr = alia_substrate_use_memory(
        ctx, sizeof(alia_substrate_anchor), alignof(alia_substrate_anchor));
    if (mr.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
    {
        new (mr.ptr) alia_substrate_anchor{.block = nullptr};
    }
    alia_substrate_usage_result dr = alia_substrate_use_memory(
        ctx,
        sizeof(alia_substrate_cleanup_record),
        alignof(alia_substrate_cleanup_record));
    if (dr.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT)
    {
        add_cleanup_record(ctx, dr.ptr, anchor_cleanup, mr.ptr);
    }
    return static_cast<alia_substrate_anchor*>(mr.ptr);
}

void
alia_substrate_reset_anchor(
    alia_substrate_system* system, alia_substrate_anchor* anchor)
{
    alia::substrate_reset_anchor(system, anchor);
}

void
alia_substrate_deactivate_anchor(
    alia_substrate_system* system, alia_substrate_anchor* anchor)
{
    if (anchor->block)
        block_deactivate(system, anchor->block);
}

void
alia_substrate_clear_caches(alia_substrate_system* system)
{
    if (system->root_anchor.block)
        block_clear_cache(system, system->root_anchor.block);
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

// Begin the scope of a child substrate block.
// `spec` is the memoized block layout specification.
// If `alia_substrate_block_needs_discovery` returns true on the spec, the
// traversal will enter discovery mode for the block.
void
alia_substrate_begin_block(
    alia_kernel_context* ctx,
    alia_substrate_anchor* anchor,
    alia_substrate_block_spec* spec)
{
    auto& parent_scope
        = alia::stack_push<alia_substrate_block_traversal_state>(ctx);

    auto& traversal = *alia_ctx_substrate(ctx);
    parent_scope = traversal.block;
    traversal.block.parent = &parent_scope;
    traversal.block.offset_in_parent = parent_scope.current_offset;
    traversal.block.current_offset = sizeof(alia_substrate_block);
    traversal.block.identity_index = 0;

    if (alia_substrate_block_needs_discovery(spec))
    {
        ALIA_ASSERT(alia::get_event_type(*ctx) == ALIA_EVENT_REFRESH);
        alia::as_refresh_event(*ctx).incomplete = true;
        traversal.block.block = init_block(
            ctx,
            alia_arena_ptr(
                &traversal.scratch,
                alia_arena_alloc_aligned(
                    &traversal.scratch,
                    sizeof(alia_substrate_block),
                    alignof(alia_substrate_block))),
            {0, 0});
        traversal.block.spec
            = {.memory
               = {.size = sizeof(alia_substrate_block),
                  .align = alignof(alia_substrate_block)},
               .identity_count = 0};
        traversal.block.mode = ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY;
    }
    else
    {
        traversal.block.spec = *spec;
        if (anchor->block == nullptr)
        {
            anchor->block = init_block(
                ctx,
                traversal.system->allocator.alloc(
                    traversal.system->allocator.user_data,
                    spec->memory.size,
                    spec->memory.align),
                spec->memory);
            // Allocate this block's full ID range up-front using the memoized
            // count discovered on a prior pass. A zero count leaves `id_base`
            // as `ALIA_INSTANCE_ID_NONE`.
            if (spec->identity_count != 0)
            {
                ALIA_ASSERT(traversal.system->instance_ids);
                anchor->block->id_base = alia_instance_id_alloc_range(
                    traversal.system->instance_ids, spec->identity_count);
                anchor->block->identity_count = spec->identity_count;
            }
            traversal.block.mode = ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT;
        }
        else
        {
            // Traversing the block reactivates it.
            if (anchor->block->inactive)
            {
                anchor->block->inactive = false;
                retract_deactivation(
                    traversal.system->deactivation_log, anchor->block);
            }
            traversal.block.mode = ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL;
        }
        traversal.block.block = anchor->block;
    }
}

// End the scope of the current substrate block.
// Returns the layout specification of the block. - If the block was in
// discovery mode, this should be used to update the memoized spec value.
alia_substrate_block_spec
alia_substrate_end_block(alia_kernel_context* ctx)
{
    auto& traversal = *alia_ctx_substrate(ctx);
    if (traversal.block.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY)
    {
        invoke_cleanup_records(
            traversal.system, traversal.block.block, ALIA_SUBSTRATE_DESTROY);
        traversal.block.spec.identity_count = traversal.block.identity_index;
    }
    // On non-discovery passes, the identity index should have been advanced to
    // the end of the ID range.
    ALIA_ASSERT(
        traversal.block.identity_index == traversal.block.spec.identity_count);
    auto& parent_scope
        = alia::stack_pop<alia_substrate_block_traversal_state>(ctx);
    alia_substrate_block_spec const completed_block_spec
        = traversal.block.spec;
    traversal.block = parent_scope;
    return completed_block_spec;
}

alia_id_view
alia_substrate_path_for_object(alia_kernel_context* ctx, void* object)
{
    ALIA_ASSERT(ctx && alia_ctx_substrate(ctx) && object);

    alia_substrate_block_traversal_state const& block
        = alia_ctx_substrate(ctx)->block;
    if (block.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_DISCOVERY)
        return alia_id_view_null();

    ALIA_ASSERT(block.block);
    auto* block_base
        = static_cast<std::uint8_t*>(static_cast<void*>(block.block));
    auto* block_end = block_base + block.spec.memory.size;
    auto* object_ptr = static_cast<std::uint8_t*>(object);
    ALIA_ASSERT(object_ptr >= block_base && object_ptr < block_end);

    size_t count = 0;
    alia_id_view* segments
        = push_path_segments_for_object(ctx, object, &block, &count);
    return fold_id_segments(
        &alia_ctx_substrate(ctx)->scratch, segments, count);
}

alia_substrate_key_table*
alia_substrate_use_key_table(
    alia_kernel_context* ctx, alia_substrate_key_table_flags flags)
{
    alia_substrate_usage_result mr = alia_substrate_use_object(
        ctx,
        sizeof(alia_substrate_key_table),
        alignof(alia_substrate_key_table),
        key_table_cleanup);
    auto* table = static_cast<alia_substrate_key_table*>(mr.ptr);
    if (mr.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
    {
        alia_substrate_system* system = alia_ctx_substrate(ctx)->system;
        table->requires_explicit_delete
            = flags == ALIA_SUBSTRATE_KEY_TABLE_REQUIRES_EXPLICIT_DELETE;
        table->first = nullptr;
        table->map = create_key_map(system);
        table->system = system;
        table->registry_next = nullptr;
        register_key_table(system, table);
    }
    return table;
}

alia_substrate_key_scope*
alia_substrate_begin_key_scope(
    alia_kernel_context* ctx, alia_substrate_key_table* table)
{
    ALIA_ASSERT(ctx && table);
    auto& scope = alia::stack_push<alia_substrate_key_scope>(ctx);
    scope.table = table;
    scope.predicted = table->first;
    scope.prediction_tail = &table->first;
    table->last_seen = alia_ctx_substrate(ctx)->current_refresh;
    return &scope;
}

void
alia_substrate_end_key_scope(
    alia_kernel_context* ctx, alia_substrate_key_scope* scope)
{
    ALIA_ASSERT(ctx && scope && scope->table);

    if (alia_ctx_substrate(ctx)->allow_prediction_updates
        && scope->prediction_tail)
        *scope->prediction_tail = nullptr;

    alia::stack_pop<alia_substrate_key_scope>(ctx);
}

void
alia_substrate_begin_keyed_block(
    alia_kernel_context* ctx,
    alia_substrate_key_scope* scope,
    alia_id_view key,
    alia_substrate_block_spec* spec)
{
    ALIA_ASSERT(ctx && scope && scope->table);
    alia_substrate_key_entry* entry = resolve_key_entry(ctx, scope, key);
    alia_substrate_begin_block(ctx, &entry->anchor, spec);
}

alia_substrate_block_spec
alia_substrate_end_keyed_block(alia_kernel_context* ctx)
{
    return alia_substrate_end_block(ctx);
}

void
alia_substrate_sweep_table_keys(
    alia_kernel_context* ctx, alia_substrate_key_table* table)
{
    ALIA_ASSERT(ctx && alia_ctx_substrate(ctx) && table);
    sweep_key_table(table);
}

void
alia_substrate_sweep_system_keys(alia_substrate_system* system)
{
    ALIA_ASSERT(system);
    for (alia_substrate_key_table* table = system->key_table_registry; table;
         table = table->registry_next)
    {
        sweep_key_table(table);
    }
}

void
alia_substrate_delete_key(alia_substrate_key_table* table, alia_id_view key)
{
    ALIA_ASSERT(table && table->map);
    alia_substrate_key_entry* entry = find_entry_by_view(table->map, key);
    if (!entry)
        return;
    entry->flags |= ALIA_SUBSTRATE_KEY_EXPLICITLY_DELETED;
}

ALIA_EXTERN_C_END
