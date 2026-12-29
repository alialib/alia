#include <alia/renderers/gl/renderer.h>
#include <alia/renderers/gl/shaders.h>

#include "renderer_object.h"

#include <alia/abi/base/arena.h>
#include <alia/abi/panic.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/drawing/batching.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/drawing/shader.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/viewport.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/prelude.hpp>

// TODO: Remove these.
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace {

char const* primitive_vertex_shader_source = R"(
layout (location = 0) in vec2 a_pos;
layout (location = 1) in vec2 i_pos;
layout (location = 2) in vec2 i_size;
layout (location = 3) in vec4 i_color;
layout (location = 4) in int i_primitive_type;
layout (location = 5) in vec4 i_data_a;
layout (location = 6) in vec4 i_data_b;

uniform mat4 u_projection;

out vec4 v_color;
out vec2 v_pos;
flat out vec2 v_rect_center;
flat out vec2 v_rect_half_size;
flat out int v_primitive_type;
flat out vec4 v_data_a;
out vec2 v_uv_msdf;
flat out float v_msdf_sdf_scale;
out vec4 v_border_lab;

const int k_gradient_fill = 256;
const int k_gradient_border = 512;

vec3 srgb_to_linear(vec3 srgb) {
    vec3 low = srgb / 12.92;
    vec3 high = pow((srgb + 0.055) / 1.055, vec3(2.4));
    vec3 mask = step(vec3(0.04045), srgb);
    return mix(low, high, mask);
}

vec4 srgba_to_linear(vec4 srgba) {
    return vec4(srgb_to_linear(srgba.rgb) * srgba.a, srgba.a);
}

vec4 unpack_srgba(float packed_as_float) {
    uint packed_bits = floatBitsToUint(packed_as_float);
    return vec4(float(packed_bits & 255u),
                float((packed_bits >> 8u) & 255u),
                float((packed_bits >> 16u) & 255u),
                float((packed_bits >> 24u) & 255u))
         / 255.0;
}

vec3 linear_to_oklab(vec3 c) {
    float l = dot(c, vec3(0.4122214708, 0.5363325363, 0.0514459929));
    float m = dot(c, vec3(0.2119034982, 0.6806995451, 0.1073969566));
    float s = dot(c, vec3(0.0883024619, 0.2817188376, 0.6299787005));
    vec3 lms = vec3(
        pow(max(l, 0.0), 1.0 / 3.0),
        pow(max(m, 0.0), 1.0 / 3.0),
        pow(max(s, 0.0), 1.0 / 3.0));
    return vec3(
        dot(lms, vec3(0.2104542553, 0.7936177850, -0.0040720468)),
        dot(lms, vec3(1.9779984951, -2.4285922050, 0.4505937099)),
        dot(lms, vec3(0.0259040371, 0.7827717662, -0.8086757660)));
}

vec4 oklab_stop(vec4 srgba) {
    return vec4(linear_to_oklab(srgb_to_linear(srgba.rgb)), srgba.a);
}

void main() {
    if (i_primitive_type == 3) {
        vec2 scaled = a_pos * i_size + i_pos;
        gl_Position = u_projection * vec4(scaled, 0.0, 1.0);

        v_color = srgba_to_linear(i_color);
        v_pos = vec2(0.0);
        v_rect_center = vec2(0.0);
        v_rect_half_size = vec2(0.0);

        v_primitive_type = i_primitive_type;
        v_data_a = i_data_a;
        v_border_lab = vec4(0.0);

        vec2 uv_min = vec2(i_data_a[0], i_data_a[1]);
        vec2 uv_sz = vec2(i_data_a[2], i_data_a[3]);
        // y-down quad (a_pos.y=0 at top): match atlas to screen by flipping v.
        v_uv_msdf = vec2(
            uv_min.x + a_pos.x * uv_sz.x,
            uv_min.y + (1.0 - a_pos.y) * uv_sz.y);
        v_msdf_sdf_scale = i_data_b[0];
    } else {
        float sigma = i_data_b.z;
        float pad = sigma > 0.0 ? max(1.0, 3.0 * sigma) : 1.0;
        vec2 scaled = a_pos * (i_size + vec2(2.0 * pad)) + i_pos - vec2(pad);
        gl_Position = u_projection * vec4(scaled, 0.0, 1.0);

        v_pos = scaled;
        v_rect_center = i_pos + i_size * 0.5;
        v_rect_half_size = i_size * 0.5;
        v_data_a = vec4(i_data_a.xyz, sigma);
        v_uv_msdf = vec2(0.0);
        v_msdf_sdf_scale = 0.0;

        v_primitive_type = i_primitive_type;
        bool fill_grad = (i_primitive_type & k_gradient_fill) != 0;
        bool border_grad = (i_primitive_type & k_gradient_border) != 0;

        vec2 local = scaled - v_rect_center;
        float angle = i_data_b.y;
        vec2 dir = vec2(cos(angle), sin(angle));
        float span = dot(abs(dir), v_rect_half_size);
        float t = span > 0.0
                    ? 0.5 + 0.5 * dot(local, dir) / span
                    : 0.0;

        if (fill_grad) {
            v_color = mix(
                oklab_stop(i_color), oklab_stop(unpack_srgba(i_data_a.w)), t);
        } else {
            v_color = srgba_to_linear(i_color);
        }

        if (border_grad) {
            v_border_lab = mix(
                oklab_stop(unpack_srgba(i_data_a.z)),
                oklab_stop(unpack_srgba(i_data_b.x)),
                t);
        } else {
            v_border_lab = vec4(0.0);
        }
    }
}
)";

char const* primitive_fragment_shader_source = R"(
in vec4 v_color;
in vec2 v_pos;
flat in vec2 v_rect_center;
flat in vec2 v_rect_half_size;
flat in int v_primitive_type;
flat in vec4 v_data_a;
in vec2 v_uv_msdf;
flat in float v_msdf_sdf_scale;
in vec4 v_border_lab;

out vec4 frag_color;

uniform sampler2D u_msdf;

const int k_gradient_fill = 256;
const int k_gradient_border = 512;

float median_msdf(vec3 v) {
    return max(min(v.r, v.g), min(max(v.r, v.g), v.b));
}

vec3 srgb_to_linear(vec3 srgb) {
    vec3 low = srgb / 12.92;
    vec3 high = pow((srgb + 0.055) / 1.055, vec3(2.4));
    vec3 mask = step(vec3(0.04045), srgb);
    return mix(low, high, mask);
}

vec4 srgba_to_linear(vec4 srgba) {
    return vec4(srgb_to_linear(srgba.rgb) * srgba.a, srgba.a);
}

// CPU packs border_color bytes into a u32, reinterprets as float -> data_a.z.
vec4 unpack_border_color_linear(float packed_as_float) {
    uint packed_bits = floatBitsToUint(packed_as_float);
    vec4 border_srgba
        = vec4(float(packed_bits & 255u),
               float((packed_bits >> 8u) & 255u),
               float((packed_bits >> 16u) & 255u),
               float((packed_bits >> 24u) & 255u))
          / 255.0;
    return srgba_to_linear(border_srgba);
}

vec3 oklab_to_linear(vec3 c) {
    float l_ = c.x + 0.3963377774 * c.y + 0.2158037573 * c.z;
    float m_ = c.x - 0.1055613458 * c.y - 0.0638541728 * c.z;
    float s_ = c.x - 0.0894841775 * c.y - 1.2914855480 * c.z;
    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;
    return vec3(
        +4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
        -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
        -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s);
}

vec4 premul_oklab(vec4 lab_a) {
    vec3 rgb = clamp(oklab_to_linear(lab_a.xyz), 0.0, 1.0);
    float a = clamp(lab_a.w, 0.0, 1.0);
    return vec4(rgb * a, a);
}

float sd_round_rect(vec2 p, vec2 b, float r)
{
    // `q` is how far we are outside the inner rectangle (with corners cut out)
    vec2 q = abs(p) - (b - vec2(r));

    // Outside distance: length of positive part
    float outside = length(max(q, 0.0));

    // Inside distance: if we're inside, q's max component is <= 0
    float inside = min(max(q.x, q.y), 0.0);

    return outside + inside - r; // negative inside, 0 on boundary
}

vec2 rotate_point_clockwise(vec2 p, float radians)
{
    float cs = cos(radians);
    float sn = sin(radians);
    // Positive rotation is clockwise in screen space (y-down).
    return vec2(cs * p.x - sn * p.y, sn * p.x + cs * p.y);
}

float sd_equilateral_triangle(vec2 p, float r)
{
    // adapted from: https://iquilezles.org/articles/distfunctions2d/
    const float k = sqrt(3.0);
    p.x = abs(p.x) - r;
    p.y = r / k - p.y;
    if (p.x + k * p.y > 0.0)
        p = vec2(p.x - k * p.y, -k * p.x - p.y) / 2.0;
    p.x -= clamp(p.x, -2.0 * r, 0.0);
    return -length(p) * sign(p.y);
}

float sd_squircle(vec2 p, float R)
{
    float x2 = p.x * p.x;
    float y2 = p.y * p.y;
    return sqrt(sqrt(x2 * x2 + y2 * y2)) - R;
}

float shape_coverage(float d, float sigma) {
    // UI is always in physical pixels, so the hard edge antialiases at 0.5px.
    // Sigma is flat across the quad, so the untaken side does not run.
    const float aa = 0.5;
    if (sigma > 0.0) {
        return 1.0 / (1.0 + exp(1.6 * d / sigma));
    }
    return smoothstep(aa, -aa, d);
}

vec4 shade_shape(float d) {
    bool fill_grad = (v_primitive_type & k_gradient_fill) != 0;
    bool border_grad = (v_primitive_type & k_gradient_border) != 0;
    vec4 fill = fill_grad ? premul_oklab(v_color) : v_color;
    // A zero-width border leaves the antialiased fringe on the fill.
    if (v_data_a.y <= 0.0)
        return fill * shape_coverage(d, v_data_a.w);
    vec4 border = border_grad ? premul_oklab(v_border_lab)
                              : unpack_border_color_linear(v_data_a.z);
    float band = smoothstep(-0.5, 0.5, d + v_data_a.y);
    return mix(fill, border, band) * shape_coverage(d, v_data_a.w);
}

vec4 sample_primitive(vec2 p)
{
    vec2 local_p = v_pos - v_rect_center;
    int primitive = v_primitive_type & 255;

    switch (primitive)
    {
        // ALIA_PRIMITIVE_BOX
        case 0:
        {
            float corner_radius = min(
                v_data_a.x, min(v_rect_half_size.x, v_rect_half_size.y));
            float d = sd_round_rect(local_p, v_rect_half_size, corner_radius);
            return shade_shape(d);
        }
        // ALIA_PRIMITIVE_EQUILATERAL_TRIANGLE
        case 1:
        {
            float R = min(v_rect_half_size.x, v_rect_half_size.y);
            float d = sd_equilateral_triangle(
                rotate_point_clockwise(local_p, -v_data_a.x), R);
            return shade_shape(d);
        }
        // ALIA_PRIMITIVE_SQUIRCLE
        case 2:
        {
            float d = sd_squircle(local_p, v_data_a.x);
            return shade_shape(d);
        }
        // MSDF glyph branch (`k_instance_type_msdf_glyph`)
        case 3:
        {
            vec3 msd = texture(u_msdf, v_uv_msdf).rgb;
            float sd = median_msdf(msd) - 0.5;
            // The atlas only covers a limited range of distances. If that's
            // less than a pixel wide on the screen (i.e., for very small
            // text), the background wouldn't be fully transparent.
            float screen_px_distance = max(v_msdf_sdf_scale, 1.0) * sd;
            float opacity = clamp(screen_px_distance + 0.5, 0.0, 1.0);
            return v_color * opacity;
        }
        default:
            return vec4(0.0);
    }
}

void main()
{
    frag_color = sample_primitive(v_pos);
}
)";

struct primitive_instance
{
    alia_vec2f min;
    alia_vec2f size;
    alia_srgba8 color;
    int primitive_type;
    float data_a[4];
    float data_b[4];
};

// instance-type tag for MSDF glyphs in the combined analytic/MSDF shader -
// Keep this in sync with the GLSL `case 3` branch.
enum
{
    k_instance_type_msdf_glyph = 3
};

void
check_gl_errors()
{
}

void
renderer_setup_blend()
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

bool
ensure_user_shader_geometry(alia_gl_renderer* renderer);

void
release_linear_target(gl_linear_target& target)
{
    if (target.fbo != 0)
    {
        glDeleteFramebuffers(1, &target.fbo);
        target.fbo = 0;
    }
    if (target.color_tex != 0)
    {
        glDeleteTextures(1, &target.color_tex);
        target.color_tex = 0;
    }
    target.width = 0;
    target.height = 0;
}

// Ensure a linear RGBA8 color target for blend-then-encode (same ordering as
// D3D11). Encoding to the host framebuffer happens in the present pass.
bool
ensure_linear_target(gl_linear_target& target, int width, int height)
{
    if (width <= 0 || height <= 0)
        return false;
    if (target.fbo != 0 && target.width == width && target.height == height)
        return true;

    release_linear_target(target);

    glGenTextures(1, &target.color_tex);
    glBindTexture(GL_TEXTURE_2D, target.color_tex);
    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        GL_RGBA8,
        width,
        height,
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &target.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glFramebufferTexture2D(
        GL_FRAMEBUFFER,
        GL_COLOR_ATTACHMENT0,
        GL_TEXTURE_2D,
        target.color_tex,
        0);

    GLenum const status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        std::fprintf(
            stderr,
            "[alia gl] linear RGBA8 framebuffer incomplete (0x%04x)\n",
            unsigned(status));
        release_linear_target(target);
        return false;
    }

    target.width = width;
    target.height = height;
    return true;
}

char const* present_vertex_shader_source = R"(
layout(location = 0) in vec2 position;
out vec2 v_uv;
void main()
{
    v_uv = position * 0.5 + 0.5;
    gl_Position = vec4(position, 0.0, 1.0);
}
)";

char const* present_fragment_shader_source = R"(
in vec2 v_uv;
uniform sampler2D u_linear;
out vec4 frag_color;

vec3 linear_to_srgb(vec3 linear)
{
    vec3 low = linear * 12.92;
    vec3 high = 1.055 * pow(max(linear, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    vec3 mask = step(vec3(0.0031308), linear);
    return mix(low, high, mask);
}

void main()
{
    vec4 color = texture(u_linear, v_uv);
    // Premultiplied linear -> premultiplied sRGB for the host framebuffer.
    vec3 unpremultiplied = color.a > 0.0 ? color.rgb / color.a : vec3(0.0);
    frag_color = vec4(linear_to_srgb(unpremultiplied) * color.a, color.a);
}
)";

bool
ensure_present_pipeline(alia_gl_renderer* renderer)
{
    if (renderer->present_program != 0 && renderer->user_shader_vao != 0)
        return true;

    if (!ensure_user_shader_geometry(renderer))
        return false;

    if (renderer->present_program == 0)
    {
        renderer->present_program = alia_gl_create_shader_program(
            present_vertex_shader_source, present_fragment_shader_source);
        if (renderer->present_program == 0)
        {
            std::fprintf(
                stderr, "[alia gl] present program creation failed\n");
            return false;
        }
        renderer->present_sampler_location
            = glGetUniformLocation(renderer->present_program, "u_linear");
    }
    return true;
}

void
gl_draw_pass_begin(void* user)
{
    auto* renderer = static_cast<alia_gl_renderer*>(user);
    if (!renderer || !renderer->system)
        return;

    alia_vec2i const size = renderer->surface_size;
    if (!ensure_linear_target(renderer->primary_target, size.x, size.y))
        return;
    if (!ensure_present_pipeline(renderer))
        return;

    GLint draw_fbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
    renderer->pass_draw_fbo = draw_fbo;

    glBindFramebuffer(GL_FRAMEBUFFER, renderer->primary_target.fbo);
    glViewport(
        0, 0, renderer->primary_target.width, renderer->primary_target.height);
    glClearColor(0.f, 0.f, 0.f, 0.f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void
gl_draw_pass_end(void* user)
{
    auto* renderer = static_cast<alia_gl_renderer*>(user);
    if (!renderer || renderer->primary_target.fbo == 0
        || renderer->present_program == 0 || renderer->user_shader_vao == 0)
        return;

    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(renderer->pass_draw_fbo));
    glViewport(
        0, 0, renderer->primary_target.width, renderer->primary_target.height);
    glDisable(GL_BLEND);
    glUseProgram(renderer->present_program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, renderer->primary_target.color_tex);
    if (renderer->present_sampler_location >= 0)
        glUniform1i(renderer->present_sampler_location, 0);
    glBindVertexArray(renderer->user_shader_vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glEnable(GL_BLEND);
}

void
set_material(
    alia_gl_renderer* renderer,
    alia_draw_material_id id,
    alia_material_draw_fn draw_batch,
    void* user)
{
    if (id >= renderer->materials.size())
        renderer->materials.resize(size_t(id) + 1);
    renderer->materials[id]
        = gl_material{.draw_batch = draw_batch, .user = user};
}

void
gl_draw_batch(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch)
{
    auto* renderer = static_cast<alia_gl_renderer*>(user);
    if (batch->material_id >= renderer->materials.size())
        return;
    gl_material const& material = renderer->materials[batch->material_id];
    if (material.draw_batch)
        material.draw_batch(material.user, exec, batch);
}

void
gl_draw_target_bind(void* user, alia_draw_target_id target);

// Render one surface of a display list into the current framebuffer.
void
gl_render(
    void* user, alia_display_list const* list, alia_surface_index surface)
{
    auto* renderer = static_cast<alia_gl_renderer*>(user);
    if (!renderer || !renderer->system || surface >= list->surface_count)
        return;

    alia_vec2f const size = list->surfaces[surface].bounds.size;
    renderer->surface_size = {int(size.x + 0.5f), int(size.y + 0.5f)};
    if (renderer->surface_size.x <= 0 || renderer->surface_size.y <= 0)
        return;

    gl_draw_pass_begin(renderer);
    alia_draw_batch_ops const ops = {
        .begin_target = gl_draw_target_bind,
        .draw_batch = gl_draw_batch,
        .user = renderer,
    };
    alia_memory_system* memory = alia_ui_memory(renderer->system);
    alia_arena_allocator scratch
        = alia_memory_open_arena(memory, renderer->batch_scratch_pool);
    alia_draw_batch_surface(list, surface, &scratch, &ops);
    alia_memory_commit_arena(memory, renderer->batch_scratch_pool, &scratch);
    gl_draw_pass_end(renderer);
}

void
gl_draw_target_bind(void* user, alia_draw_target_id target)
{
    auto* renderer = static_cast<alia_gl_renderer*>(user);
    if (!renderer)
        return;

    if (target == ALIA_DRAW_TARGET_PRIMARY)
    {
        if (renderer->primary_target.fbo != 0)
            glBindFramebuffer(GL_FRAMEBUFFER, renderer->primary_target.fbo);
        else
            glBindFramebuffer(GL_FRAMEBUFFER, GLuint(renderer->pass_draw_fbo));
        return;
    }

    // Offscreen draw targets are not implemented for GL yet.
    std::fprintf(
        stderr,
        "[alia gl] draw_target_bind: offscreen target %u unsupported\n",
        unsigned(target));
    if (renderer->primary_target.fbo != 0)
        glBindFramebuffer(GL_FRAMEBUFFER, renderer->primary_target.fbo);
}

void
renderer_init_gpu(alia_ui_system* system, alia_gl_renderer* renderer)
{
    float quad_vertices[] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};

    GLuint primitive_shader_program = alia_gl_create_shader_program(
        primitive_vertex_shader_source, primitive_fragment_shader_source);

    check_gl_errors();

    GLint primitive_matrix_location
        = glGetUniformLocation(primitive_shader_program, "u_projection");

    GLint msdf_sampler_location
        = glGetUniformLocation(primitive_shader_program, "u_msdf");

    check_gl_errors();

    GLuint vao, vbo;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);

    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(
        GL_ARRAY_BUFFER, sizeof(quad_vertices), quad_vertices, GL_STATIC_DRAW);

    glVertexAttribPointer(
        0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*) 0);
    glEnableVertexAttribArray(0);

    check_gl_errors();

    GLuint instance_vbo;
    glGenBuffers(1, &instance_vbo);

    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, instance_vbo);

    check_gl_errors();

    glVertexAttribPointer(
        1,
        2,
        GL_FLOAT,
        GL_FALSE,
        sizeof(primitive_instance),
        (void*) offsetof(primitive_instance, min));
    glEnableVertexAttribArray(1);
    glVertexAttribDivisor(1, 1);

    glVertexAttribPointer(
        2,
        2,
        GL_FLOAT,
        GL_FALSE,
        sizeof(primitive_instance),
        (void*) offsetof(primitive_instance, size));
    glEnableVertexAttribArray(2);
    glVertexAttribDivisor(2, 1);

    glVertexAttribPointer(
        3,
        4,
        GL_UNSIGNED_BYTE,
        GL_TRUE,
        sizeof(primitive_instance),
        (void*) offsetof(primitive_instance, color));
    glEnableVertexAttribArray(3);
    glVertexAttribDivisor(3, 1);

    glVertexAttribIPointer(
        4,
        1,
        GL_INT,
        sizeof(primitive_instance),
        (void*) offsetof(primitive_instance, primitive_type));
    glEnableVertexAttribArray(4);
    glVertexAttribDivisor(4, 1);

    glVertexAttribPointer(
        5,
        4,
        GL_FLOAT,
        GL_FALSE,
        sizeof(primitive_instance),
        (void*) offsetof(primitive_instance, data_a));
    glEnableVertexAttribArray(5);
    glVertexAttribDivisor(5, 1);

    glVertexAttribPointer(
        6,
        4,
        GL_FLOAT,
        GL_FALSE,
        sizeof(primitive_instance),
        (void*) offsetof(primitive_instance, data_b));
    glEnableVertexAttribArray(6);
    glVertexAttribDivisor(6, 1);

    check_gl_errors();

    renderer->system = system;
    renderer->primitive_shader_program = primitive_shader_program;
    renderer->vao = vao;
    renderer->vbo = vbo;
    renderer->instance_vbo = instance_vbo;
    renderer->primitive_matrix_location = primitive_matrix_location;
    renderer->msdf_sampler_location = msdf_sampler_location;
    renderer->msdf_atlas_texture = 0;

    renderer->rect_instance_pool = alia_memory_register_pool(
        alia_ui_memory(system),
        "gl_renderer/instances",
        ALIA_MEMORY_POOL_ARENA,
        ALIA_MEMORY_PASS_LOCAL);
    renderer->batch_scratch_pool = alia_memory_register_pool(
        alia_ui_memory(system),
        "gl_renderer/scratch",
        ALIA_MEMORY_POOL_ARENA,
        ALIA_MEMORY_PASS_LOCAL);
    renderer->pools_registered = true;
}

void
render_primitive_command_list(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch)
{
    alia_gl_renderer* renderer = static_cast<alia_gl_renderer*>(user);
    if (batch->count == 0)
        return;

    alia_box const* clip_rect = &batch->clip;

    alia_vec2f const surface_size
        = alia_vec2i_to_vec2f(renderer->surface_size);

    check_gl_errors();

    glViewport(
        clip_rect->min.x,
        surface_size.y - (clip_rect->min.y + clip_rect->size.y),
        clip_rect->size.x,
        clip_rect->size.y);

    check_gl_errors();

    float l = clip_rect->min.x;
    float r = clip_rect->min.x + clip_rect->size.x;
    float t = (float) clip_rect->min.y;
    float b = clip_rect->min.y + clip_rect->size.y;
    float n = -1.f;
    float f = 1.f;

    float ortho[16] = {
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

    glUseProgram(renderer->primitive_shader_program);

    check_gl_errors();

    glUniformMatrix4fv(
        renderer->primitive_matrix_location, 1, GL_FALSE, ortho);

    check_gl_errors();

    alia_memory_system* memory = alia_ui_memory(renderer->system);
    alia_arena_allocator rect_alloc
        = alia_memory_open_arena(memory, renderer->rect_instance_pool);
    primitive_instance* primitive_instances
        = alia::arena_alloc_array<primitive_instance>(
            rect_alloc, batch->count);

    auto pack_color = [](alia_srgba8 c) -> float {
        uint32_t packed = uint32_t(c.r) | (uint32_t(c.g) << 8u)
                        | (uint32_t(c.b) << 16u) | (uint32_t(c.a) << 24u);
        float f;
        std::memcpy(&f, &packed, sizeof(f));
        return f;
    };

    float const degrees_to_radians = 3.14159265358979323846f / 180.0f;

    auto pack_shape = [&](primitive_instance* instance,
                          alia_shape_style const& style,
                          float geometry,
                          float rotation_radians) {
        instance->data_a[0] = geometry;
        instance->data_a[1] = style.border_width;
        instance->data_a[2] = pack_color(style.border_color);
        instance->data_a[3] = pack_color(style.fill_end_color);
        instance->data_b[0] = pack_color(style.border_end_color);
        instance->data_b[2] = style.sigma;
        if (style.gradient)
        {
            instance->primitive_type |= ALIA_PRIMITIVE_FLAG_GRADIENT_FILL;
            if (style.border_width > 0.f
                && (style.border_color.r != style.border_end_color.r
                    || style.border_color.g != style.border_end_color.g
                    || style.border_color.b != style.border_end_color.b
                    || style.border_color.a != style.border_end_color.a))
            {
                instance->primitive_type
                    |= ALIA_PRIMITIVE_FLAG_GRADIENT_BORDER;
            }
            instance->data_b[1]
                = style.gradient_angle * degrees_to_radians + rotation_radians;
        }
        else
        {
            instance->data_b[1] = 0.f;
        }
    };

    {
        primitive_instance* instance = primitive_instances;
        for (uint32_t i = 0; i != batch->count; ++i)
        {
            alia_draw_command_header const* header
                = &exec->list->headers[batch->command_indices[i]];
            auto const* primitive_cmd
                = static_cast<alia_draw_primitive_command const*>(
                    alia_draw_command_payload(exec, header));
            alia_box const box = alia_draw_resolve_box(
                exec, header->scope, primitive_cmd->box);
            instance->min = box.min;
            instance->size = box.size;
            instance->color = primitive_cmd->color;
            instance->primitive_type = int(
                primitive_cmd->primitive_type & ALIA_PRIMITIVE_TYPE_MASK);
            std::memset(instance->data_a, 0, sizeof(instance->data_a));
            std::memset(instance->data_b, 0, sizeof(instance->data_b));

            switch (primitive_cmd->primitive_type & ALIA_PRIMITIVE_TYPE_MASK)
            {
                case ALIA_PRIMITIVE_BOX:
                    pack_shape(
                        instance,
                        primitive_cmd->payload.box.style,
                        primitive_cmd->payload.box.corner_radius,
                        0.f);
                    break;
                case ALIA_PRIMITIVE_EQUILATERAL_TRIANGLE: {
                    float const radians
                        = primitive_cmd->payload.triangle.rotation_degrees
                        * degrees_to_radians;
                    pack_shape(
                        instance,
                        primitive_cmd->payload.triangle.style,
                        radians,
                        radians);
                    break;
                }
                case ALIA_PRIMITIVE_SQUIRCLE:
                    pack_shape(
                        instance,
                        primitive_cmd->payload.squircle.style,
                        primitive_cmd->payload.squircle.radius,
                        0.f);
                    break;
                default:
                    break;
            }
            ++instance;
        }
    }

    if (renderer->msdf_atlas_texture != 0)
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, renderer->msdf_atlas_texture);
        glUniform1i(renderer->msdf_sampler_location, 0);
    }

    glBindBuffer(GL_ARRAY_BUFFER, renderer->instance_vbo);
    glBufferData(
        GL_ARRAY_BUFFER,
        sizeof(primitive_instance) * batch->count,
        primitive_instances,
        GL_STREAM_DRAW);

    alia_memory_commit_arena(
        memory, renderer->rect_instance_pool, &rect_alloc);
    alia_memory_trim(
        memory, renderer->rect_instance_pool, ALIA_MEMORY_RETAIN_PEAK);

    check_gl_errors();

    glBindVertexArray(renderer->vao);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, batch->count);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    if (renderer->msdf_atlas_texture != 0)
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
}

void
render_msdf_command_list(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch)
{
    alia_gl_renderer* renderer = static_cast<alia_gl_renderer*>(user);
    if (batch->count == 0)
        return;

    alia_box const* clip_rect = &batch->clip;

    alia_vec2f const surface_size
        = alia_vec2i_to_vec2f(renderer->surface_size);

    check_gl_errors();

    glViewport(
        clip_rect->min.x,
        surface_size.y - (clip_rect->min.y + clip_rect->size.y),
        clip_rect->size.x,
        clip_rect->size.y);

    check_gl_errors();

    float l = clip_rect->min.x;
    float r = clip_rect->min.x + clip_rect->size.x;
    float t = (float) clip_rect->min.y;
    float b = clip_rect->min.y + clip_rect->size.y;
    float n = -1.f;
    float f = 1.f;

    float ortho[16] = {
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

    glUseProgram(renderer->primitive_shader_program);
    check_gl_errors();
    glUniformMatrix4fv(
        renderer->primitive_matrix_location, 1, GL_FALSE, ortho);
    check_gl_errors();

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
    if (glyph_count == 0)
        return;

    alia_memory_system* memory = alia_ui_memory(renderer->system);
    alia_arena_allocator rect_alloc
        = alia_memory_open_arena(memory, renderer->rect_instance_pool);
    primitive_instance* primitive_instances
        = alia::arena_alloc_array<primitive_instance>(rect_alloc, glyph_count);

    {
        primitive_instance* instance = primitive_instances;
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
                instance->min = box.min;
                instance->size = box.size;
                instance->color = run->color;
                instance->primitive_type = k_instance_type_msdf_glyph;
                std::memset(instance->data_a, 0, sizeof(instance->data_a));
                std::memset(instance->data_b, 0, sizeof(instance->data_b));
                instance->data_a[0] = glyph.uv_rect[0];
                instance->data_a[1] = glyph.uv_rect[1];
                instance->data_a[2] = glyph.uv_rect[2];
                instance->data_a[3] = glyph.uv_rect[3];
                instance->data_b[0] = run->sdf_scale;
                ++instance;
            }
        }
    }

    if (renderer->msdf_atlas_texture != 0)
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, renderer->msdf_atlas_texture);
        glUniform1i(renderer->msdf_sampler_location, 0);
    }

    glBindBuffer(GL_ARRAY_BUFFER, renderer->instance_vbo);
    glBufferData(
        GL_ARRAY_BUFFER,
        sizeof(primitive_instance) * glyph_count,
        primitive_instances,
        GL_STREAM_DRAW);

    alia_memory_commit_arena(
        memory, renderer->rect_instance_pool, &rect_alloc);
    alia_memory_trim(
        memory, renderer->rect_instance_pool, ALIA_MEMORY_RETAIN_PEAK);

    check_gl_errors();

    glBindVertexArray(renderer->vao);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, GLsizei(glyph_count));

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    if (renderer->msdf_atlas_texture != 0)
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
}

char const* user_shader_vertex_source = R"(
layout(location = 0) in vec2 position;
void main()
{
    gl_Position = vec4(position, 0.0, 1.0);
}
)";

static size_t
user_shader_params_ubo_bytes(size_t params_size)
{
    if (params_size == 0)
        return 16;
    return (params_size + 15u) & ~size_t(15u);
}

bool
ensure_user_shader_geometry(alia_gl_renderer* renderer)
{
    if (renderer->user_shader_vao != 0 && renderer->user_shader_vbo != 0
        && renderer->user_shader_frame_ubo != 0)
        return true;

    float vertices[] = {
        -1.f,
        -1.f,
        1.f,
        -1.f,
        1.f,
        1.f,
        -1.f,
        1.f,
        -1.f,
        -1.f,
        1.f,
        1.f,
    };

    if (renderer->user_shader_vao == 0 || renderer->user_shader_vbo == 0)
    {
        glGenVertexArrays(1, &renderer->user_shader_vao);
        glGenBuffers(1, &renderer->user_shader_vbo);
        glBindVertexArray(renderer->user_shader_vao);
        glBindBuffer(GL_ARRAY_BUFFER, renderer->user_shader_vbo);
        glBufferData(
            GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        glEnableVertexAttribArray(0);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    if (renderer->user_shader_frame_ubo == 0)
    {
        glGenBuffers(1, &renderer->user_shader_frame_ubo);
        glBindBuffer(GL_UNIFORM_BUFFER, renderer->user_shader_frame_ubo);
        glBufferData(GL_UNIFORM_BUFFER, 32, nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
    }

    return renderer->user_shader_vao != 0 && renderer->user_shader_vbo != 0
        && renderer->user_shader_frame_ubo != 0;
}

void
bind_user_shader_uniform_blocks(
    GLuint program,
    size_t params_size,
    size_t ubo_bytes,
    gl_user_shader_slot* slot)
{
    GLint block_count = 0;
    glGetProgramiv(program, GL_ACTIVE_UNIFORM_BLOCKS, &block_count);
    for (GLint i = 0; i < block_count; ++i)
    {
        GLint data_size = 0;
        glGetActiveUniformBlockiv(
            program, GLuint(i), GL_UNIFORM_BLOCK_DATA_SIZE, &data_size);
        if (data_size == 32 && slot->frame_block_index == GL_INVALID_INDEX)
            slot->frame_block_index = GLuint(i);
        else if (
            params_size > 0 && size_t(data_size) == ubo_bytes
            && slot->params_block_index == GL_INVALID_INDEX)
            slot->params_block_index = GLuint(i);
    }

    // Legacy hand-written GLSL: named `AliaShaderParams` UBO + frame uniforms.
    if (slot->frame_block_index == GL_INVALID_INDEX)
    {
        slot->loc_region = glGetUniformLocation(program, "alia_shader_region");
        slot->loc_surface
            = glGetUniformLocation(program, "alia_shader_surface");
    }
    if (slot->params_block_index == GL_INVALID_INDEX && params_size > 0)
    {
        GLuint named = glGetUniformBlockIndex(program, "AliaShaderParams");
        if (named != GL_INVALID_INDEX)
            slot->params_block_index = named;
    }

    if (slot->frame_block_index != GL_INVALID_INDEX)
        glUniformBlockBinding(program, slot->frame_block_index, 0);
    if (slot->params_block_index != GL_INVALID_INDEX)
        glUniformBlockBinding(program, slot->params_block_index, 1);
}

void
render_user_shader_command_list(
    void* user,
    alia_draw_execution_context const* exec,
    alia_draw_batch const* batch)
{
    auto* slot = static_cast<gl_user_shader_slot*>(user);
    if (!slot || !slot->renderer || !batch || batch->count == 0)
        return;

    alia_gl_renderer* renderer = slot->renderer;
    if (!renderer->system || renderer->user_shader_vao == 0
        || slot->program == 0)
        return;

    alia_vec2f const surface_size
        = alia_vec2i_to_vec2f(renderer->surface_size);

    glDisable(GL_BLEND);
    glBindVertexArray(renderer->user_shader_vao);
    glUseProgram(slot->program);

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

        alia_gl_viewport const viewport
            = alia_viewport_region_to_gl_viewport(r, surface_size);
        glViewport(viewport.x, viewport.y, viewport.width, viewport.height);

        if (slot->frame_block_index != GL_INVALID_INDEX
            && renderer->user_shader_frame_ubo != 0)
        {
            float frame[8] = {
                r.min.x,
                r.min.y,
                r.size.x,
                r.size.y,
                surface_size.x,
                surface_size.y,
                0.f,
                0.f};
            glBindBuffer(GL_UNIFORM_BUFFER, renderer->user_shader_frame_ubo);
            glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(frame), frame);
            glBindBufferBase(
                GL_UNIFORM_BUFFER, 0, renderer->user_shader_frame_ubo);
        }
        else
        {
            if (slot->loc_region >= 0)
                glUniform4f(
                    slot->loc_region, r.min.x, r.min.y, r.size.x, r.size.y);
            if (slot->loc_surface >= 0)
                glUniform4f(
                    slot->loc_surface,
                    surface_size.x,
                    surface_size.y,
                    0.f,
                    0.f);
        }

        if (slot->params_ubo != 0 && slot->ubo_bytes > 0)
        {
            std::vector<unsigned char> blob(slot->ubo_bytes, 0);
            if (shader_cmd->params_size > 0)
            {
                size_t const copy_n
                    = shader_cmd->params_size < slot->params_size
                        ? shader_cmd->params_size
                        : slot->params_size;
                std::memcpy(
                    blob.data(), alia_shader_draw_params(shader_cmd), copy_n);
            }
            glBindBuffer(GL_UNIFORM_BUFFER, slot->params_ubo);
            glBufferSubData(
                GL_UNIFORM_BUFFER,
                0,
                GLsizeiptr(slot->ubo_bytes),
                blob.data());
            GLuint const params_binding
                = slot->frame_block_index != GL_INVALID_INDEX ? 1u : 0u;
            glBindBufferBase(
                GL_UNIFORM_BUFFER, params_binding, slot->params_ubo);
        }

        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    glBindVertexArray(0);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    glEnable(GL_BLEND);
}

int
register_shader_blob(
    alia_gl_renderer* renderer,
    alia_shader_desc const* desc,
    alia_draw_material_id* out_material_id)
{
    ALIA_ASSERT(renderer);
    ALIA_ASSERT(renderer->system);
    ALIA_ASSERT(desc);
    ALIA_ASSERT(out_material_id);

    if (desc->shader.format != ALIA_GL_SHADER_FORMAT || !desc->shader.data
        || desc->shader.size == 0)
    {
        std::fprintf(
            stderr,
            "[alia gl] shader requires FourCC GLES (ALIA_GL_SHADER_FORMAT)\n");
        return -1;
    }

    if (!ensure_user_shader_geometry(renderer))
    {
        std::fprintf(stderr, "[alia gl] user-shader geometry init failed\n");
        return -1;
    }

    // glShaderSource expects a NUL-terminated string when length is null.
    std::string source(
        static_cast<char const*>(desc->shader.data), desc->shader.size);

    GLuint program = alia_gl_create_shader_program(
        user_shader_vertex_source, source.c_str());
    if (program == 0)
    {
        std::fprintf(
            stderr, "[alia gl] user-shader program creation failed\n");
        return -1;
    }

    auto slot = std::make_unique<gl_user_shader_slot>();
    slot->renderer = renderer;
    slot->program = program;
    slot->params_size = desc->params_size;
    slot->ubo_bytes = user_shader_params_ubo_bytes(desc->params_size);

    bind_user_shader_uniform_blocks(
        program, desc->params_size, slot->ubo_bytes, slot.get());

    if (desc->params_size > 0)
    {
        if (slot->params_block_index == GL_INVALID_INDEX)
        {
            std::fprintf(
                stderr, "[alia gl] shader params uniform block missing\n");
            glDeleteProgram(program);
            return -1;
        }
        glGenBuffers(1, &slot->params_ubo);
        glBindBuffer(GL_UNIFORM_BUFFER, slot->params_ubo);
        glBufferData(
            GL_UNIFORM_BUFFER,
            GLsizeiptr(slot->ubo_bytes),
            nullptr,
            GL_DYNAMIC_DRAW);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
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
alia_gl_renderer_object_spec(void)
{
    return alia_struct_spec{
        .size = sizeof(alia_gl_renderer), .align = alignof(alia_gl_renderer)};
}

alia_gl_renderer*
alia_gl_renderer_init(void* object_storage)
{
    ALIA_ASSERT(object_storage);
    return new (object_storage) alia_gl_renderer{};
}

void
alia_gl_renderer_attach(alia_gl_renderer* renderer, alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(renderer);

    renderer_init_gpu(ui, renderer);
    set_material(
        renderer,
        ALIA_PRIMITIVE_MATERIAL_ID,
        render_primitive_command_list,
        renderer);
    set_material(
        renderer, ALIA_MSDF_MATERIAL_ID, render_msdf_command_list, renderer);
    renderer_setup_blend();

    alia_renderer_ops const ops = {
        .render = gl_render,
        .upload_msdf_atlas =
            [](void* user, alia_msdf_atlas_image const* image) {
                alia_gl_renderer_upload_msdf_atlas(
                    static_cast<alia_gl_renderer*>(user), image);
            },
        .register_shader =
            [](void* user,
               alia_shader_desc const* desc,
               alia_draw_material_id* out_material_id) {
                return register_shader_blob(
                    static_cast<alia_gl_renderer*>(user),
                    desc,
                    out_material_id);
            },
        .user = renderer,
    };
    alia_ui_system_set_renderer(ui, ALIA_SURFACE_KIND_GPU, &ops);
}

int
alia_gl_shader_register(
    alia_gl_renderer* renderer,
    alia_gl_shader_desc const* desc,
    alia_draw_material_id* out_material_id)
{
    ALIA_ASSERT(renderer);
    ALIA_ASSERT(desc);
    ALIA_ASSERT(desc->fragment_shader_source);
    ALIA_ASSERT(out_material_id);

    alia_shader_desc const portable = {
        .shader =
            {
                .format = ALIA_GL_SHADER_FORMAT,
                .data = desc->fragment_shader_source,
                .size = std::strlen(desc->fragment_shader_source),
            },
        .params_size = desc->params_size,
    };
    return register_shader_blob(renderer, &portable, out_material_id);
}

void
alia_gl_renderer_upload_msdf_atlas(
    alia_gl_renderer* renderer, alia_msdf_atlas_image const* image)
{
    ALIA_ASSERT(renderer);
    ALIA_ASSERT(image);
    ALIA_ASSERT(image->rgb);

    int const width = image->width;
    int const height = image->height;
    unsigned char const* const atlas_rgb = image->rgb;

    if (renderer->msdf_atlas_texture != 0)
    {
        glDeleteTextures(1, &renderer->msdf_atlas_texture);
        renderer->msdf_atlas_texture = 0;
    }

    glGenTextures(1, &renderer->msdf_atlas_texture);
    glBindTexture(GL_TEXTURE_2D, renderer->msdf_atlas_texture);
    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        GL_RGB8,
        width,
        height,
        0,
        GL_RGB,
        GL_UNSIGNED_BYTE,
        atlas_rgb);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}

alia_memory_pool_id
alia_gl_renderer_pool(alia_gl_renderer* renderer, alia_gl_pool name)
{
    ALIA_ASSERT(renderer);
    switch (name)
    {
        case ALIA_GL_POOL_RECT_INSTANCES:
            return renderer->rect_instance_pool;
        case ALIA_GL_POOL_BATCH_SCRATCH:
            return renderer->batch_scratch_pool;
    }
    alia_panic_info info = {
        .reason = ALIA_PANIC_API_MISUSE,
        .subsystem = "memory",
        .msg = "GL pool name",
    };
    alia_panic_now(&info);
    return 0;
}

void
alia_gl_renderer_destroy(alia_gl_renderer* renderer)
{
    ALIA_ASSERT(renderer);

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
        if (slot->program != 0)
            glDeleteProgram(slot->program);
        if (slot->params_ubo != 0)
            glDeleteBuffers(1, &slot->params_ubo);
    }
    renderer->user_shaders.clear();
    if (renderer->user_shader_vbo != 0)
    {
        glDeleteBuffers(1, &renderer->user_shader_vbo);
        renderer->user_shader_vbo = 0;
    }
    if (renderer->user_shader_vao != 0)
    {
        glDeleteVertexArrays(1, &renderer->user_shader_vao);
        renderer->user_shader_vao = 0;
    }
    if (renderer->user_shader_frame_ubo != 0)
    {
        glDeleteBuffers(1, &renderer->user_shader_frame_ubo);
        renderer->user_shader_frame_ubo = 0;
    }

    if (renderer->msdf_atlas_texture != 0)
    {
        glDeleteTextures(1, &renderer->msdf_atlas_texture);
        renderer->msdf_atlas_texture = 0;
    }
    if (renderer->primitive_shader_program != 0)
    {
        glDeleteProgram(renderer->primitive_shader_program);
        renderer->primitive_shader_program = 0;
    }
    if (renderer->vbo != 0)
    {
        glDeleteBuffers(1, &renderer->vbo);
        renderer->vbo = 0;
    }
    if (renderer->instance_vbo != 0)
    {
        glDeleteBuffers(1, &renderer->instance_vbo);
        renderer->instance_vbo = 0;
    }
    if (renderer->vao != 0)
    {
        glDeleteVertexArrays(1, &renderer->vao);
        renderer->vao = 0;
    }
    if (renderer->present_program != 0)
    {
        glDeleteProgram(renderer->present_program);
        renderer->present_program = 0;
        renderer->present_sampler_location = -1;
    }
    release_linear_target(renderer->primary_target);
    renderer->pass_draw_fbo = 0;

    renderer->materials.clear();
}

} // extern "C"
