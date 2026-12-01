#ifndef ALIA_ABI_UI_DRAWING_BATCHING_H
#define ALIA_ABI_UI_DRAWING_BATCHING_H

#include <alia/abi/base/arena.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/commands.h>

ALIA_EXTERN_C_BEGIN

// This file provides an optional helper for GPU renderers. It sorts the draw
// commands of a surface into batches that share a draw target, Z index, clip
// and material, then orders the draw targets so that each one is painted
// before any target that composites it, and finally issues the batches in that
// order.
//
// The core never batches on its own. Renderers that don't need batching
// (or that batch differently) can ignore this entirely.
//
// Batching doesn't allocate. All of its working memory comes from a bump
// allocator that the caller provides.

// callbacks that receive the batches of a surface
typedef struct alia_draw_batch_ops
{
    // Begin drawing into `target`. For offscreen targets, this should also
    // clear the target.
    void (*begin_target)(void* user, alia_draw_target_id target);

    // Draw one batch into the current target.
    void (*draw_batch)(
        void* user,
        alia_draw_execution_context const* exec,
        alia_draw_batch const* batch);

    void* user;
} alia_draw_batch_ops;

// statistics from one batching run
typedef struct alia_draw_batch_stats
{
    uint32_t command_count;
    uint32_t batch_count;
    uint32_t target_count;
} alia_draw_batch_stats;

// Get an upper bound on the number of bytes of scratch memory that
// `alia_draw_batch_surface` needs for `surface` of `list`. This is only needed
// by callers that provide a fixed buffer. A pool-backed allocator can just
// grow as needed.
size_t
alia_draw_batch_scratch_size(
    alia_display_list const* list, alia_surface_index surface);

// Batch the draw commands that belong to `surface` and issue them through
// `ops`. Working memory is allocated from `scratch`. It's only needed for the
// duration of the call, so the caller is free to rewind or reset `scratch`
// afterwards. (The cursor is left at the end of what was used, so that pool
// usage can be published as usual.)
alia_draw_batch_stats
alia_draw_batch_surface(
    alia_display_list const* list,
    alia_surface_index surface,
    alia_bump_allocator* scratch,
    alia_draw_batch_ops const* ops);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DRAWING_BATCHING_H */
