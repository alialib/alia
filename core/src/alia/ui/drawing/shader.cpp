#include <alia/abi/ui/drawing/shader.h>

#include <alia/abi/base/arena.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/events.hpp>
#include <alia/ui/system/object.h>

#include <cstring>

using namespace alia::operators;

namespace alia {

struct shader_component_data
{
    uint32_t reserved;
};

} // namespace alia

using namespace alia;

ALIA_EXTERN_C_BEGIN

int
alia_ui_register_shader(
    alia_ui_system* ui,
    alia_shader_desc const* desc,
    alia_draw_material_id* out_material_id)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(desc);
    ALIA_ASSERT(out_material_id);
    alia_renderer_ops const& gpu = ui->renderers[ALIA_SURFACE_KIND_GPU];
    if (!gpu.register_shader)
        return -1;
    return gpu.register_shader(gpu.user, desc, out_material_id);
}

void
alia_draw_shader(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_draw_material_id material_id,
    alia_box region,
    void const* params,
    size_t params_size)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_is_draw_pass(ctx));
    ALIA_ASSERT(params_size == 0 || params != nullptr);
    ALIA_ASSERT(params_size <= UINT16_MAX);

    alia_shader_draw_command* command
        = (alia_shader_draw_command*) alia_draw_command_alloc(
            ctx,
            id,
            z_index,
            material_id,
            ALIA_MIN_ALIGNED_SIZE(sizeof(alia_shader_draw_command)));

    command->region = region;
    command->params_size = (uint16_t) params_size;
    command->params = nullptr;

    if (params_size > 0)
    {
        void* blob = alia_draw_payload_alloc(ctx, params_size);
        std::memcpy(blob, params, params_size);
        command->params = blob;
    }
}

alia_element_id
alia_do_shader(
    alia_ui_context* ctx,
    alia_z_index z_index,
    alia_draw_material_id material_id,
    void const* params,
    size_t params_size,
    alia_layout_flags_t layout_flags,
    alia_vec2f min_size)
{
    static constexpr alia_substrate_field_type shader_component_data_field
        = ALIA_FIELD_TYPE(
            shader_component_data, &alia_core_module, "shader_component_data");
    alia_substrate_use_result result = alia_substrate_use_inline(
        alia_ctx_kernel(ctx),
        &shader_component_data_field,
        ALIA_SITE(nullptr));
    shader_component_data* data = (shader_component_data*) result.ptr;
    if (result.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
        data->reserved = 0;

    alia_element_id const id = alia_element_use_id(alia_ctx_kernel(ctx));

    alia_event_category const category = get_event_category(*ctx);
    if (category == ALIA_CATEGORY_REFRESH)
    {
        alia_layout_leaf_emit(
            ctx,
            alia_layout_content_metrics_make(
                alia_vec2f{min_size.x, min_size.y}),
            layout_flags);
        return id;
    }

    alia_box const box = alia_layout_consume_box(ctx);

    if (alia_is_draw_pass(ctx))
    {
        alia_shader_draw_command* command
            = (alia_shader_draw_command*) alia_draw_command_alloc(
                ctx,
                {id.instance, 0},
                z_index,
                material_id,
                ALIA_MIN_ALIGNED_SIZE(sizeof(alia_shader_draw_command)));
        command->region = box;
        command->params_size = (uint16_t) params_size;
        command->params = nullptr;
        if (params_size > 0)
        {
            ALIA_ASSERT(params != nullptr);
            ALIA_ASSERT(params_size <= UINT16_MAX);
            void* blob = alia_draw_payload_alloc(ctx, params_size);
            std::memcpy(blob, params, params_size);
            command->params = blob;
        }
    }

    return id;
}

ALIA_EXTERN_C_END
