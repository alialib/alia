#pragma once

#include <alia/abi/ui/drawing/batching.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/system/api.h>

#include <alia/abi/base/memory.h>

#include <memory>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <GLES3/gl3.h>
#else
#include <glad/glad.h>
#endif

struct alia_gl_renderer;

struct gl_user_shader_slot
{
    alia_gl_renderer* renderer = nullptr;
    GLuint program = 0;
    GLuint params_ubo = 0;
    // Legacy hand-written GLSL: frame uniforms instead of a frame UBO.
    GLint loc_region = -1;
    GLint loc_surface = -1;
    GLuint frame_block_index = GL_INVALID_INDEX;
    GLuint params_block_index = GL_INVALID_INDEX;
    size_t params_size = 0;
    size_t ubo_bytes = 0;
};

struct gl_linear_target
{
    GLuint fbo = 0;
    GLuint color_tex = 0;
    int width = 0;
    int height = 0;
};

// material implementation registered with the renderer
struct gl_material
{
    alia_material_draw_fn draw_batch = nullptr;
    void* user = nullptr;
};

struct alia_gl_renderer
{
    alia_ui_system* system = nullptr;
    // material implementations, indexed by material ID
    std::vector<gl_material> materials;
    // size of the surface that's currently being rendered
    alia_vec2i surface_size = {0, 0};
    GLuint primitive_shader_program = 0;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint instance_vbo = 0;
    GLint primitive_matrix_location = 0;
    GLint msdf_sampler_location = 0;
    GLuint msdf_atlas_texture = 0;
    // pool ID for rectangle instances filled during a primitive draw
    alia_memory_pool_id rect_instance_pool = 0;
    // pool ID for the scratch memory that batching uses while rendering a
    // surface
    alia_memory_pool_id batch_scratch_pool = 0;
    // whether the pools above are registered
    bool pools_registered = false;
    // shared user-shader geometry - Each registered shader is its own
    // material.
    GLuint user_shader_vao = 0;
    GLuint user_shader_vbo = 0;
    // Shared AliaShaderFrame UBO (binding 0) for Slang-baked shaders.
    GLuint user_shader_frame_ubo = 0;
    std::vector<std::unique_ptr<gl_user_shader_slot>> user_shaders;
    // Linear-blend primary surface - Shaders output linear premultiplied color
    // into RGBA8. At the end of a render, a present pass encodes linear->sRGB
    // into the host framebuffer (WebGL has no sRGB backbuffer like D3D's RTV).
    gl_linear_target primary_target{};
    GLuint present_program = 0;
    GLint present_sampler_location = -1;
    // draw-framebuffer binding captured when a render begins (usually 0)
    GLint pass_draw_fbo = 0;
};
