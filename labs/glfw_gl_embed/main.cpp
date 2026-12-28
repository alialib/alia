// GLFW + OpenGL embed smoke test: own window/loop, Alia UI + GL renderer.

#include <alia/platforms/glfw/input_glue.h>
#include <alia/renderers/gl/renderer.h>

#include <alia/abi/base/geometry.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/kernel/effects.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/events.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/palette_generation.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>
#include <alia/ui/system/internal_api.h>

#include "alia_stock_fonts.h"

#include <glad/glad.h>

#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstring>
#include <vector>

using namespace alia;

namespace {

alia_ui_system* g_ui = nullptr;
alia_gl_renderer* g_renderer = nullptr;
alia_msdf_text_engine* g_text_engine = nullptr;
alia_glfw_ui_binding g_binding{};
float g_value = 0.35f;

bool
setup_stock_text()
{
    alia_font_atlas const& atlas = *alia_stock_fonts.atlas;
    std::vector<uint8_t> atlas_rgb(alia_font_atlas_image_size(&atlas));
    std::vector<uint8_t> scratch(alia_font_atlas_decompress_scratch_size());
    alia_font_atlas_decompress(&atlas, atlas_rgb.data(), scratch.data());

    alia_msdf_atlas_image const atlas_image = {
        .rgb = atlas_rgb.data(),
        .width = atlas.width,
        .height = atlas.height,
    };
    alia_gl_renderer_upload_msdf_atlas(g_renderer, &atlas_image);

    g_text_engine = alia_msdf_create_text_engine(
        alia_ui_memory(g_ui), atlas.fonts, alia_stock_fonts.font_count);
    return g_text_engine != nullptr;
}

void
teardown_stock_text()
{
    if (!g_ui)
        return;
    if (g_text_engine)
    {
        alia_msdf_destroy_text_engine(g_text_engine);
        g_text_engine = nullptr;
    }
}

void
embed_controller(void* /*user*/, alia_ui_context* ctx)
{
    alia_instance_id const base_id
        = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));

    if (alia_is_draw_pass(ctx))
    {
        alia_vec2i const size = alia_ui_surface_get_size(alia_ctx_system(ctx));
        alia_srgba8 const bg = alia_srgba8_from_srgb8(alia_palette_color_srgb(
            alia_palette_active(ctx), ALIA_STYLE_COLOR_SURFACE));
        alia_draw_box(
            ctx,
            {base_id, 0},
            0,
            {{0.f, 0.f}, {float(size.x), float(size.y)}},
            {.fill_color = bg,
             .corner_radius = 0.f,
             .border_width = 0.f,
             .border_color = bg});

        if (g_text_engine)
        {
            char const* const label = "Hello GLFW+GL";
            alia_srgba8 const text_color
                = alia_srgba8_from_srgb8(alia_palette_color_srgb(
                    alia_palette_active(ctx), ALIA_STYLE_COLOR_TEXT));
            alia_msdf_draw_text(
                g_text_engine,
                ctx,
                {base_id, 1},
                2,
                label,
                std::strlen(label),
                28.f,
                {40.f, 48.f},
                text_color,
                alia_stock_fonts.roles[ALIA_SHELL_TYPEFACE_TEXT]);
        }

        alia_draw_rounded_box(
            ctx,
            {base_id, 2},
            1,
            {{40.f, 120.f}, {280.f, 120.f}},
            {uint8_t(70 + g_value * 185),
             140,
             uint8_t(255 - g_value * 120),
             255},
            16.f);
    }

    alia_layout_inset_begin(ctx, alia_edge_offsets_make_uniform(32.f), 0);
    alia_layout_column_begin(ctx, ALIA_GROW | ALIA_FILL, 24.f);
    {
        alia_double_signal signal{
            .flags = ALIA_SIGNAL_READABLE | ALIA_SIGNAL_WRITABLE,
            .value = g_value,
        };
        alia_slider(
            ctx, &signal, 0.0, 1.0, 0.001, ALIA_FILL_X, false, nullptr);
        if (signal.flags & ALIA_SIGNAL_WRITTEN)
        {
            float const value = static_cast<float>(signal.value);
            alia_post_write(
                alia_ctx_kernel(ctx), &g_value, &value, sizeof(g_value));
        }
    }
    alia_layout_column_end(ctx);
    alia_layout_inset_end(ctx);
}

} // namespace

int
main()
{
    if (!glfwInit())
    {
        std::fprintf(stderr, "[alia glfw_gl_embed] glfwInit failed\n");
        return 1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window
        = glfwCreateWindow(900, 600, "Alia GLFW+GL Embed", nullptr, nullptr);
    if (!window)
    {
        std::fprintf(stderr, "[alia glfw_gl_embed] glfwCreateWindow failed\n");
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress)))
    {
        std::fprintf(stderr, "[alia glfw_gl_embed] gladLoadGLLoader failed\n");
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    alia_struct_spec const ui_spec = alia_ui_system_object_spec();
    void* ui_storage = alia_object_alloc(ui_spec);
    if (!ui_storage)
    {
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    g_ui = alia_ui_system_init(
        ui_storage,
        {embed_controller, nullptr},
        {900, 600},
        alia_memory_ops_system());
    if (!g_ui)
    {
        alia_object_free(ui_storage);
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    {
        alia_palette_spec spec;
        alia_palette_spec_init(&spec);
        alia_palette_spec_give(
            &spec,
            ALIA_STYLE_COLOR_PRIMARY,
            alia_oklch_from_srgb8({70, 140, 255}),
            ALIA_PALETTE_GIVEN_H | ALIA_PALETTE_GIVEN_C);
        alia_palette palette = alia_ui_style_environment(g_ui)->palette;
        alia_palette_complete(&palette, &spec);
        alia_ui_set_palette(g_ui, &palette);
    }

    alia_struct_spec const renderer_spec = alia_gl_renderer_object_spec();
    void* renderer_storage = alia_object_alloc(renderer_spec);
    if (!renderer_storage)
    {
        alia_ui_system_destroy(g_ui);
        alia_object_free(ui_storage);
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    g_renderer = alia_gl_renderer_init(renderer_storage);
    alia_gl_renderer_attach(g_renderer, g_ui);

    if (!setup_stock_text())
    {
        std::fprintf(stderr, "[alia glfw_gl_embed] MSDF text setup failed\n");
        alia_gl_renderer_destroy(g_renderer);
        alia_object_free(renderer_storage);
        alia_ui_system_destroy(g_ui);
        alia_object_free(ui_storage);
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    g_binding.ui = g_ui;
    alia_glfw_install_surface_callbacks(window, &g_binding);
    alia_glfw_install_default_input_callbacks(window, &g_binding);

    alia_glfw_sync_surface(window, g_ui);
    refresh_system(*g_ui);
    alia_ui_mark_dirty(g_ui);

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();
        alia_glfw_sync_surface(window, g_ui);

        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        glViewport(0, 0, width, height);
        glClearColor(0.06f, 0.07f, 0.10f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);

        alia_ui_system_update(g_ui);
        alia_ui_render(g_ui);

        glfwSwapBuffers(window);
    }

    teardown_stock_text();
    alia_gl_renderer_destroy(g_renderer);
    alia_object_free(renderer_storage);
    alia_ui_system_destroy(g_ui);
    alia_object_free(ui_storage);
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
