#include <alia/abi/prelude.h>
#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/targets.h>
#include <alia/abi/ui/system/renderer.h>

#include <alia/abi/kernel/substrate.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/context.hpp>
#include <alia/ui/display/builder.h>
#include <alia/ui/system/object.h>

namespace {

struct draw_target_scope
{
    alia_vec2f offset;
    alia_clip_state clip;
};

struct draw_target_slot
{
    alia_ui_system* ui = nullptr;
    alia_draw_target_id id = ALIA_DRAW_TARGET_PRIMARY;
};

bool
draw_target_slot_cleanup(
    alia_substrate_system*, void* ptr, alia_substrate_cleanup_mode)
{
    // The target is released at every level of cleanup.
    auto* slot = static_cast<draw_target_slot*>(ptr);
    if (slot->ui && slot->id != ALIA_DRAW_TARGET_PRIMARY)
        alia_draw_target_destroy(slot->ui, slot->id);
    slot->id = ALIA_DRAW_TARGET_PRIMARY;
    slot->ui = nullptr;
    return false;
}

} // namespace

extern "C" {

alia_draw_target_id
alia_draw_target_create(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    alia_renderer_ops const& gpu = ui->renderers[ALIA_SURFACE_KIND_GPU];
    if (!gpu.draw_target_create)
        return ALIA_DRAW_TARGET_PRIMARY;
    return gpu.draw_target_create(gpu.user);
}

void
alia_draw_target_destroy(alia_ui_system* ui, alia_draw_target_id target)
{
    ALIA_ASSERT(ui);
    if (target == ALIA_DRAW_TARGET_PRIMARY)
        return;
    alia_renderer_ops const& gpu = ui->renderers[ALIA_SURFACE_KIND_GPU];
    if (gpu.draw_target_destroy)
        gpu.draw_target_destroy(gpu.user, target);
}

void
alia_draw_target_ensure_size(
    alia_ui_system* ui, alia_draw_target_id target, alia_vec2i size)
{
    ALIA_ASSERT(ui);
    if (target == ALIA_DRAW_TARGET_PRIMARY)
        return;
    alia_renderer_ops const& gpu = ui->renderers[ALIA_SURFACE_KIND_GPU];
    if (gpu.draw_target_ensure_size)
        gpu.draw_target_ensure_size(gpu.user, target, size);
}

alia_draw_target_id
alia_draw_target_use(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    static constexpr alia_substrate_field_type draw_target_slot_field
        = {.alignment = alignof(draw_target_slot),
           .size = sizeof(draw_target_slot),
           .cleanup = draw_target_slot_cleanup,
           .module = &alia_core_module,
           .name = "draw_target_slot",
           .describe = nullptr};
    alia_substrate_use_result const result = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &draw_target_slot_field, ALIA_SITE(nullptr));
    auto* slot = reinterpret_cast<draw_target_slot*>(result.ptr);
    if (result.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
        *slot = draw_target_slot{};

    // Recreate after a fresh allocation or after a cleanup emptied the slot.
    if (slot->ui == nullptr || slot->id == ALIA_DRAW_TARGET_PRIMARY)
    {
        slot->ui = alia_ctx_system(ctx);
        slot->id = alia_draw_target_create(alia_ctx_system(ctx));
    }
    return slot->id;
}

void
alia_draw_target_begin(
    alia_ui_context* ctx, alia_draw_target_id target, alia_vec2f size)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_ctx_geometry(ctx));
    ALIA_ASSERT(alia_is_draw_pass(ctx));
    ALIA_ASSERT(target != ALIA_DRAW_TARGET_PRIMARY);
    ALIA_ASSERT(size.x > 0.f && size.y > 0.f);

    alia_vec2i const pixel_size = {int(size.x + 0.5f), int(size.y + 0.5f)};
    alia_draw_target_ensure_size(alia_ctx_system(ctx), target, pixel_size);

    auto& saved = alia::stack_push<draw_target_scope>(alia_ctx_kernel(ctx));
    saved = {
        .offset = alia_ctx_geometry(ctx)->offset,
        .clip = alia_ctx_geometry(ctx)->clip,
    };

    alia_box* clip_pointer
        = alia::arena_new<alia_box>(*alia_ctx_scratch(alia_ctx_kernel(ctx)));
    *clip_pointer = alia_box{{0.f, 0.f}, size};

    alia_ctx_geometry(ctx)->offset = {0.f, 0.f};
    alia_ctx_geometry(ctx)->clip = {
        .box = *clip_pointer,
        .pointer = clip_pointer,
        .id = alia_ctx_geometry(ctx)->next_clip_id,
    };
    ++alia_ctx_geometry(ctx)->next_clip_id;
    alia::builder_push_target(
        *alia::builder_of(ctx), alia_ctx_geometry(ctx)->offset, target, size);
}

void
alia_draw_target_end(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_ctx_geometry(ctx));
    ALIA_ASSERT(alia_is_draw_pass(ctx));
    alia::builder_pop(*alia::builder_of(ctx));
    auto& saved = alia::stack_pop<draw_target_scope>(alia_ctx_kernel(ctx));
    alia_ctx_geometry(ctx)->offset = saved.offset;
    alia_ctx_geometry(ctx)->clip = saved.clip;
}

void
alia_draw_target(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_draw_target_id source,
    alia_box dest,
    float opacity)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_is_draw_pass(ctx));
    ALIA_ASSERT(source != ALIA_DRAW_TARGET_PRIMARY);
    ALIA_ASSERT(source != alia_ctx_output(ctx)->builder->current_target);

    auto* command = (alia_draw_target_command*) alia_draw_command_alloc(
        ctx,
        id,
        z_index,
        ALIA_DRAW_TARGET_MATERIAL_ID,
        ALIA_MIN_ALIGNED_SIZE(sizeof(alia_draw_target_command)));
    command->source = source;
    command->dest = dest;
    command->opacity = opacity;
}

} // extern "C"
