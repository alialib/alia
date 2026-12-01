#include <alia/abi/base/geometry.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/drawing/commands.h>

#include <alia/impl/context.hpp>
#include <alia/ui/display/builder.h>

extern "C" {

void*
alia_draw_command_alloc(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_draw_material_id material_id,
    size_t size)
{
    ALIA_ASSERT(alia_is_draw_pass(ctx));
    alia_display_list_builder& r = *alia_ctx_output(ctx)->builder;
    ALIA_ASSERT(r.current_scope != ALIA_SCOPE_INDEX_NONE);

    alia_offset const payload_offset = alia_arena_alloc(&r.payloads, size);

    auto* header = static_cast<alia_draw_command_header*>(alia_arena_ptr(
        &r.headers,
        alia_arena_alloc(&r.headers, sizeof(alia_draw_command_header))));
    header->material = material_id;
    header->z = z_index;
    header->scope = r.current_scope;
    header->draw_id = id;
    header->payload_offset = static_cast<uint32_t>(payload_offset);
    header->payload_size = static_cast<uint32_t>(size);
    ++r.command_count;

    return alia_arena_ptr(&r.payloads, payload_offset);
}

void*
alia_draw_payload_alloc(alia_ui_context* ctx, size_t size)
{
    ALIA_ASSERT(alia_is_draw_pass(ctx));
    alia_display_list_builder& r = *alia_ctx_output(ctx)->builder;
    return alia_arena_ptr(
        &r.payloads,
        alia_arena_alloc(&r.payloads, ALIA_MIN_ALIGNED_SIZE(size)));
}

} // extern "C"
