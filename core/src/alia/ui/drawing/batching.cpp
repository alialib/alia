#include <alia/abi/ui/drawing/batching.h>

#include <alia/abi/prelude.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/targets.h>
#include <alia/impl/base/arena.hpp>

#include <stdint.h>
#include <string.h>

// Batching works on a packed 64-bit key per command:
//
//   bits 48-63: draw target
//   bits 32-47: Z index
//   bits 16-31: clip (dense index of the clip scope within the surface)
//   bits  0-15: material
//
// The surface's commands are collected in paint order (by walking the items
// of its scopes) and sorted with an LSD radix sort, which is stable, so the
// commands within each batch stay in paint order. Clip scopes are renumbered
// densely in scope order, so the resulting batch order is the same as sorting
// by (target, Z, clip scope index, material).
//
// All working memory comes from the caller's bump allocator. The size of
// every array is bounded by the number of commands or scopes in the display
// list, which is what `alia_draw_batch_scratch_size` uses to calculate the
// needed memory size.

namespace {

using alia::arena_alloc_array;
using alia::arena_array_bytes;

// command index paired with its packed batch key
struct keyed_command
{
    uint64_t key;
    alia_command_index index;
};

// contiguous run of batches that share a target
struct target_run
{
    alia_draw_target_id target;
    // whether this run has been placed in the output order
    bool ordered;
    uint32_t first_batch;
    uint32_t batch_end;
    // number of targets that this target composites and that still need to
    // be ordered before it
    uint32_t pending_sources;
};

// dependency of one draw target on another
struct target_edge
{
    // target that's composited
    alia_draw_target_id source;
    // target that composites it
    alia_draw_target_id dest;
};

// marker for a clip scope slot that no command references
constexpr uint16_t unused_clip = 0xffff;

// number of radix digits (bytes) in a key
constexpr unsigned key_digit_count = 8;

constexpr uint64_t
pack_key(
    alia_draw_target_id target,
    alia_z_index z,
    uint16_t clip,
    alia_draw_material_id material)
{
    return (uint64_t(target) << 48) | (uint64_t(z) << 32)
         | (uint64_t(clip) << 16) | uint64_t(material);
}

constexpr alia_draw_target_id
key_target(uint64_t key)
{
    return alia_draw_target_id(key >> 48);
}

constexpr alia_z_index
key_z(uint64_t key)
{
    return alia_z_index(key >> 32);
}

constexpr uint16_t
key_clip(uint64_t key)
{
    return uint16_t(key >> 16);
}

constexpr alia_draw_material_id
key_material(uint64_t key)
{
    return alia_draw_material_id(key);
}

// array capacities for one batching run
struct batch_capacities
{
    size_t commands;
    size_t scopes;
};

// Get the capacities for batching any surface of `list`. (These are bounds
// for the whole display list. That's simpler than counting the surface's
// share, and it's only a little more memory.)
batch_capacities
get_capacities(alia_display_list const* list)
{
    return batch_capacities{
        .commands = size_t(list->header_count),
        .scopes = size_t(list->scope_count),
    };
}

// Call `visit(index)` for each command in the subtree of `scope_index`, in
// paint order. Nested surfaces are skipped, since they're batched on their
// own.
template<class Visitor>
void
for_each_surface_command(
    alia_display_list const* list,
    alia_scope_index scope_index,
    Visitor& visit)
{
    for (alia_scope_item_index ii = list->scopes[scope_index].first_item;
         ii != ALIA_SCOPE_ITEM_INDEX_NONE;
         ii = list->scope_items[ii].next)
    {
        alia_display_scope_item const& item = list->scope_items[ii];
        if (item.child == ALIA_SCOPE_INDEX_NONE)
        {
            alia_command_index const end
                = item.first_command + item.command_count;
            for (alia_command_index i = item.first_command; i != end; ++i)
                visit(i);
        }
        else if (list->scopes[item.child].kind != ALIA_SCOPE_KIND_SURFACE)
        {
            for_each_surface_command(list, item.child, visit);
        }
    }
}

// Sort `count` entries of `entries` by key, using `spare` (which must have the
// same capacity) as the other buffer. Return whichever buffer holds the sorted
// result. `counts` must hold `key_digit_count * 256` entries.
keyed_command*
radix_sort(
    keyed_command* entries,
    keyed_command* spare,
    size_t count,
    uint32_t* counts)
{
    memset(counts, 0, key_digit_count * 256 * sizeof(uint32_t));
    for (size_t i = 0; i != count; ++i)
    {
        uint64_t const key = entries[i].key;
        for (unsigned d = 0; d != key_digit_count; ++d)
            ++counts[d * 256 + ((key >> (d * 8)) & 0xff)];
    }

    keyed_command* src = entries;
    keyed_command* dst = spare;
    for (unsigned d = 0; d != key_digit_count; ++d)
    {
        uint32_t* const digit_counts = counts + d * 256;

        // Skip digits that are the same for every key, which is common for
        // the target and Z bytes.
        uint64_t const first_digit
            = count != 0 ? (src[0].key >> (d * 8)) & 0xff : 0;
        if (digit_counts[first_digit] == count)
            continue;

        // Turn the counts into starting offsets.
        uint32_t offset = 0;
        for (unsigned b = 0; b != 256; ++b)
        {
            uint32_t const n = digit_counts[b];
            digit_counts[b] = offset;
            offset += n;
        }

        for (size_t i = 0; i != count; ++i)
        {
            unsigned const digit = (src[i].key >> (d * 8)) & 0xff;
            dst[digit_counts[digit]++] = src[i];
        }

        keyed_command* const t = src;
        src = dst;
        dst = t;
    }
    return src;
}

uint32_t
find_run(
    target_run const* runs, uint32_t run_count, alia_draw_target_id target)
{
    for (uint32_t i = 0; i != run_count; ++i)
    {
        if (runs[i].target == target)
            return i;
    }
    return UINT32_MAX;
}

// Order the target runs so that every source is painted before the targets
// that composite it, and write the result to `order`. Offscreen targets are
// preferred over the primary target when both are ready. Cycles are broken
// arbitrarily.
void
order_runs(
    target_run* runs,
    uint32_t run_count,
    target_edge const* edges,
    uint32_t edge_count,
    uint32_t* order)
{
    for (uint32_t e = 0; e != edge_count; ++e)
    {
        uint32_t const parent = find_run(runs, run_count, edges[e].dest);
        if (parent != UINT32_MAX
            && find_run(runs, run_count, edges[e].source) != UINT32_MAX)
        {
            ++runs[parent].pending_sources;
        }
    }

    for (uint32_t ordered_count = 0; ordered_count != run_count;
         ++ordered_count)
    {
        // Pick the best ready run. If nothing is ready, there's a cycle, so
        // pick any remaining run.
        uint32_t pick = UINT32_MAX;
        for (uint32_t i = 0; i != run_count; ++i)
        {
            target_run const& run = runs[i];
            if (run.ordered)
                continue;
            if (pick == UINT32_MAX)
            {
                pick = i;
                continue;
            }
            target_run const& best = runs[pick];
            bool const ready = run.pending_sources == 0;
            bool const best_ready = best.pending_sources == 0;
            if (ready != best_ready)
            {
                if (ready)
                    pick = i;
                continue;
            }
            if (best.target == ALIA_DRAW_TARGET_PRIMARY
                && run.target != ALIA_DRAW_TARGET_PRIMARY)
            {
                pick = i;
            }
        }

        target_run& chosen = runs[pick];
        chosen.ordered = true;
        order[ordered_count] = pick;
        for (uint32_t e = 0; e != edge_count; ++e)
        {
            if (edges[e].source != chosen.target)
                continue;
            uint32_t const parent = find_run(runs, run_count, edges[e].dest);
            if (parent != UINT32_MAX && runs[parent].pending_sources != 0)
                --runs[parent].pending_sources;
        }
    }
}

} // namespace

extern "C" {

size_t
alia_draw_batch_scratch_size(
    alia_display_list const* list, alia_surface_index surface)
{
    ALIA_ASSERT(list);
    if (surface >= list->surface_count)
        return 0;
    batch_capacities const cap = get_capacities(list);
    // This must match the allocations in `alia_draw_batch_surface`.
    return arena_array_bytes<uint16_t>(cap.scopes)
         + arena_array_bytes<alia_scope_index>(cap.commands)
         + 2 * arena_array_bytes<keyed_command>(cap.commands)
         + arena_array_bytes<uint32_t>(key_digit_count * 256)
         + arena_array_bytes<alia_command_index>(cap.commands)
         + arena_array_bytes<alia_draw_batch>(cap.commands)
         + arena_array_bytes<target_run>(cap.commands + 1)
         + arena_array_bytes<target_edge>(cap.commands)
         + arena_array_bytes<uint32_t>(cap.commands + 1);
}

alia_draw_batch_stats
alia_draw_batch_surface(
    alia_display_list const* list,
    alia_surface_index surface,
    alia_bump_allocator* scratch,
    alia_draw_batch_ops const* ops)
{
    ALIA_ASSERT(list && scratch && ops);
    alia_draw_batch_stats stats = {};
    if (surface >= list->surface_count)
        return stats;

    alia_scope_index const surface_scope = list->surfaces[surface].scope;
    batch_capacities const cap = get_capacities(list);

    // Renumber the clip scopes that the surface's commands reference.
    uint16_t* const clip_numbers
        = arena_alloc_array<uint16_t>(*scratch, cap.scopes);
    for (size_t i = 0; i != cap.scopes; ++i)
        clip_numbers[i] = unused_clip;
    auto mark_clip = [&](alia_command_index i) {
        alia_display_scope const& scope = list->scopes[list->headers[i].scope];
        clip_numbers[scope.clip_scope] = 0;
    };
    for_each_surface_command(list, surface_scope, mark_clip);
    alia_scope_index* const clip_scopes
        = arena_alloc_array<alia_scope_index>(*scratch, cap.commands);
    uint32_t clip_count = 0;
    for (size_t i = 0; i != cap.scopes; ++i)
    {
        if (clip_numbers[i] == unused_clip)
            continue;
        // 0xffff is reserved for unused slots.
        ALIA_ASSERT(clip_count < unused_clip);
        clip_numbers[i] = uint16_t(clip_count);
        clip_scopes[clip_count] = alia_scope_index(i);
        ++clip_count;
    }

    // Collect the commands that belong to the surface and sort them by batch
    // key.
    keyed_command* keyed
        = arena_alloc_array<keyed_command>(*scratch, cap.commands);
    keyed_command* const spare
        = arena_alloc_array<keyed_command>(*scratch, cap.commands);
    uint32_t* const radix_counts
        = arena_alloc_array<uint32_t>(*scratch, key_digit_count * 256);
    uint32_t command_count = 0;
    auto add_command = [&](alia_command_index i) {
        alia_draw_command_header const& header = list->headers[i];
        alia_display_scope const& scope = list->scopes[header.scope];
        keyed[command_count++] = keyed_command{
            .key = pack_key(
                scope.target,
                header.z,
                clip_numbers[scope.clip_scope],
                header.material),
            .index = i,
        };
    };
    for_each_surface_command(list, surface_scope, add_command);
    keyed = radix_sort(keyed, spare, command_count, radix_counts);

    alia_command_index* const sorted_indices
        = arena_alloc_array<alia_command_index>(*scratch, cap.commands);
    for (uint32_t i = 0; i != command_count; ++i)
        sorted_indices[i] = keyed[i].index;

    // Group the sorted commands into batches. Batches for the same target are
    // contiguous because the target is the most significant part of the key.
    alia_draw_batch* const batches
        = arena_alloc_array<alia_draw_batch>(*scratch, cap.commands);
    target_run* const runs
        = arena_alloc_array<target_run>(*scratch, cap.commands + 1);
    target_edge* const edges
        = arena_alloc_array<target_edge>(*scratch, cap.commands);
    uint32_t batch_count = 0;
    uint32_t run_count = 0;
    uint32_t edge_count = 0;
    alia_draw_execution_context const exec
        = {.list = list, .surface = surface};
    for (uint32_t begin = 0; begin != command_count;)
    {
        uint64_t const key = keyed[begin].key;
        uint32_t end = begin + 1;
        while (end != command_count && keyed[end].key == key)
            ++end;

        alia_draw_target_id const target = key_target(key);
        alia_draw_material_id const material = key_material(key);
        batches[batch_count++] = alia_draw_batch{
            .clip = list->resolved[clip_scopes[key_clip(key)]].clip,
            .z_index = key_z(key),
            .material_id = material,
            .count = end - begin,
            .command_indices = sorted_indices + begin,
        };

        if (run_count == 0 || runs[run_count - 1].target != target)
        {
            runs[run_count++] = target_run{
                .target = target,
                .ordered = false,
                .first_batch = batch_count - 1,
                .batch_end = batch_count,
                .pending_sources = 0,
            };
        }
        else
        {
            runs[run_count - 1].batch_end = batch_count;
        }

        // Note which targets this batch composites.
        if (material == ALIA_DRAW_TARGET_MATERIAL_ID)
        {
            for (uint32_t j = begin; j != end; ++j)
            {
                auto const* blit
                    = static_cast<alia_draw_target_command const*>(
                        alia_draw_command_payload(
                            &exec, &list->headers[keyed[j].index]));
                edges[edge_count++]
                    = target_edge{.source = blit->source, .dest = target};
            }
        }

        begin = end;
    }

    // Make sure the primary target is always bound, even when it's empty.
    if (find_run(runs, run_count, ALIA_DRAW_TARGET_PRIMARY) == UINT32_MAX)
    {
        runs[run_count++] = target_run{
            .target = ALIA_DRAW_TARGET_PRIMARY,
            .ordered = false,
            .first_batch = 0,
            .batch_end = 0,
            .pending_sources = 0,
        };
    }

    uint32_t* const order
        = arena_alloc_array<uint32_t>(*scratch, cap.commands + 1);
    order_runs(runs, run_count, edges, edge_count, order);

    for (uint32_t i = 0; i != run_count; ++i)
    {
        target_run const& run = runs[order[i]];
        if (ops->begin_target)
            ops->begin_target(ops->user, run.target);
        if (ops->draw_batch)
        {
            for (uint32_t b = run.first_batch; b != run.batch_end; ++b)
                ops->draw_batch(ops->user, &exec, &batches[b]);
        }
    }

    stats.command_count = command_count;
    stats.batch_count = batch_count;
    stats.target_count = run_count;
    return stats;
}

} // extern "C"
