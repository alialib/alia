#ifndef ALIA_RENDERERS_D3D11_RENDERER_H
#define ALIA_RENDERERS_D3D11_RENDERER_H

#include <alia/abi/base/memory.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/shader.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/system/api.h>

struct ID3D11Device;
struct ID3D11DeviceContext;

ALIA_EXTERN_C_BEGIN

typedef struct alia_d3d11_renderer alia_d3d11_renderer;

// D3D11 renderer pool name - The value is not a pool ID.
typedef enum alia_d3d11_pool
{
    ALIA_D3D11_POOL_RECT_INSTANCES = 0,
    ALIA_D3D11_POOL_BATCH_SCRATCH,
} alia_d3d11_pool;

// Get the pool ID registered for `name`.
alia_memory_pool_id
alia_d3d11_renderer_pool(alia_d3d11_renderer* renderer, alia_d3d11_pool name);

alia_struct_spec
alia_d3d11_renderer_object_spec(void);

alia_d3d11_renderer*
alia_d3d11_renderer_init(void* object_storage);

// Create GPU resources and register ALIA_PRIMITIVE_MATERIAL_ID.
// Device/context must outlive the renderer.
void
alia_d3d11_renderer_attach(
    alia_d3d11_renderer* renderer,
    alia_ui_system* ui,
    ID3D11Device* device,
    ID3D11DeviceContext* context);

void
alia_d3d11_renderer_upload_msdf_atlas(
    alia_d3d11_renderer* renderer, alia_msdf_atlas_image const* image);

// Native-source hatch: compile HLSL to DXBC and register. Prefer
// `alia_ui_register_shader` with format `ALIA_FOURCC('D','X','B','C')` for
// portable registration. The pixel shader should declare:
//   cbuffer AliaShaderFrame : register(b0) {
//     float4 alia_shader_region;  // xy=min, zw=size (Alia surface space)
//     float4 alia_shader_surface; // xy=surface size in pixels
//   };
//   cbuffer AliaShaderParams : register(b1) {
//       /* user params, params_size bytes */
//   };

// DXBC SM5 pixel-shader bytecode FourCC accepted by this renderer.
#define ALIA_D3D11_SHADER_FORMAT ALIA_FOURCC('D', 'X', 'B', 'C')

typedef struct alia_d3d11_shader_desc
{
    char const* pixel_shader_hlsl;
    char const* entry_point; // optional; defaults to "ps_main"
    size_t params_size;
} alia_d3d11_shader_desc;

int
alia_d3d11_shader_register(
    alia_d3d11_renderer* renderer,
    alia_d3d11_shader_desc const* desc,
    alia_draw_material_id* out_material_id);

void
alia_d3d11_renderer_destroy(alia_d3d11_renderer* renderer);

ALIA_EXTERN_C_END

#endif /* ALIA_RENDERERS_D3D11_RENDERER_H */
