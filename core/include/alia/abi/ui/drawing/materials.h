#ifndef ALIA_ABI_UI_DRAWING_MATERIALS_H
#define ALIA_ABI_UI_DRAWING_MATERIALS_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/drawing/commands.h>

ALIA_EXTERN_C_BEGIN

// Every draw command has a material, which says how the renderer should draw
// it (and how to interpret its payload). The built-in materials have fixed
// IDs. Custom materials (such as registered shaders) get IDs from
// `alia_material_alloc_ids`.

typedef struct alia_ui_system alia_ui_system;

// built-in material IDs
enum
{
    ALIA_PRIMITIVE_MATERIAL_ID = 0,
    // Composite a draw target texture into the current target.
    ALIA_DRAW_TARGET_MATERIAL_ID = 1,
    // MSDF glyph runs
    ALIA_MSDF_MATERIAL_ID = 2,
    // runs of text that the renderer shapes and rasterizes itself (see
    // `alia/abi/ui/drawing/text_runs.h`)
    ALIA_TEXT_RUN_MATERIAL_ID = 3,
    // TODO: monospaced/variable-width debug text material IDs
    ALIA_BUILTIN_MATERIAL_COUNT = 4,
};

// Allocate `count` consecutive IDs for custom materials and return the first.
alia_draw_material_id
alia_material_alloc_ids(alia_ui_system* system, uint32_t count);

// callback that draws one batch of a material - Renderers commonly keep a
// table of these, indexed by material ID (see
// `alia/abi/ui/drawing/batching.h`).
typedef void (*alia_material_draw_fn)(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch);

typedef struct alia_material_vtable
{
    alia_material_draw_fn draw_batch;
} alia_material_vtable;

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DRAWING_MATERIALS_H */
