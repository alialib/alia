#pragma once

// Scroll scope test support. Not part of the public alia API.

#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/context.hpp>
#include <alia/ui/display/builder.h>
#include <alia/ui/geometry_internal.h>

namespace alia::test {

// Open a scroll scope directly, the same way the scroll region does. This
// lets tests control the viewport, content size and offset exactly, without
// going through layout. `platform_scrollbars` is as in
// `alia::builder_push_scroll`.
inline void
push_scroll_scope(
    alia_ui_context* ctx,
    alia_element_id id,
    alia_box viewport,
    alia_vec2f content_size,
    alia_vec2f offset,
    uint8_t scrollable_axes,
    alia_scrollbar_colors const* platform_scrollbars)
{
    alia_geometry_context& g = *alia_ctx_geometry(ctx);
    alia::stack_push<alia_geometry_context>(alia_ctx_kernel(ctx)) = g;
    bool const native = (g.surface_caps & ALIA_SURFACE_CAP_NATIVE_SCROLL) != 0;
    alia::set_clip_box(ctx, alia_box_translate(viewport, g.offset));
    if (alia_display_list_builder* builder = alia::builder_of(ctx))
    {
        alia::builder_push_scroll(
            *builder,
            g.offset,
            id,
            viewport,
            content_size,
            offset,
            scrollable_axes,
            native,
            platform_scrollbars);
    }
    g.offset.x += viewport.min.x - offset.x;
    g.offset.y += viewport.min.y - offset.y;
}

// Close the scroll scope from the matching `push_scroll_scope`.
inline void
pop_scroll_scope(alia_ui_context* ctx)
{
    if (alia_display_list_builder* builder = alia::builder_of(ctx))
        alia::builder_pop(*builder);
    alia_geometry_context const saved
        = alia::stack_pop<alia_geometry_context>(alia_ctx_kernel(ctx));
    alia_geometry_context& g = *alia_ctx_geometry(ctx);
    g.offset = saved.offset;
    g.clip = saved.clip;
}

} // namespace alia::test
