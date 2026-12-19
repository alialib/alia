#pragma once

#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/detached.h>
#include <alia/abi/ui/layout/popup.h>
#include <alia/abi/ui/system/api.h>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/substrate.hpp>

#include <utility>

namespace alia {

// Emit `content` as a detached popup anchored to `anchor`.
// `anchor` is a layout box from this frame. Call this only while the popup
// should be open. On non-refresh passes, this measures the content, places it
// within the current surface, assigns that size, emits it as an overlay (so
// that it escapes enclosing clips and scroll containers), and raises the
// z-order by one layer.
// The content gets its natural size if there's room next to the anchor. (So a
// paragraph takes as much of the surface's width as it can use unless the
// content limits it.)
// `min_size` is a floor in the same space as `anchor`. A non-positive
// component means no floor on that axis.
template<class Content>
void
popup(ui_context ctx, alia_box anchor, alia_vec2f min_size, Content&& content)
{
    // A zeroed detached layout tree is valid.
    auto data = use_memory<alia_layout_detached>(ctx);

    if (is_refresh_event(ctx))
    {
        alia_layout_detached_begin(ctx, data.ptr);
        std::forward<Content>(content)();
        alia_layout_detached_end(ctx);
        return;
    }

    ALIA_ASSERT(alia_ctx_system(ctx));
    ALIA_ASSERT(
        alia_bump_allocator_is_bound(alia_ctx_scratch(alia_ctx_kernel(ctx))));

    // The overlay doesn't change local coordinates, so the anchor and the
    // surface bounds are both in local coordinates here.
    alia_box const bounds = alia_geometry_push_overlay(ctx);
    alia_vec2f const preferred = alia_layout_detached_measure(
        ctx, data.ptr, alia_popup_max_size(anchor, bounds));
    alia_box const placed
        = alia_popup_place(anchor, preferred, min_size, bounds);
    alia_layout_detached_assign(ctx, data.ptr, placed.size);

    alia_geometry_push_z_offset(ctx, ALIA_Z_LAYER_SPACING);
    alia_geometry_push_translation(ctx, placed.min);

    alia_layout_detached_begin(ctx, data.ptr);
    std::forward<Content>(content)();
    alia_layout_detached_end(ctx);

    alia_geometry_pop_translation(ctx);
    alia_geometry_pop_z(ctx);
    alia_geometry_pop_overlay(ctx);
}

// Emit `content` as a detached popup anchored to `anchor`.
// The popup is at least as wide as `anchor`. There is no minimum height.
template<class Content>
void
popup(ui_context ctx, alia_box anchor, Content&& content)
{
    popup(
        ctx,
        anchor,
        alia_vec2f_make(anchor.size.x, 0.f),
        std::forward<Content>(content));
}

} // namespace alia
