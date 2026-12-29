#include <alia/renderers/d3d11/renderer.h>

#include <alia/abi/base/arena.h>
#include <alia/abi/panic.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/drawing/batching.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/drawing/shader.h>
#include <alia/abi/ui/drawing/targets.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/impl/base/arena.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d11.h>

// built-in shaders, compiled to DXBC by fxc at build time (see
// CMakeLists.txt) - Each header defines a `BYTE` array named after its file.
#include "blit_ps_main.h"
#include "blit_vs_main.h"
#include "primitives_ps_main.h"
#include "primitives_vs_main.h"
#include "user_shader_vs_vs_main.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

struct alia_d3d11_renderer;

struct d3d11_user_shader_slot
{
    alia_d3d11_renderer* renderer = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11Buffer* params_cb = nullptr;
    size_t params_size = 0;
    size_t cb_bytes = 0;
};

struct d3d11_offscreen_target
{
    bool in_use = false;
    uint32_t width = 0;
    uint32_t height = 0;
    ID3D11Texture2D* tex = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
};

// material implementation registered with the renderer
struct d3d11_material
{
    alia_material_draw_fn draw_batch = nullptr;
    void* user = nullptr;
};

struct alia_d3d11_renderer
{
    // material implementations, indexed by material ID
    std::vector<d3d11_material> materials;
    // size of the surface that's currently being rendered
    alia_vec2i surface_size = {0, 0};

    alia_ui_system* system = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;

    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* layout = nullptr;
    ID3D11Buffer* quad_vb = nullptr;
    ID3D11Buffer* instance_vb = nullptr;
    ID3D11Buffer* constants = nullptr;
    ID3D11BlendState* blend = nullptr;
    ID3D11RasterizerState* rasterizer = nullptr;
    ID3D11DepthStencilState* depth = nullptr;

    ID3D11Texture2D* msdf_atlas = nullptr;
    ID3D11ShaderResourceView* msdf_srv = nullptr;
    ID3D11SamplerState* msdf_sampler = nullptr;

    UINT instance_capacity = 0;
    // pool ID for rectangle instances filled during a primitive draw
    alia_memory_pool_id rect_instance_pool = 0;
    // pool ID for the scratch memory that batching uses while rendering a
    // surface
    alia_memory_pool_id batch_scratch_pool = 0;
    // whether the pools above are registered
    bool pools_registered = false;

    // Shared user-shader geometry; each registered shader is its own material.
    ID3D11VertexShader* user_shader_vs = nullptr;
    ID3D11InputLayout* user_shader_layout = nullptr;
    ID3D11Buffer* user_shader_quad_vb = nullptr;
    ID3D11BlendState* user_shader_blend = nullptr;
    // Stock frame CB (region + surface) bound at b0 for all user shaders.
    ID3D11Buffer* user_shader_frame_cb = nullptr;
    std::vector<std::unique_ptr<d3d11_user_shader_slot>> user_shaders;

    // Offscreen draw targets. Slot 0 is unused (ALIA_DRAW_TARGET_PRIMARY).
    std::vector<d3d11_offscreen_target> draw_targets;
    // render targets captured when a render begins - Binding the primary
    // target restores these.
    ID3D11RenderTargetView* pass_rtv = nullptr;
    ID3D11DepthStencilView* pass_dsv = nullptr;

    ID3D11VertexShader* blit_vs = nullptr;
    ID3D11PixelShader* blit_ps = nullptr;
    ID3D11InputLayout* blit_layout = nullptr;
    ID3D11Buffer* blit_cb = nullptr;
    ID3D11SamplerState* blit_sampler = nullptr;
};

namespace {

// per-instance data for the primitive pipeline - The input layout in
// `renderer_init_gpu` and the HLSL in shaders/primitives.hlsl must match this.
struct primitive_instance
{
    float min[2];
    float size[2];
    uint8_t color[4];
    int primitive_type;
    float data_a[4];
    float data_b[4];
};
static_assert(sizeof(primitive_instance) == 56, "unexpected instance padding");

// instance-type tag for MSDF glyphs in the combined analytic/MSDF shader -
// Keep this in sync with the HLSL branch on `primitive_type & 255 == 3`.
enum
{
    k_instance_type_msdf_glyph = 3
};

// constant buffer for the primitive pipeline
struct constants_cb
{
    float projection[16];
};

// constant buffer for the blit pipeline
struct blit_cb_data
{
    float projection[16];
    float dest_min[2];
    float dest_size[2];
    float opacity;
    float pad[3];
};

// stock constant buffer bound at b0 for all user shaders (see renderer.h)
struct user_shader_frame_cb_data
{
    float region[4];
    float surface[4];
};

// Create a dynamic constant buffer of `size` bytes.
HRESULT
create_dynamic_cb(ID3D11Device* device, UINT size, ID3D11Buffer** buffer)
{
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = size;
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return device->CreateBuffer(&desc, nullptr, buffer);
}

// Replace the contents of the dynamic buffer `buffer` with `size` bytes from
// `data`.
bool
write_dynamic_buffer(
    ID3D11DeviceContext* ctx,
    ID3D11Buffer* buffer,
    void const* data,
    size_t size)
{
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        return false;
    std::memcpy(mapped.pData, data, size);
    ctx->Unmap(buffer, 0);
    return true;
}

// Restrict rendering to `clip` (in surface pixels) by making it both the
// viewport and the scissor rect.
void
bind_clip(ID3D11DeviceContext* ctx, alia_box const& clip)
{
    D3D11_VIEWPORT vp{};
    vp.TopLeftX = clip.min.x;
    vp.TopLeftY = clip.min.y;
    vp.Width = clip.size.x;
    vp.Height = clip.size.y;
    vp.MinDepth = 0.f;
    vp.MaxDepth = 1.f;
    ctx->RSSetViewports(1, &vp);

    D3D11_RECT scissor{
        LONG(clip.min.x),
        LONG(clip.min.y),
        LONG(clip.min.x + clip.size.x),
        LONG(clip.min.y + clip.size.y)};
    ctx->RSSetScissorRects(1, &scissor);
}

// Compute the orthographic projection (column-major) that maps `clip` (in
// surface pixels) onto the viewport set by `bind_clip`.
void
clip_projection(alia_box const& clip, float out[16])
{
    float const l = clip.min.x;
    float const r = clip.min.x + clip.size.x;
    float const t = clip.min.y;
    float const b = clip.min.y + clip.size.y;
    float const n = -1.f;
    float const f = 1.f;
    float const m[16] = {
        2.f / (r - l),
        0.f,
        0.f,
        0.f,
        0.f,
        2.f / (t - b),
        0.f,
        0.f,
        0.f,
        0.f,
        -2.f / (f - n),
        0.f,
        -(r + l) / (r - l),
        -(t + b) / (t - b),
        -(f + n) / (f - n),
        1.f};
    std::memcpy(out, m, sizeof(m));
}

template<class T>
void
release_t(T*& p)
{
    if (p)
    {
        p->Release();
        p = nullptr;
    }
}

bool
renderer_init_gpu(alia_d3d11_renderer* renderer)
{
    ID3D11Device* device = renderer->device;
    HRESULT hr = device->CreateVertexShader(
        k_primitives_vs_main,
        sizeof(k_primitives_vs_main),
        nullptr,
        &renderer->vs);
    if (FAILED(hr))
        return false;
    hr = device->CreatePixelShader(
        k_primitives_ps_main,
        sizeof(k_primitives_ps_main),
        nullptr,
        &renderer->ps);
    if (FAILED(hr))
        return false;

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION",
         0,
         DXGI_FORMAT_R32G32_FLOAT,
         0,
         0,
         D3D11_INPUT_PER_VERTEX_DATA,
         0},
        {"I_POS",
         0,
         DXGI_FORMAT_R32G32_FLOAT,
         1,
         offsetof(primitive_instance, min),
         D3D11_INPUT_PER_INSTANCE_DATA,
         1},
        {"I_SIZE",
         0,
         DXGI_FORMAT_R32G32_FLOAT,
         1,
         offsetof(primitive_instance, size),
         D3D11_INPUT_PER_INSTANCE_DATA,
         1},
        {"I_COLOR",
         0,
         DXGI_FORMAT_R8G8B8A8_UNORM,
         1,
         offsetof(primitive_instance, color),
         D3D11_INPUT_PER_INSTANCE_DATA,
         1},
        {"I_TYPE",
         0,
         DXGI_FORMAT_R32_SINT,
         1,
         offsetof(primitive_instance, primitive_type),
         D3D11_INPUT_PER_INSTANCE_DATA,
         1},
        {"I_DATA_A",
         0,
         DXGI_FORMAT_R32G32B32A32_FLOAT,
         1,
         offsetof(primitive_instance, data_a),
         D3D11_INPUT_PER_INSTANCE_DATA,
         1},
        {"I_DATA_B",
         0,
         DXGI_FORMAT_R32G32B32A32_FLOAT,
         1,
         offsetof(primitive_instance, data_b),
         D3D11_INPUT_PER_INSTANCE_DATA,
         1},
    };
    hr = device->CreateInputLayout(
        layout,
        UINT(sizeof(layout) / sizeof(layout[0])),
        k_primitives_vs_main,
        sizeof(k_primitives_vs_main),
        &renderer->layout);
    if (FAILED(hr))
        return false;

    float quad[] = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f, 1.f};
    D3D11_BUFFER_DESC vb_desc{};
    vb_desc.ByteWidth = sizeof(quad);
    vb_desc.Usage = D3D11_USAGE_IMMUTABLE;
    vb_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vb_data{quad, 0, 0};
    hr = device->CreateBuffer(&vb_desc, &vb_data, &renderer->quad_vb);
    if (FAILED(hr))
        return false;

    hr = create_dynamic_cb(device, sizeof(constants_cb), &renderer->constants);
    if (FAILED(hr))
        return false;

    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0].BlendEnable = TRUE;
    blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = device->CreateBlendState(&blend, &renderer->blend);
    if (FAILED(hr))
        return false;

    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    rs.DepthClipEnable = TRUE;
    rs.ScissorEnable = TRUE;
    hr = device->CreateRasterizerState(&rs, &renderer->rasterizer);
    if (FAILED(hr))
        return false;

    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable = FALSE;
    ds.StencilEnable = FALSE;
    hr = device->CreateDepthStencilState(&ds, &renderer->depth);
    if (FAILED(hr))
        return false;

    D3D11_SAMPLER_DESC samp{};
    samp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samp.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.MaxLOD = D3D11_FLOAT32_MAX;
    hr = device->CreateSamplerState(&samp, &renderer->msdf_sampler);
    if (FAILED(hr))
        return false;

    hr = device->CreateVertexShader(
        k_blit_vs_main, sizeof(k_blit_vs_main), nullptr, &renderer->blit_vs);
    if (FAILED(hr))
        return false;
    hr = device->CreatePixelShader(
        k_blit_ps_main, sizeof(k_blit_ps_main), nullptr, &renderer->blit_ps);
    if (FAILED(hr))
        return false;
    D3D11_INPUT_ELEMENT_DESC blit_layout_desc[] = {
        {"POSITION",
         0,
         DXGI_FORMAT_R32G32_FLOAT,
         0,
         0,
         D3D11_INPUT_PER_VERTEX_DATA,
         0},
    };
    hr = device->CreateInputLayout(
        blit_layout_desc,
        1,
        k_blit_vs_main,
        sizeof(k_blit_vs_main),
        &renderer->blit_layout);
    if (FAILED(hr))
        return false;

    hr = create_dynamic_cb(device, sizeof(blit_cb_data), &renderer->blit_cb);
    if (FAILED(hr))
        return false;

    hr = device->CreateSamplerState(&samp, &renderer->blit_sampler);
    if (FAILED(hr))
        return false;

    // Slot 0 reserved for ALIA_DRAW_TARGET_PRIMARY.
    renderer->draw_targets.resize(1);

    renderer->rect_instance_pool = alia_memory_register_pool(
        alia_ui_memory(renderer->system),
        "d3d11_renderer/instances",
        ALIA_MEMORY_POOL_ARENA,
        ALIA_MEMORY_PASS_LOCAL);
    renderer->batch_scratch_pool = alia_memory_register_pool(
        alia_ui_memory(renderer->system),
        "d3d11_renderer/scratch",
        ALIA_MEMORY_POOL_ARENA,
        ALIA_MEMORY_PASS_LOCAL);
    renderer->pools_registered = true;
    return true;
}

bool
ensure_instance_capacity(alia_d3d11_renderer* renderer, UINT count)
{
    if (count <= renderer->instance_capacity && renderer->instance_vb)
        return true;

    release_t(renderer->instance_vb);
    UINT capacity
        = renderer->instance_capacity ? renderer->instance_capacity : 64;
    while (capacity < count)
        capacity *= 2;

    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = capacity * sizeof(primitive_instance);
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    HRESULT hr = renderer->device->CreateBuffer(
        &desc, nullptr, &renderer->instance_vb);
    if (FAILED(hr))
        return false;
    renderer->instance_capacity = capacity;
    return true;
}

void
release_offscreen_target(d3d11_offscreen_target& target)
{
    release_t(target.srv);
    release_t(target.rtv);
    release_t(target.tex);
    target.width = 0;
    target.height = 0;
}

bool
ensure_offscreen_target(
    alia_d3d11_renderer* renderer,
    d3d11_offscreen_target& target,
    uint32_t width,
    uint32_t height)
{
    if (width == 0 || height == 0)
        return false;
    if (target.tex && target.width == width && target.height == height)
        return true;

    release_offscreen_target(target);

    // TYPELESS so we can create sRGB RTV/SRV views (same linear->sRGB encode
    // path as the swapchain backbuffer).
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = renderer->device->CreateTexture2D(&td, nullptr, &target.tex);
    if (FAILED(hr) || !target.tex)
    {
        std::fprintf(
            stderr,
            "[alia d3d11] CreateTexture2D failed: 0x%08lx\n",
            (unsigned long) hr);
        return false;
    }

    D3D11_RENDER_TARGET_VIEW_DESC rtv_desc{};
    rtv_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    rtv_desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    hr = renderer->device->CreateRenderTargetView(
        target.tex, &rtv_desc, &target.rtv);
    if (FAILED(hr) || !target.rtv)
    {
        std::fprintf(
            stderr,
            "[alia d3d11] CreateRenderTargetView failed: 0x%08lx\n",
            (unsigned long) hr);
        release_offscreen_target(target);
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc{};
    srv_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srv_desc.Texture2D.MipLevels = 1;
    hr = renderer->device->CreateShaderResourceView(
        target.tex, &srv_desc, &target.srv);
    if (FAILED(hr) || !target.srv)
    {
        std::fprintf(
            stderr,
            "[alia d3d11] CreateShaderResourceView failed: 0x%08lx\n",
            (unsigned long) hr);
        release_offscreen_target(target);
        return false;
    }

    target.width = width;
    target.height = height;
    return true;
}

d3d11_offscreen_target*
offscreen_target_slot(alia_d3d11_renderer* renderer, alia_draw_target_id id)
{
    if (id == ALIA_DRAW_TARGET_PRIMARY || id >= renderer->draw_targets.size())
        return nullptr;
    d3d11_offscreen_target& slot = renderer->draw_targets[id];
    if (!slot.in_use)
        return nullptr;
    return &slot;
}

alia_draw_target_id
d3d11_draw_target_create(void* user)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    for (size_t i = 1; i < renderer->draw_targets.size(); ++i)
    {
        if (!renderer->draw_targets[i].in_use)
        {
            renderer->draw_targets[i] = {};
            renderer->draw_targets[i].in_use = true;
            return alia_draw_target_id(i);
        }
    }
    if (renderer->draw_targets.size() >= 0xffff)
        return ALIA_DRAW_TARGET_PRIMARY;
    alia_draw_target_id const id
        = alia_draw_target_id(renderer->draw_targets.size());
    d3d11_offscreen_target slot{};
    slot.in_use = true;
    renderer->draw_targets.push_back(slot);
    return id;
}

void
d3d11_draw_target_destroy(void* user, alia_draw_target_id target)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    if (target == ALIA_DRAW_TARGET_PRIMARY
        || target >= renderer->draw_targets.size())
        return;
    release_offscreen_target(renderer->draw_targets[target]);
    renderer->draw_targets[target] = {};
}

void
d3d11_draw_target_ensure_size(
    void* user, alia_draw_target_id target, alia_vec2i size)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    if (target == ALIA_DRAW_TARGET_PRIMARY
        || target >= renderer->draw_targets.size())
        return;
    if (size.x <= 0 || size.y <= 0)
        return;
    if (!ensure_offscreen_target(
            renderer,
            renderer->draw_targets[target],
            uint32_t(size.x),
            uint32_t(size.y)))
    {
        std::fprintf(
            stderr,
            "[alia d3d11] draw_target_ensure_size failed for %u (%d x %d)\n",
            unsigned(target),
            size.x,
            size.y);
    }
}

void
d3d11_draw_pass_begin(void* user)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    release_t(renderer->pass_rtv);
    release_t(renderer->pass_dsv);
    renderer->context->OMGetRenderTargets(
        1, &renderer->pass_rtv, &renderer->pass_dsv);
}

void
d3d11_draw_pass_end(void* user)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    if (renderer->pass_rtv)
        renderer->context->OMSetRenderTargets(
            1, &renderer->pass_rtv, renderer->pass_dsv);
    release_t(renderer->pass_rtv);
    release_t(renderer->pass_dsv);
}

void
d3d11_draw_target_bind(void* user, alia_draw_target_id target)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    ID3D11ShaderResourceView* null_srv[1] = {nullptr};
    renderer->context->PSSetShaderResources(0, 1, null_srv);

    if (target == ALIA_DRAW_TARGET_PRIMARY)
    {
        if (renderer->pass_rtv)
            renderer->context->OMSetRenderTargets(
                1, &renderer->pass_rtv, renderer->pass_dsv);
        return;
    }

    d3d11_offscreen_target* slot = offscreen_target_slot(renderer, target);
    if (!slot || !slot->rtv)
    {
        std::fprintf(
            stderr,
            "[alia d3d11] draw_target_bind: target %u has no RTV\n",
            unsigned(target));
        if (renderer->pass_rtv)
            renderer->context->OMSetRenderTargets(
                1, &renderer->pass_rtv, renderer->pass_dsv);
        return;
    }
    renderer->context->OMSetRenderTargets(1, &slot->rtv, nullptr);
}

void
d3d11_draw_target_clear(
    void* user, alia_draw_target_id target, float const rgba[4])
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    d3d11_offscreen_target* slot = offscreen_target_slot(renderer, target);
    if (!slot || !slot->rtv)
        return;
    renderer->context->ClearRenderTargetView(slot->rtv, rgba);
}

// Bind `target`, clearing it first if it's offscreen.
void
d3d11_begin_target(void* user, alia_draw_target_id target)
{
    d3d11_draw_target_bind(user, target);
    if (target != ALIA_DRAW_TARGET_PRIMARY)
    {
        float const transparent[4] = {0.f, 0.f, 0.f, 0.f};
        d3d11_draw_target_clear(user, target, transparent);
    }
}

void
set_material(
    alia_d3d11_renderer* renderer,
    alia_draw_material_id id,
    alia_material_draw_fn draw_batch,
    void* user)
{
    if (id >= renderer->materials.size())
        renderer->materials.resize(size_t(id) + 1);
    renderer->materials[id]
        = d3d11_material{.draw_batch = draw_batch, .user = user};
}

void
d3d11_draw_batch(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    if (batch->material_id >= renderer->materials.size())
        return;
    d3d11_material const& material = renderer->materials[batch->material_id];
    if (material.draw_batch)
        material.draw_batch(material.user, exec, batch);
}

// Render one surface of a display list into the currently bound render
// target.
void
d3d11_render(
    void* user, alia_display_list const* list, alia_surface_index surface)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    if (!renderer || !renderer->context || surface >= list->surface_count)
        return;

    alia_vec2f const size = list->surfaces[surface].bounds.size;
    renderer->surface_size = {int(size.x + 0.5f), int(size.y + 0.5f)};
    if (renderer->surface_size.x <= 0 || renderer->surface_size.y <= 0)
        return;

    d3d11_draw_pass_begin(renderer);
    alia_draw_batch_ops const ops = {
        .begin_target = d3d11_begin_target,
        .draw_batch = d3d11_draw_batch,
        .user = renderer,
    };
    alia_memory_system* memory = alia_ui_memory(renderer->system);
    alia_arena_allocator scratch
        = alia_memory_open_arena(memory, renderer->batch_scratch_pool);
    alia_draw_batch_surface(list, surface, &scratch, &ops);
    alia_memory_commit_arena(memory, renderer->batch_scratch_pool, &scratch);
    d3d11_draw_pass_end(renderer);
}

void
render_draw_target_command_list(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    if (!batch || batch->count == 0)
        return;
    if (!renderer->blit_vs || !renderer->blit_ps || !renderer->blit_cb)
        return;

    alia_box const* clip = &batch->clip;
    if (clip->size.x <= 0.f || clip->size.y <= 0.f)
        return;

    ID3D11DeviceContext* ctx = renderer->context;
    bind_clip(ctx, *clip);
    float projection[16];
    clip_projection(*clip, projection);

    ctx->IASetInputLayout(renderer->blit_layout);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    UINT stride = sizeof(float) * 2;
    UINT offset = 0;
    ctx->IASetVertexBuffers(0, 1, &renderer->quad_vb, &stride, &offset);
    ctx->VSSetShader(renderer->blit_vs, nullptr, 0);
    ctx->PSSetShader(renderer->blit_ps, nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &renderer->blit_cb);
    ctx->PSSetSamplers(0, 1, &renderer->blit_sampler);
    ctx->OMSetBlendState(renderer->blend, nullptr, 0xffffffff);
    ctx->RSSetState(renderer->rasterizer);
    ctx->OMSetDepthStencilState(renderer->depth, 0);

    for (uint32_t i = 0; i != batch->count; ++i)
    {
        alia_draw_command_header const* header
            = &exec->list->headers[batch->command_indices[i]];
        auto const* blit = static_cast<alia_draw_target_command const*>(
            alia_draw_command_payload(exec, header));
        d3d11_offscreen_target* source
            = offscreen_target_slot(renderer, blit->source);
        if (!source || !source->srv)
            continue;

        alia_box const dest
            = alia_draw_resolve_box(exec, header->scope, blit->dest);
        blit_cb_data cb{};
        std::memcpy(cb.projection, projection, sizeof(projection));
        cb.dest_min[0] = dest.min.x;
        cb.dest_min[1] = dest.min.y;
        cb.dest_size[0] = dest.size.x;
        cb.dest_size[1] = dest.size.y;
        cb.opacity = blit->opacity;

        if (!write_dynamic_buffer(ctx, renderer->blit_cb, &cb, sizeof(cb)))
            continue;

        ctx->PSSetShaderResources(0, 1, &source->srv);
        ctx->Draw(4, 0);
    }

    ID3D11ShaderResourceView* null_srv = nullptr;
    ctx->PSSetShaderResources(0, 1, &null_srv);
}

// Set up the primitive pipeline's projection and clipping for a batch
// clipped to `clip`. Return false if that fails.
bool
begin_primitive_batch(alia_d3d11_renderer* renderer, alia_box const& clip)
{
    bind_clip(renderer->context, clip);
    constants_cb cb{};
    clip_projection(clip, cb.projection);
    return write_dynamic_buffer(
        renderer->context, renderer->constants, &cb, sizeof(cb));
}

// Upload `count` instances and draw them with the primitive pipeline.
void
draw_primitive_instances(
    alia_d3d11_renderer* renderer,
    primitive_instance const* instances,
    UINT count)
{
    ID3D11DeviceContext* ctx = renderer->context;
    if (count == 0 || !ensure_instance_capacity(renderer, count)
        || !write_dynamic_buffer(
            ctx,
            renderer->instance_vb,
            instances,
            sizeof(primitive_instance) * count))
    {
        return;
    }

    UINT strides[2] = {sizeof(float) * 2, sizeof(primitive_instance)};
    UINT offsets[2] = {0, 0};
    ID3D11Buffer* buffers[2] = {renderer->quad_vb, renderer->instance_vb};
    ctx->IASetVertexBuffers(0, 2, buffers, strides, offsets);
    ctx->IASetInputLayout(renderer->layout);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->VSSetShader(renderer->vs, nullptr, 0);
    ctx->PSSetShader(renderer->ps, nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &renderer->constants);
    if (renderer->msdf_srv && renderer->msdf_sampler)
    {
        ctx->PSSetShaderResources(0, 1, &renderer->msdf_srv);
        ctx->PSSetSamplers(0, 1, &renderer->msdf_sampler);
    }
    ctx->OMSetBlendState(renderer->blend, nullptr, 0xffffffff);
    ctx->RSSetState(renderer->rasterizer);
    ctx->OMSetDepthStencilState(renderer->depth, 0);
    ctx->DrawInstanced(4, count, 0, 0);

    ID3D11ShaderResourceView* null_srv = nullptr;
    ctx->PSSetShaderResources(0, 1, &null_srv);
}

bool
srgba8_equal(alia_srgba8 a, alia_srgba8 b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

void
render_primitive_command_list(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    if (!batch || batch->count == 0)
        return;

    alia_box const* clip = &batch->clip;
    if (clip->size.x <= 0.f || clip->size.y <= 0.f)
        return;

    if (!begin_primitive_batch(renderer, *clip))
        return;

    alia_memory_system* memory = alia_ui_memory(renderer->system);
    alia_arena_allocator rect_alloc
        = alia_memory_open_arena(memory, renderer->rect_instance_pool);
    auto* instances = alia::arena_alloc_array<primitive_instance>(
        rect_alloc, batch->count);

    auto pack_color = [](alia_srgba8 c) -> float {
        uint32_t packed = uint32_t(c.r) | (uint32_t(c.g) << 8u)
                        | (uint32_t(c.b) << 16u) | (uint32_t(c.a) << 24u);
        float f;
        std::memcpy(&f, &packed, sizeof(f));
        return f;
    };

    float const degrees_to_radians = 3.14159265358979323846f / 180.0f;

    auto pack_shape = [&](primitive_instance& inst,
                          alia_shape_style const& style,
                          float geometry,
                          float rotation_radians) {
        inst.data_a[0] = geometry;
        inst.data_a[1] = style.border_width;
        inst.data_a[2] = pack_color(style.border_color);
        inst.data_a[3] = pack_color(style.fill_end_color);
        inst.data_b[0] = pack_color(style.border_end_color);
        inst.data_b[2] = style.sigma;
        if (style.gradient)
        {
            inst.primitive_type |= ALIA_PRIMITIVE_FLAG_GRADIENT_FILL;
            if (style.border_width > 0.f
                && !srgba8_equal(style.border_color, style.border_end_color))
            {
                inst.primitive_type |= ALIA_PRIMITIVE_FLAG_GRADIENT_BORDER;
            }
            inst.data_b[1]
                = style.gradient_angle * degrees_to_radians + rotation_radians;
        }
        else
        {
            inst.data_b[1] = 0.f;
        }
    };

    UINT written = 0;
    for (uint32_t i = 0; i != batch->count; ++i)
    {
        alia_draw_command_header const* header
            = &exec->list->headers[batch->command_indices[i]];
        auto const* primitive
            = static_cast<alia_draw_primitive_command const*>(
                alia_draw_command_payload(exec, header));
        alia_box const box
            = alia_draw_resolve_box(exec, header->scope, primitive->box);

        primitive_instance& inst = instances[written++];
        inst.min[0] = box.min.x;
        inst.min[1] = box.min.y;
        inst.size[0] = box.size.x;
        inst.size[1] = box.size.y;
        inst.color[0] = primitive->color.r;
        inst.color[1] = primitive->color.g;
        inst.color[2] = primitive->color.b;
        inst.color[3] = primitive->color.a;
        inst.primitive_type
            = int(primitive->primitive_type & ALIA_PRIMITIVE_TYPE_MASK);
        std::memset(inst.data_a, 0, sizeof(inst.data_a));
        std::memset(inst.data_b, 0, sizeof(inst.data_b));

        switch (primitive->primitive_type & ALIA_PRIMITIVE_TYPE_MASK)
        {
            case ALIA_PRIMITIVE_BOX:
                pack_shape(
                    inst,
                    primitive->payload.box.style,
                    primitive->payload.box.corner_radius,
                    0.f);
                break;
            case ALIA_PRIMITIVE_EQUILATERAL_TRIANGLE: {
                float const radians
                    = primitive->payload.triangle.rotation_degrees
                    * degrees_to_radians;
                pack_shape(
                    inst, primitive->payload.triangle.style, radians, radians);
                break;
            }
            case ALIA_PRIMITIVE_SQUIRCLE:
                pack_shape(
                    inst,
                    primitive->payload.squircle.style,
                    primitive->payload.squircle.radius,
                    0.f);
                break;
            default:
                --written;
                break;
        }
    }

    draw_primitive_instances(renderer, instances, written);
    alia_memory_commit_arena(
        memory, renderer->rect_instance_pool, &rect_alloc);
    alia_memory_trim(
        memory, renderer->rect_instance_pool, ALIA_MEMORY_RETAIN_PEAK);
}

void
render_msdf_command_list(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch)
{
    auto* renderer = static_cast<alia_d3d11_renderer*>(user);
    if (!batch || batch->count == 0)
        return;

    alia_box const* clip = &batch->clip;
    if (clip->size.x <= 0.f || clip->size.y <= 0.f)
        return;

    if (!begin_primitive_batch(renderer, *clip))
        return;

    // Each command is a run of glyphs, and each glyph is drawn as an instance.
    uint32_t glyph_count = 0;
    for (uint32_t i = 0; i != batch->count; ++i)
    {
        alia_draw_command_header const* header
            = &exec->list->headers[batch->command_indices[i]];
        glyph_count += static_cast<alia_draw_msdf_run_command const*>(
                           alia_draw_command_payload(exec, header))
                           ->glyph_count;
    }

    alia_memory_system* memory = alia_ui_memory(renderer->system);
    alia_arena_allocator rect_alloc
        = alia_memory_open_arena(memory, renderer->rect_instance_pool);
    auto* instances
        = alia::arena_alloc_array<primitive_instance>(rect_alloc, glyph_count);

    UINT written = 0;
    for (uint32_t i = 0; i != batch->count; ++i)
    {
        alia_draw_command_header const* header
            = &exec->list->headers[batch->command_indices[i]];
        auto const* run = static_cast<alia_draw_msdf_run_command const*>(
            alia_draw_command_payload(exec, header));
        alia_msdf_glyph_quad const* glyphs = alia_msdf_run_glyphs(run);
        for (uint32_t j = 0; j != run->glyph_count; ++j)
        {
            alia_msdf_glyph_quad const& glyph = glyphs[j];
            alia_box const box
                = alia_draw_resolve_box(exec, header->scope, glyph.box);

            primitive_instance& inst = instances[written++];
            inst.min[0] = box.min.x;
            inst.min[1] = box.min.y;
            inst.size[0] = box.size.x;
            inst.size[1] = box.size.y;
            inst.color[0] = run->color.r;
            inst.color[1] = run->color.g;
            inst.color[2] = run->color.b;
            inst.color[3] = run->color.a;
            inst.primitive_type = k_instance_type_msdf_glyph;
            std::memset(inst.data_a, 0, sizeof(inst.data_a));
            std::memset(inst.data_b, 0, sizeof(inst.data_b));
            inst.data_a[0] = glyph.uv_rect[0];
            inst.data_a[1] = glyph.uv_rect[1];
            inst.data_a[2] = glyph.uv_rect[2];
            inst.data_a[3] = glyph.uv_rect[3];
            inst.data_b[0] = run->sdf_scale;
        }
    }

    draw_primitive_instances(renderer, instances, written);
    alia_memory_commit_arena(
        memory, renderer->rect_instance_pool, &rect_alloc);
    alia_memory_trim(
        memory, renderer->rect_instance_pool, ALIA_MEMORY_RETAIN_PEAK);
}

size_t
user_shader_params_cb_bytes(size_t params_size)
{
    if (params_size == 0)
        return 16; // D3D11 constant buffers must be non-empty multiples of 16.
    return (params_size + 15u) & ~size_t(15u);
}

bool
ensure_user_shader_pipeline(alia_d3d11_renderer* renderer)
{
    if (renderer->user_shader_vs && renderer->user_shader_layout
        && renderer->user_shader_quad_vb && renderer->user_shader_blend
        && renderer->user_shader_frame_cb)
        return true;

    ID3D11Device* device = renderer->device;
    HRESULT hr = device->CreateVertexShader(
        k_user_shader_vs_vs_main,
        sizeof(k_user_shader_vs_vs_main),
        nullptr,
        &renderer->user_shader_vs);
    if (FAILED(hr))
        return false;

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION",
         0,
         DXGI_FORMAT_R32G32_FLOAT,
         0,
         0,
         D3D11_INPUT_PER_VERTEX_DATA,
         0},
    };
    hr = device->CreateInputLayout(
        layout,
        1,
        k_user_shader_vs_vs_main,
        sizeof(k_user_shader_vs_vs_main),
        &renderer->user_shader_layout);
    if (FAILED(hr))
        return false;

    float quad[] = {
        -1.f,
        -1.f,
        1.f,
        -1.f,
        -1.f,
        1.f,
        1.f,
        1.f,
    };
    D3D11_BUFFER_DESC vb_desc{};
    vb_desc.ByteWidth = sizeof(quad);
    vb_desc.Usage = D3D11_USAGE_IMMUTABLE;
    vb_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vb_data{quad, 0, 0};
    hr = device->CreateBuffer(
        &vb_desc, &vb_data, &renderer->user_shader_quad_vb);
    if (FAILED(hr))
        return false;

    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0].BlendEnable = FALSE;
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = device->CreateBlendState(&blend, &renderer->user_shader_blend);
    if (FAILED(hr))
        return false;

    hr = create_dynamic_cb(
        device,
        sizeof(user_shader_frame_cb_data),
        &renderer->user_shader_frame_cb);
    return SUCCEEDED(hr);
}

void
render_user_shader_command_list(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch)
{
    auto* slot = static_cast<d3d11_user_shader_slot*>(user);
    if (!slot || !slot->renderer || !batch || batch->count == 0)
        return;

    alia_d3d11_renderer* renderer = slot->renderer;
    if (!renderer->user_shader_vs || !renderer->user_shader_layout
        || !renderer->user_shader_quad_vb || !renderer->user_shader_frame_cb
        || !slot->ps || !slot->params_cb)
        return;

    alia_box const* clip = &batch->clip;
    if (clip->size.x <= 0.f || clip->size.y <= 0.f)
        return;

    alia_vec2f const surface_size
        = alia_vec2i_to_vec2f(renderer->surface_size);

    ID3D11DeviceContext* ctx = renderer->context;
    ctx->IASetInputLayout(renderer->user_shader_layout);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    UINT stride = sizeof(float) * 2;
    UINT offset = 0;
    ctx->IASetVertexBuffers(
        0, 1, &renderer->user_shader_quad_vb, &stride, &offset);
    ctx->VSSetShader(renderer->user_shader_vs, nullptr, 0);
    ctx->PSSetShader(slot->ps, nullptr, 0);
    ctx->OMSetBlendState(renderer->user_shader_blend, nullptr, 0xffffffff);
    ctx->RSSetState(renderer->rasterizer);
    ctx->OMSetDepthStencilState(renderer->depth, 0);

    // The viewport is set per command below, so only the scissor rect clips.
    D3D11_RECT scissor{
        LONG(clip->min.x),
        LONG(clip->min.y),
        LONG(clip->min.x + clip->size.x),
        LONG(clip->min.y + clip->size.y)};
    ctx->RSSetScissorRects(1, &scissor);

    ID3D11Buffer* cbs[2] = {renderer->user_shader_frame_cb, slot->params_cb};
    ctx->PSSetConstantBuffers(0, 2, cbs);

    for (uint32_t i = 0; i != batch->count; ++i)
    {
        alia_draw_command_header const* header
            = &exec->list->headers[batch->command_indices[i]];
        auto const* shader_cmd = static_cast<alia_shader_draw_command const*>(
            alia_draw_command_payload(exec, header));

        alia_box const r
            = alia_draw_resolve_box(exec, header->scope, shader_cmd->region);
        if (r.size.x <= 0.f || r.size.y <= 0.f)
            continue;

        D3D11_VIEWPORT vp{};
        vp.TopLeftX = r.min.x;
        vp.TopLeftY = r.min.y;
        vp.Width = r.size.x;
        vp.Height = r.size.y;
        vp.MinDepth = 0.f;
        vp.MaxDepth = 1.f;
        ctx->RSSetViewports(1, &vp);

        user_shader_frame_cb_data const frame
            = {{r.min.x, r.min.y, r.size.x, r.size.y},
               {surface_size.x, surface_size.y, 0.f, 0.f}};
        if (!write_dynamic_buffer(
                ctx, renderer->user_shader_frame_cb, &frame, sizeof(frame)))
            continue;

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(
                slot->params_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
            continue;
        std::memset(mapped.pData, 0, slot->cb_bytes);
        if (shader_cmd->params_size > 0)
        {
            size_t const copy_n = shader_cmd->params_size < slot->params_size
                                    ? shader_cmd->params_size
                                    : slot->params_size;
            std::memcpy(
                mapped.pData, alia_shader_draw_params(shader_cmd), copy_n);
        }
        ctx->Unmap(slot->params_cb, 0);

        ctx->Draw(4, 0);
    }
}

int
register_shader_blob(
    alia_d3d11_renderer* renderer,
    alia_shader_desc const* desc,
    alia_draw_material_id* out_material_id)
{
    ALIA_ASSERT(renderer);
    ALIA_ASSERT(renderer->system);
    ALIA_ASSERT(renderer->device);
    ALIA_ASSERT(desc);
    ALIA_ASSERT(out_material_id);

    if (desc->shader.format != ALIA_D3D11_SHADER_FORMAT || !desc->shader.data
        || desc->shader.size == 0)
    {
        std::fprintf(
            stderr,
            "[alia d3d11] shader requires FourCC DXBC "
            "(ALIA_D3D11_SHADER_FORMAT)\n");
        return -1;
    }

    if (!ensure_user_shader_pipeline(renderer))
    {
        std::fprintf(
            stderr, "[alia d3d11] user-shader pipeline init failed\n");
        return -1;
    }

    auto slot = std::make_unique<d3d11_user_shader_slot>();
    slot->renderer = renderer;

    HRESULT hr = renderer->device->CreatePixelShader(
        desc->shader.data, desc->shader.size, nullptr, &slot->ps);
    if (FAILED(hr))
    {
        std::fprintf(stderr, "[alia d3d11] CreatePixelShader failed\n");
        return -1;
    }

    slot->params_size = desc->params_size;
    slot->cb_bytes = user_shader_params_cb_bytes(desc->params_size);
    hr = create_dynamic_cb(
        renderer->device, UINT(slot->cb_bytes), &slot->params_cb);
    if (FAILED(hr))
    {
        release_t(slot->ps);
        return -1;
    }

    alia_draw_material_id const material_id
        = alia_material_alloc_ids(renderer->system, 1);
    set_material(
        renderer, material_id, render_user_shader_command_list, slot.get());

    renderer->user_shaders.push_back(std::move(slot));
    *out_material_id = material_id;
    return 0;
}

} // namespace

extern "C" {

alia_struct_spec
alia_d3d11_renderer_object_spec(void)
{
    return {sizeof(alia_d3d11_renderer), alignof(alia_d3d11_renderer)};
}

alia_d3d11_renderer*
alia_d3d11_renderer_init(void* object_storage)
{
    ALIA_ASSERT(object_storage);
    return new (object_storage) alia_d3d11_renderer{};
}

void
alia_d3d11_renderer_attach(
    alia_d3d11_renderer* renderer,
    alia_ui_system* ui,
    ID3D11Device* device,
    ID3D11DeviceContext* context)
{
    ALIA_ASSERT(renderer);
    ALIA_ASSERT(ui);
    ALIA_ASSERT(device);
    ALIA_ASSERT(context);

    renderer->system = ui;
    renderer->device = device;
    renderer->context = context;
    if (!renderer_init_gpu(renderer))
    {
        std::fprintf(stderr, "[alia d3d11] GPU init failed\n");
        return;
    }

    set_material(
        renderer,
        ALIA_PRIMITIVE_MATERIAL_ID,
        render_primitive_command_list,
        renderer);
    set_material(
        renderer,
        ALIA_DRAW_TARGET_MATERIAL_ID,
        render_draw_target_command_list,
        renderer);
    set_material(
        renderer, ALIA_MSDF_MATERIAL_ID, render_msdf_command_list, renderer);

    alia_renderer_ops const ops = {
        .render = d3d11_render,
        .upload_msdf_atlas =
            [](void* user, alia_msdf_atlas_image const* image) {
                alia_d3d11_renderer_upload_msdf_atlas(
                    static_cast<alia_d3d11_renderer*>(user), image);
            },
        .register_shader =
            [](void* user,
               alia_shader_desc const* desc,
               alia_draw_material_id* out_material_id) {
                return register_shader_blob(
                    static_cast<alia_d3d11_renderer*>(user),
                    desc,
                    out_material_id);
            },
        .draw_target_create = d3d11_draw_target_create,
        .draw_target_destroy = d3d11_draw_target_destroy,
        .draw_target_ensure_size = d3d11_draw_target_ensure_size,
        .user = renderer,
    };
    alia_ui_system_set_renderer(ui, ALIA_SURFACE_KIND_GPU, &ops);
}

void
alia_d3d11_renderer_upload_msdf_atlas(
    alia_d3d11_renderer* renderer, alia_msdf_atlas_image const* image)
{
    ALIA_ASSERT(renderer);
    ALIA_ASSERT(image);
    ALIA_ASSERT(image->rgb);
    ALIA_ASSERT(renderer->device);

    release_t(renderer->msdf_srv);
    release_t(renderer->msdf_atlas);

    int const width = image->width;
    int const height = image->height;
    // D3D11 has no RGB8 texture format; pad to RGBA8.
    std::vector<uint8_t> rgba(size_t(width) * size_t(height) * 4u);
    uint8_t const* rgb = image->rgb;
    for (int i = 0; i < width * height; ++i)
    {
        rgba[size_t(i) * 4u + 0] = rgb[size_t(i) * 3u + 0];
        rgba[size_t(i) * 4u + 1] = rgb[size_t(i) * 3u + 1];
        rgba[size_t(i) * 4u + 2] = rgb[size_t(i) * 3u + 2];
        rgba[size_t(i) * 4u + 3] = 255;
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = UINT(width);
    td.Height = UINT(height);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = rgba.data();
    init.SysMemPitch = UINT(width) * 4u;

    HRESULT hr
        = renderer->device->CreateTexture2D(&td, &init, &renderer->msdf_atlas);
    if (FAILED(hr) || !renderer->msdf_atlas)
    {
        std::fprintf(stderr, "[alia d3d11] MSDF atlas texture failed\n");
        return;
    }

    hr = renderer->device->CreateShaderResourceView(
        renderer->msdf_atlas, nullptr, &renderer->msdf_srv);
    if (FAILED(hr) || !renderer->msdf_srv)
    {
        std::fprintf(stderr, "[alia d3d11] MSDF atlas SRV failed\n");
        release_t(renderer->msdf_atlas);
    }
}

alia_memory_pool_id
alia_d3d11_renderer_pool(alia_d3d11_renderer* renderer, alia_d3d11_pool name)
{
    ALIA_ASSERT(renderer);
    switch (name)
    {
        case ALIA_D3D11_POOL_RECT_INSTANCES:
            return renderer->rect_instance_pool;
        case ALIA_D3D11_POOL_BATCH_SCRATCH:
            return renderer->batch_scratch_pool;
    }
    alia_panic_info info = {
        .reason = ALIA_PANIC_API_MISUSE,
        .subsystem = "memory",
        .msg = "D3D11 pool name",
    };
    alia_panic_now(&info);
    return 0;
}

void
alia_d3d11_renderer_destroy(alia_d3d11_renderer* renderer)
{
    if (!renderer)
        return;
    renderer->materials.clear();
    if (renderer->pools_registered && renderer->system)
    {
        alia_memory_system* memory = alia_ui_memory(renderer->system);
        alia_memory_unregister_pool(memory, renderer->rect_instance_pool);
        alia_memory_unregister_pool(memory, renderer->batch_scratch_pool);
        renderer->pools_registered = false;
    }
    for (auto& slot : renderer->user_shaders)
    {
        if (!slot)
            continue;
        release_t(slot->ps);
        release_t(slot->params_cb);
    }
    renderer->user_shaders.clear();
    for (auto& target : renderer->draw_targets)
        release_offscreen_target(target);
    renderer->draw_targets.clear();
    release_t(renderer->pass_rtv);
    release_t(renderer->pass_dsv);
    release_t(renderer->blit_sampler);
    release_t(renderer->blit_cb);
    release_t(renderer->blit_layout);
    release_t(renderer->blit_ps);
    release_t(renderer->blit_vs);
    release_t(renderer->user_shader_frame_cb);
    release_t(renderer->user_shader_blend);
    release_t(renderer->user_shader_quad_vb);
    release_t(renderer->user_shader_layout);
    release_t(renderer->user_shader_vs);
    release_t(renderer->msdf_srv);
    release_t(renderer->msdf_atlas);
    release_t(renderer->msdf_sampler);
    release_t(renderer->vs);
    release_t(renderer->ps);
    release_t(renderer->layout);
    release_t(renderer->quad_vb);
    release_t(renderer->instance_vb);
    release_t(renderer->constants);
    release_t(renderer->blend);
    release_t(renderer->rasterizer);
    release_t(renderer->depth);
    renderer->device = nullptr;
    renderer->context = nullptr;
    renderer->system = nullptr;
}

} // extern "C"
