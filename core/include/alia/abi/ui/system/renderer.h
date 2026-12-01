#ifndef ALIA_ABI_UI_SYSTEM_RENDERER_H
#define ALIA_ABI_UI_SYSTEM_RENDERER_H

#include <alia/abi/base/geometry.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/shader.h>
#include <alia/abi/ui/drawing/targets.h>
#include <alia/abi/ui/msdf.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_ui_system alia_ui_system;

// `alia_renderer_ops` is the interface to a renderer. A renderer draws the
// surfaces of one kind. The GPU renderer also owns the GPU resources that
// widgets refer to (shaders, the MSDF atlas and offscreen draw targets).
// Null callbacks are treated as no-ops.
typedef struct alia_renderer_ops
{
    // Draw `surface` of `list`. The surface's commands are the ones in its
    // subtree whose scopes belong to it (see `alia_display_scope::surface`).
    void (*render)(
        void* user, alia_display_list const* list, alia_surface_index surface);

    void (*upload_msdf_atlas)(void* user, alia_msdf_atlas_image const* image);

    // Register a portable shader. Return 0 on success.
    int (*register_shader)(
        void* user,
        alia_shader_desc const* desc,
        alia_draw_material_id* out_material_id);

    // Create/destroy/resize an offscreen draw target.
    alia_draw_target_id (*draw_target_create)(void* user);
    void (*draw_target_destroy)(void* user, alia_draw_target_id target);
    void (*draw_target_ensure_size)(
        void* user, alia_draw_target_id target, alia_vec2i size);

    // user data for the renderer
    void* user;
} alia_renderer_ops;

// Install (or clear, when `ops` is NULL) the renderer for surfaces of `kind`
// (ALIA_SURFACE_KIND_*).
void
alia_ui_system_set_renderer(
    alia_ui_system* ui, alia_surface_kind kind, alia_renderer_ops const* ops);

// Get the renderer that's installed for surfaces of `kind`.
// (If there isn't one, this returns an 'empty' renderer whose callbacks are
// all NULL.)
alia_renderer_ops const*
alia_ui_system_get_renderer(alia_ui_system const* ui, alia_surface_kind kind);

// Render the latest display list that includes draw commands. If there isn't
// one, or if the surface size or display metrics have changed since it was
// built, build a new one first. Each surface is drawn by the renderer
// installed for its kind.
void
alia_ui_render(alia_ui_system* system);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_SYSTEM_RENDERER_H */
