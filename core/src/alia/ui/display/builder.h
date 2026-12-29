#pragma once

#include <alia/abi/base/growable_buffer.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/list.h>

// The builder is reached through the output context
// (`alia_ctx_output(ctx)->builder`), which is only non-NULL during output
// passes.

// pass-local display list building state
struct alia_display_list_builder
{
    // output flags (normalized so that DRAW implies ELEMENTS)
    alia_output_flags_t flags;

    alia_growable_buffer scopes;
    // per-scope build state (`alia::scope_build_state`), parallel to `scopes`
    alia_growable_buffer build_state;
    alia_growable_buffer scope_items;
    alia_growable_buffer clips;
    alia_growable_buffer scrolls;
    alia_growable_buffer surfaces;
    alia_growable_buffer elements;
    alia_growable_buffer headers;
    alia_growable_buffer payloads;

    alia_scope_index scope_count;
    alia_scope_item_index scope_item_count;
    alia_clip_index clip_count;
    alia_scroll_index scroll_count;
    alia_surface_index surface_count;
    alia_element_index element_count;
    alia_command_index command_count;

    // scope that new scopes, elements and commands are added under
    alia_scope_index current_scope;
    // start of the open run of the current scope - The run isn't added to the
    // scope's items until it's closed (when a scope is pushed or popped, or
    // when the display list is finished), and only if it isn't empty.
    alia_command_index run_first_command;
    alia_element_index run_first_element;
    // surface that the current scope belongs to
    alia_surface_index current_surface;
    // draw target that the current scope paints into
    alia_draw_target_id current_target;
};

namespace alia {

// build state of one scope (private to the builder)
struct scope_build_state
{
    // frame origin - While building, this is the geometry-space position of
    // the origin of the scope's frame. During resolution, it's reused to hold
    // the resolved position.
    alia_vec2f frame;
    // last item in the scope's list, or ALIA_SCOPE_ITEM_INDEX_NONE
    alia_scope_item_index last_item;
    // scope to return to when this scope is popped - This is the parent,
    // except for overlays, which are opened in one scope but belong to their
    // surface's scope.
    alia_scope_index return_scope;
};

// Reset `builder` and open the root surface. The caller opens the buffers
// first.
void
builder_begin(
    alia_display_list_builder& builder,
    alia_output_flags_t flags,
    alia_vec2f surface_size,
    alia_surface_kind root_kind,
    alia_surface_caps_t root_caps);

// Close any open scopes, compute the resolved placement of every scope (using
// `storage` to hold it), and return a view of the finished display list. The
// view points into the buffers of `builder` and into `storage`, so nothing
// else can be allocated from them after this. `revision` is stored in the
// view.
alia_display_list
builder_finish(
    alia_display_list_builder& builder,
    alia_growable_buffer& storage,
    uint64_t revision);

// The following functions add to `builder`. The builder only exists during
// output passes, so they're only called then. (The public geometry and element
// functions, which can be called during any pass, check for that.) Values in
// geometry space are in the coordinates of the geometry offset (see
// `alia_geometry_context`), and `geometry_offset` is the current geometry
// offset.

// Get the builder for the current pass of `ctx`, or NULL if it isn't an output
// pass.
alia_display_list_builder*
builder_of(alia_ui_context* ctx);

// Push a CLIP scope whose identity is `id`. `geometry_clip` is in geometry
// space.
void
builder_push_clip(
    alia_display_list_builder& builder,
    alia_draw_id id,
    alia_box geometry_clip);

// Push a TRANSLATE scope that shifts local coordinates by `delta`.
void
builder_push_translation(alia_display_list_builder& builder, alia_vec2f delta);

// Push a SCROLL scope. `viewport` is in the current local coordinates. Call
// this before the geometry offset is shifted into the content frame. `native`
// says whether the native layer scrolls the container (i.e., whether the
// current surface has `ALIA_SURFACE_CAP_NATIVE_SCROLL`). In that case,
// `native_scrollbars` gives the colors for the native layer's own scrollbars,
// or it's NULL to hide them (e.g., because the app draws its own). Otherwise,
// it's ignored.
void
builder_push_scroll(
    alia_display_list_builder& builder,
    alia_vec2f geometry_offset,
    alia_element_id id,
    alia_box viewport,
    alia_vec2f content_size,
    alia_vec2f offset,
    uint8_t scrollable_axes,
    bool native,
    alia_scrollbar_colors const* native_scrollbars);

// Push an OVERLAY scope for the current surface.
void
builder_push_overlay(
    alia_display_list_builder& builder, alia_vec2f geometry_offset);

// Push a TARGET scope for `target`, which has the given size in pixels. Call
// this after the geometry offset is reset for the target.
void
builder_push_target(
    alia_display_list_builder& builder,
    alia_vec2f geometry_offset,
    alia_draw_target_id target,
    alia_vec2f size);

// Push a SURFACE scope for a nested surface if `opens` is true. Otherwise,
// push a CLIP scope for `bounds` so that the content is added inline.
// `bounds` is in the current local coordinates, and `z` places the surface
// within its parent surface.
void
builder_push_surface(
    alia_display_list_builder& builder,
    alia_vec2f geometry_offset,
    alia_instance_id id,
    alia_box bounds,
    alia_z_index z,
    alia_surface_kind kind,
    alia_surface_caps_t caps,
    bool opens);

// Pop the current scope. (The root scope can't be popped.)
void
builder_pop(alia_display_list_builder& builder);

// Add an element. `box` is in the current local coordinates. The builder must
// be building elements.
void
builder_add_element(
    alia_display_list_builder& builder,
    alia_element_id id,
    alia_box box,
    alia_z_index z,
    alia_region_flags_t flags);

} // namespace alia
