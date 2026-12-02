#include <alia/abi/ui/geometry/api.h>

#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/context.hpp>
#include <alia/ui/display/builder.h>

#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/stack.hpp>

using namespace alia::operators;

namespace {

// Replace the current clip state with `box` (in geometry space).
void
set_clip_box(alia_ui_context* ctx, alia_box box)
{
    alia_box* pointer
        = alia::arena_new<alia_box>(*alia_ctx_scratch(alia_ctx_kernel(ctx)));
    *pointer = box;
    alia_ctx_geometry(ctx)->clip = {
        .box = box,
        .pointer = pointer,
        .id = alia_ctx_geometry(ctx)->next_clip_id,
    };
    ++alia_ctx_geometry(ctx)->next_clip_id;
}

// geometry state saved by the scroll, overlay and surface scopes
struct saved_scope_geometry
{
    alia_vec2f offset;
    alia_clip_state clip;
    alia_surface_kind surface_kind;
    alia_surface_caps_t surface_caps;
    alia_box surface_box;
};

void
save_scope_geometry(alia_ui_context* ctx)
{
    alia_geometry_context const& g = *alia_ctx_geometry(ctx);
    alia::stack_push<saved_scope_geometry>(alia_ctx_kernel(ctx)) = {
        .offset = g.offset,
        .clip = g.clip,
        .surface_kind = g.surface_kind,
        .surface_caps = g.surface_caps,
        .surface_box = g.surface_box,
    };
}

void
restore_scope_geometry(alia_ui_context* ctx)
{
    saved_scope_geometry& saved
        = alia::stack_pop<saved_scope_geometry>(alia_ctx_kernel(ctx));
    alia_geometry_context& g = *alia_ctx_geometry(ctx);
    g.offset = saved.offset;
    g.clip = saved.clip;
    g.surface_kind = saved.surface_kind;
    g.surface_caps = saved.surface_caps;
    g.surface_box = saved.surface_box;
}

} // namespace

extern "C" {

void
alia_geometry_push_clip_box(
    alia_ui_context* ctx, alia_draw_id id, alia_box box)
{
    alia_clip_state& saved_clip
        = alia::stack_push<alia_clip_state>(alia_ctx_kernel(ctx));
    saved_clip = alia_ctx_geometry(ctx)->clip;
    set_clip_box(ctx, box);
    if (alia_display_list_builder* r = alia::builder_of(ctx))
        alia::builder_push_clip(*r, id, box);
}

void
alia_geometry_pop_clip_box(alia_ui_context* ctx)
{
    if (alia_display_list_builder* r = alia::builder_of(ctx))
        alia::builder_pop(*r);
    alia_clip_state& saved_clip
        = alia::stack_pop<alia_clip_state>(alia_ctx_kernel(ctx));
    alia_ctx_geometry(ctx)->clip = saved_clip;
}

void
alia_geometry_push_translation(alia_ui_context* ctx, alia_vec2f offset)
{
    alia_vec2f& saved_offset
        = alia::stack_push<alia_vec2f>(alia_ctx_kernel(ctx));
    saved_offset = alia_ctx_geometry(ctx)->offset;
    alia_ctx_geometry(ctx)->offset += offset;
    if (alia_display_list_builder* r = alia::builder_of(ctx))
        alia::builder_push_translation(*r, offset);
}

void
alia_geometry_pop_translation(alia_ui_context* ctx)
{
    if (alia_display_list_builder* r = alia::builder_of(ctx))
        alia::builder_pop(*r);
    alia_vec2f& saved_offset
        = alia::stack_pop<alia_vec2f>(alia_ctx_kernel(ctx));
    alia_ctx_geometry(ctx)->offset = saved_offset;
}

void
alia_geometry_push_scroll(
    alia_ui_context* ctx,
    alia_element_id id,
    alia_box viewport,
    alia_vec2f content_size,
    alia_vec2f offset,
    uint8_t scrollable_axes,
    bool native)
{
    save_scope_geometry(ctx);
    alia_geometry_context& g = *alia_ctx_geometry(ctx);
    set_clip_box(ctx, alia_box_translate(viewport, g.offset));
    if (alia_display_list_builder* r = alia::builder_of(ctx))
    {
        alia::builder_push_scroll(
            *r,
            g.offset,
            id,
            viewport,
            content_size,
            offset,
            scrollable_axes,
            native);
    }
    g.offset += viewport.min - offset;
}

void
alia_geometry_pop_scroll(alia_ui_context* ctx)
{
    if (alia_display_list_builder* r = alia::builder_of(ctx))
        alia::builder_pop(*r);
    restore_scope_geometry(ctx);
}

alia_box
alia_geometry_push_overlay(alia_ui_context* ctx)
{
    save_scope_geometry(ctx);
    alia_geometry_context& g = *alia_ctx_geometry(ctx);
    set_clip_box(ctx, g.surface_box);
    if (alia_display_list_builder* r = alia::builder_of(ctx))
        alia::builder_push_overlay(*r, g.offset);
    return {g.surface_box.min - g.offset, g.surface_box.size};
}

void
alia_geometry_pop_overlay(alia_ui_context* ctx)
{
    if (alia_display_list_builder* r = alia::builder_of(ctx))
        alia::builder_pop(*r);
    restore_scope_geometry(ctx);
}

void
alia_geometry_push_surface(
    alia_ui_context* ctx,
    alia_instance_id id,
    alia_box bounds,
    alia_surface_kind kind)
{
    alia_geometry_context& g = *alia_ctx_geometry(ctx);
    bool const opens = kind == ALIA_SURFACE_KIND_GPU
                    && g.surface_kind == ALIA_SURFACE_KIND_NATIVE;
    // When content enters a different kind of surface, the active font
    // generally can't be drawn there (since it belongs to another text
    // engine), so content on the new surface starts out with that kind's
    // default font. The active font is saved here (below the saved geometry)
    // so that it can be restored when the surface is popped. Surfaces of the
    // same kind (e.g., overlays) keep the active font.
    if (opens)
    {
        alia_resolved_font const*& font = alia_ctx_style(ctx)->text.font;
        alia::stack_push<alia_resolved_font const*>(alia_ctx_kernel(ctx))
            = font;
        font = alia_ui_default_font(alia_ctx_system(ctx), kind);
    }
    save_scope_geometry(ctx);
    alia_box const geometry_bounds = alia_box_translate(bounds, g.offset);
    set_clip_box(ctx, geometry_bounds);
    if (alia_display_list_builder* r = alia::builder_of(ctx))
    {
        alia::builder_push_surface(
            *r,
            g.offset,
            id,
            bounds,
            alia_z(ctx, ALIA_Z_PLANE_CONTENT),
            kind,
            0,
            opens);
    }
    if (opens)
    {
        g.surface_kind = kind;
        g.surface_caps = 0;
        g.surface_box = geometry_bounds;
    }
}

void
alia_geometry_pop_surface(alia_ui_context* ctx)
{
    if (alia_display_list_builder* r = alia::builder_of(ctx))
        alia::builder_pop(*r);
    alia_surface_kind const inner_kind = alia_ctx_geometry(ctx)->surface_kind;
    restore_scope_geometry(ctx);
    // If the surface changed kinds, restore the font that was active outside
    // it. (See `alia_geometry_push_surface`.)
    if (alia_ctx_geometry(ctx)->surface_kind != inner_kind)
    {
        alia_ctx_style(ctx)->text.font
            = alia::stack_pop<alia_resolved_font const*>(alia_ctx_kernel(ctx));
    }
}

void
alia_geometry_push_scale(alia_ui_context* ctx, float factor)
{
    float& saved_scale = alia::stack_push<float>(alia_ctx_kernel(ctx));
    saved_scale = alia_ctx_geometry(ctx)->scale;
    alia_ctx_geometry(ctx)->scale *= factor;
}

void
alia_geometry_pop_scale(alia_ui_context* ctx)
{
    float& saved_scale = alia::stack_pop<float>(alia_ctx_kernel(ctx));
    alia_ctx_geometry(ctx)->scale = saved_scale;
}

void
alia_geometry_push_z_base(alia_ui_context* ctx, alia_z_index z_base)
{
    alia_z_index& saved_z_base
        = alia::stack_push<alia_z_index>(alia_ctx_kernel(ctx));
    saved_z_base = alia_ctx_geometry(ctx)->z_base;
    alia_ctx_geometry(ctx)->z_base = z_base;
}

void
alia_geometry_push_z_offset(alia_ui_context* ctx, alia_z_index delta)
{
    alia_geometry_push_z_base(ctx, alia_ctx_geometry(ctx)->z_base + delta);
}

void
alia_geometry_pop_z(alia_ui_context* ctx)
{
    alia_z_index& saved_z_base
        = alia::stack_pop<alia_z_index>(alia_ctx_kernel(ctx));
    alia_ctx_geometry(ctx)->z_base = saved_z_base;
}
}
