#ifndef ALIA_ABI_UI_GEOMETRY_API_H
#define ALIA_ABI_UI_GEOMETRY_API_H

#include <alia/abi/kernel/routing.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/geometry/types.h>

ALIA_EXTERN_C_BEGIN

// The geometry API maintains the current coordinate frame, clip, scale and Z
// index during every pass. Input passes use it to express the pointer in local
// coordinates, and output passes use it to place what they emit. During output
// passes, the push functions below also open the corresponding scopes in the
// display list.

// Begin clipping to `box`, which is in the same space as the geometry offset
// (i.e., local coordinates translated by `alia_geometry_context::offset`).
// `id` is the stable identity of the clip. Like any draw ID, it's the instance
// ID of the component that clips, with a part number that the component
// chooses, so it can't be ALIA_DRAW_ID_NONE.
void
alia_geometry_push_clip_box(
    alia_ui_context* ctx, alia_draw_id id, alia_box box);

void
alia_geometry_pop_clip_box(alia_ui_context* ctx);

void
alia_geometry_push_translation(alia_ui_context* ctx, alia_vec2f offset);

void
alia_geometry_pop_translation(alia_ui_context* ctx);

// Begin the content of a scroll container. `viewport` is in the current local
// coordinates. This clips to the viewport and shifts local coordinates so that
// `(0, 0)` is the top-left corner of the content, scrolled by `offset`.
// `native` indicates that the platform scrolls the container itself.
void
alia_geometry_push_scroll(
    alia_ui_context* ctx,
    alia_element_id id,
    alia_box viewport,
    alia_vec2f content_size,
    alia_vec2f offset,
    uint8_t scrollable_axes,
    bool native);

void
alia_geometry_pop_scroll(alia_ui_context* ctx);

// Begin an overlay. An overlay escapes all enclosing clip and scroll
// containers and is positioned relative to the current surface. Local
// coordinates are unchanged. (This is likely against your intuition of how it
// should work, and it is also likely to change in the future.)
// It returns the bounds of the current surface in local coordinates (for now).
alia_box
alia_geometry_push_overlay(alia_ui_context* ctx);

void
alia_geometry_pop_overlay(alia_ui_context* ctx);

// Begin a nested surface of `kind`. `bounds` is in the current local
// coordinates, and local coordinates are unchanged inside the surface. `id`
// is the stable identity of the surface.
//
// If the current surface can't host a nested surface of `kind`, the content
// is emitted inline instead (clipped to `bounds`), and it stays on the current
// surface. Currently, only native surfaces can host nested GPU surfaces.
void
alia_geometry_push_surface(
    alia_ui_context* ctx,
    alia_instance_id id,
    alia_box bounds,
    alia_surface_kind kind);

void
alia_geometry_pop_surface(alia_ui_context* ctx);

// Multiply the current geometry scale by `factor` for a nested region.
void
alia_geometry_push_scale(alia_ui_context* ctx, float factor);

void
alia_geometry_pop_scale(alia_ui_context* ctx);

// Push a new Z base index.
void
alia_geometry_push_z_base(alia_ui_context* ctx, alia_z_index z_base);

// Push a new Z base index, increased by `delta` above the current Z base.
void
alia_geometry_push_z_offset(alia_ui_context* ctx, alia_z_index delta);

void
alia_geometry_pop_z(alia_ui_context* ctx);

static inline float
alia_px(alia_ui_context* ctx, float logical_px)
{
    return logical_px * alia_ctx_geometry(ctx)->scale;
}

// Get the absolute Z index for `plane` in the current layer.
static inline alia_z_index
alia_z(alia_ui_context* ctx, alia_z_index plane)
{
    return (alia_z_index) (alia_ctx_geometry(ctx)->z_base + plane);
}

static inline alia_box
alia_geometry_get_clip_box(alia_ui_context* ctx)
{
    return alia_ctx_geometry(ctx)->clip.box;
}

// Get the capabilities of the surface that content is currently emitted into.
static inline alia_surface_caps_t
alia_geometry_get_surface_caps(alia_ui_context* ctx)
{
    return alia_ctx_geometry(ctx)->surface_caps;
}

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_GEOMETRY_API_H */
