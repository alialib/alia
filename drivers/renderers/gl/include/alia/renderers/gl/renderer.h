#ifndef ALIA_RENDERERS_GL_RENDERER_H
#define ALIA_RENDERERS_GL_RENDERER_H

#include <alia/abi/base/memory.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/shader.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/system/api.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_gl_renderer alia_gl_renderer;

// GL renderer pool name - The value is not a pool ID.
typedef enum alia_gl_pool
{
    ALIA_GL_POOL_RECT_INSTANCES = 0,
    ALIA_GL_POOL_BATCH_SCRATCH,
} alia_gl_pool;

// Get the pool ID registered for `name`.
alia_memory_pool_id
alia_gl_renderer_pool(alia_gl_renderer* renderer, alia_gl_pool name);

alia_struct_spec
alia_gl_renderer_object_spec(void);

// Zero-initialize renderer storage. Does not touch GL; call
// `alia_gl_renderer_attach` once a context is current.
alia_gl_renderer*
alia_gl_renderer_init(void* object_storage);

// Create GPU resources and register the built-in primitive material.
// Requires an active GL context.
void
alia_gl_renderer_attach(alia_gl_renderer* renderer, alia_ui_system* ui);

void
alia_gl_renderer_upload_msdf_atlas(
    alia_gl_renderer* renderer, alia_msdf_atlas_image const* image);

// Native-source hatch: compile `fragment_shader_source` (body-only; version
// prepended) and register. Prefer `alia_ui_register_shader` with format
// `ALIA_FOURCC('G','L','E','S')` for portable registration.
//
// Portable / Slang-baked GLSL should declare two std140 UBOs (bindings set
// via the API): a 32-byte frame block and a user-params block.
// Legacy hatch shaders may instead use `uniform vec4 alia_shader_region` /
// `alia_shader_surface` plus `layout(std140) uniform AliaShaderParams { ...
// }`.

// UTF-8 GLSL ES fragment source FourCC (body-only; version prepended).
#define ALIA_GL_SHADER_FORMAT ALIA_FOURCC('G', 'L', 'E', 'S')

typedef struct alia_gl_shader_desc
{
    char const* fragment_shader_source;
    size_t params_size;
} alia_gl_shader_desc;

int
alia_gl_shader_register(
    alia_gl_renderer* renderer,
    alia_gl_shader_desc const* desc,
    alia_draw_material_id* out_material_id);

// Release GPU resources owned by the renderer. Does not free `object_storage`.
void
alia_gl_renderer_destroy(alia_gl_renderer* renderer);

ALIA_EXTERN_C_END

#endif /* ALIA_RENDERERS_GL_RENDERER_H */
