#ifndef ALIA_ABI_UI_DRAWING_COMMANDS_H
#define ALIA_ABI_UI_DRAWING_COMMANDS_H

#include <alia/abi/base/arena.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/ids.h>

ALIA_EXTERN_C_BEGIN

// Note that everything that emits draw commands (including the primitive,
// text, shader and draw target functions) may only be called during a pass
// that outputs draw commands, i.e., when `alia_is_draw_pass(ctx)` is true.
// Widgets are expected to check this once before preparing anything to draw.
// Draw allocation never fails. (Running out of memory is handled by the memory
// system's exhaustion handler.)

// Determine if the current pass outputs draw commands.
static inline bool
alia_is_draw_pass(alia_ui_context* ctx)
{
    return ctx->output && (ctx->output->flags & ALIA_OUTPUT_DRAW) != 0;
}

// state that is available to materials while a surface is drawn
typedef struct alia_draw_execution_context
{
    alia_display_list const* list;
    // surface being drawn
    alia_surface_index surface;
} alia_draw_execution_context;

// one sorted run of commands that share target, Z, clip and material
typedef struct alia_draw_batch
{
    // effective clip for this batch, in the coordinates of its draw target
    alia_box clip;
    alia_z_index z_index;
    alia_draw_material_id material_id;
    uint32_t count;
    // indices into `exec->list->headers`, in the order that the commands were
    // issued
    alia_command_index const* command_indices;
} alia_draw_batch;

// Resolve a box in the local space of `scope` into the coordinates of its
// draw target.
static inline alia_box
alia_draw_resolve_box(
    alia_draw_execution_context const* exec,
    alia_scope_index scope,
    alia_box local)
{
    ALIA_ASSERT(exec && scope < exec->list->scope_count);
    return alia_box_translate(local, exec->list->resolved[scope].origin);
}

// Return a pointer to the payload bytes for `header`.
static inline void const*
alia_draw_command_payload(
    alia_draw_execution_context const* exec,
    alia_draw_command_header const* header)
{
    ALIA_ASSERT(exec && header);
    return exec->list->payloads + header->payload_offset;
}

static inline alia_draw_id
alia_draw_header_id(alia_draw_command_header const* header)
{
    return header->draw_id;
}

// Allocate a draw command payload with `ALIA_MIN_ALIGN` alignment and return
// a pointer to it in the shared payload arena. The matching header is appended
// automatically.
void*
alia_draw_command_alloc(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_draw_material_id material_id,
    size_t size);

// Allocate `size` additional bytes in the payload arena (e.g., for
// variable-length data that a command's payload points to). The bytes remain
// valid as long as the display list that they belong to.
void*
alia_draw_payload_alloc(alia_ui_context* ctx, size_t size);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DRAWING_COMMANDS_H */
