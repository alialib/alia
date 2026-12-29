#ifndef ALIA_ABI_UI_DISPLAY_LIST_H
#define ALIA_ABI_UI_DISPLAY_LIST_H

#include <alia/abi/base/color.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/display/surface.h>
#include <alia/abi/ui/drawing/ids.h>
#include <alia/abi/ui/geometry/types.h>

ALIA_EXTERN_C_BEGIN

// A display list is the output of one UI pass. It consists of an array of
// scopes, an array of scope items, an array of draw command headers (with
// their payloads in a shared buffer), and an array of elements (interaction
// regions). Draw commands and elements refer to scopes, but neither refers to
// the other. Renderers read scopes, scope items and draw commands. Hit testing
// reads scopes, scope items and elements.
//
// Scopes form a tree, but they're stored flat, in the order that they were
// opened during the pass, so a scope always comes after its parent. Commands
// and elements are also stored flat, in the order that they were emitted.
// The tree is held together by scope items: each scope has an ordered list of
// items, and each item is either a child scope or a run of the scope's own
// commands and elements. A scope's content is therefore not necessarily
// contiguous in the arrays. (In particular, an overlay is a child of its
// surface's scope, even though its content was emitted in the middle of some
// other scope.)
//
// See `docs/design/display_lists.md` for the overall design.

typedef struct alia_ui_system alia_ui_system;

// index of a scope in a display list's scope array
typedef uint32_t alia_scope_index;

// index of a draw command header in the order that commands were issued
typedef uint32_t alia_command_index;

// index of an element in the order that elements were emitted
typedef uint32_t alia_element_index;

// index into a display list's clip array
typedef uint32_t alia_clip_index;

// index into a display list's scroll array
typedef uint32_t alia_scroll_index;

// index into a display list's surface array
typedef uint32_t alia_surface_index;

// index into a display list's item array
typedef uint32_t alia_scope_item_index;

// flags that select what an output pass produces (ALIA_OUTPUT_*)
typedef uint32_t alia_output_flags_t;

enum
{
    // Output elements.
    ALIA_OUTPUT_ELEMENTS = 1u << 0,
    // Output draw commands. This implies ALIA_OUTPUT_ELEMENTS.
    ALIA_OUTPUT_DRAW = 1u << 1,
};

#define ALIA_SCOPE_INDEX_NONE ((alia_scope_index) 0xffffffffu)
#define ALIA_SURFACE_INDEX_NONE ((alia_surface_index) 0xffffffffu)
#define ALIA_SCOPE_ITEM_INDEX_NONE ((alia_scope_item_index) 0xffffffffu)

// kind of a scope (ALIA_SCOPE_KIND_*)
typedef uint16_t alia_scope_kind;

enum
{
    // surface - This opens a new surface with its own coordinate frame. Scope
    // 0 is always the root surface.
    ALIA_SCOPE_KIND_SURFACE = 0,
    // offscreen draw target - This opens a new frame in the target's own
    // coordinate space. Only GPU surfaces contain targets.
    ALIA_SCOPE_KIND_TARGET,
    // clip region - This intersects the inherited clip with a box. See
    // `alia_display_clip`.
    ALIA_SCOPE_KIND_CLIP,
    // translation - This shifts the origin for descendants.
    ALIA_SCOPE_KIND_TRANSLATE,
    // scroll container - This opens a new, unscrolled content frame whose
    // origin is the top-left corner of the content. See `alia_display_scroll`.
    ALIA_SCOPE_KIND_SCROLL,
    // overlay - This re-enters the frame of the enclosing surface, escaping
    // all enclosing clips and scroll containers. Popups use this. An overlay
    // scope is a child of its surface's scope, no matter where it was opened.
    ALIA_SCOPE_KIND_OVERLAY,
};

// one node in a display list's scope array
//
// Every scope belongs to a frame. A frame is opened by a SURFACE, TARGET or
// SCROLL scope, and it extends to every descendant that doesn't open a frame
// of its own. (An OVERLAY scope rejoins the frame of its surface.) A scope's
// `origin` and `clip` are expressed in its frame.
//
// For SCROLL scopes, the frame is the unscrolled content frame, so the scope's
// own `origin` is always `(0, 0)` and its `clip` is the content box. The
// viewport is expressed in the parent frame (see `alia_display_scroll`).
//
// These frame-relative values are the same no matter who consumes the display
// list or whether scrolling is native. Consumers that need values in surface
// coordinates (with scroll offsets applied) can use the `resolved` array of
// the display list.
typedef struct alia_display_scope
{
    // draw target that commands under this scope paint into
    alia_draw_target_id target;
    alia_scope_kind kind;
    // parent scope, or ALIA_SCOPE_INDEX_NONE for the root surface
    alia_scope_index parent;
    // first item in this scope's ordered list of items, or
    // ALIA_SCOPE_ITEM_INDEX_NONE if it's empty
    alia_scope_item_index first_item;
    // index into the clip array (for CLIP scopes), the scroll array (for
    // SCROLL scopes) or the surface array (for SURFACE scopes), and 0
    // otherwise
    uint32_t detail;
    // surface that this scope belongs to - For SURFACE scopes, this is the
    // surface that the scope opens.
    alia_surface_index surface;
    // nearest clip-bearing scope, which may be this scope itself
    alia_scope_index clip_scope;
    // origin of this scope's local coordinates within its frame
    alia_vec2f origin;
    // effective clip within this scope's frame - This is intersected with the
    // clips of ancestors in the same frame, but not with clips outside the
    // frame, since those don't move with scrolled content.
    alia_box clip;
} alia_display_scope;

// item in a scope's ordered list of items - This is either a child scope or a
// run of commands and elements that belong directly to the scope. The order
// of the items is the order that they were emitted in, so it's the paint
// order (within a Z index).
typedef struct alia_display_scope_item
{
    // next item in the same scope, or ALIA_SCOPE_ITEM_INDEX_NONE
    alia_scope_item_index next;
    // child scope, or ALIA_SCOPE_INDEX_NONE if this is a run
    alia_scope_index child;
    // commands in the run
    alia_command_index first_command;
    uint32_t command_count;
    // elements in the run
    alia_element_index first_element;
    uint32_t element_count;
} alia_display_scope_item;

// clip details for a CLIP scope
typedef struct alia_display_clip
{
    // identity of the clip - This is drawn from the same space as draw IDs.
    alia_draw_id id;
    // the CLIP scope that these details belong to
    alia_scope_index scope;
} alia_display_clip;

// colors that the native layer should give the scrollbars of a native scroll
// container
typedef struct alia_scrollbar_colors
{
    alia_srgba8 thumb;
    alia_srgba8 track;
} alia_scrollbar_colors;

// scroll container details for a SCROLL scope
typedef struct alia_display_scroll
{
    // identity of the scroll container
    alia_element_id id;
    // viewport box in the parent scope's frame
    alia_box viewport;
    // size of the scrollable content box
    alia_vec2f content_size;
    // scroll offset at the time that the display list was built
    alia_vec2f offset;
    // the SCROLL scope that these details belong to
    alia_scope_index scope;
    // bit 0 = X scrollable, bit 1 = Y scrollable
    uint8_t scrollable_axes;
    // whether the native layer scrolls this container
    uint8_t native;
    // whether the native layer shows its own scrollbars for this container
    // (which is only possible for native containers) - If not, they're hidden.
    uint8_t native_scrollbars;
    // colors for the native layer's scrollbars (if it shows them)
    alia_scrollbar_colors scrollbar_colors;
} alia_display_scroll;

// surface details for a SURFACE scope
typedef struct alia_display_surface
{
    // stable identity of the surface (invalid for the root surface)
    alia_instance_id id;
    // bounds of the surface in the frame of its parent scope - For the root
    // surface, this is `(0, 0)` to the UI surface size.
    alia_box bounds;
    // bounds of the surface in root surface coordinates at the time that the
    // display list was built
    alia_box root_bounds;
    // visible part of `root_bounds` (i.e., clipped by everything above it)
    alia_box root_visible;
    // the SURFACE scope that these details belong to
    alia_scope_index scope;
    // capabilities of this surface
    alia_surface_caps_t caps;
    // Z index of the surface within its parent surface
    alia_z_index z;
    alia_surface_kind kind;
} alia_display_surface;

// flags for element participation in hit-test queries
typedef uint8_t alia_region_flags_t;

#define ALIA_REGION_FLAGS(X)                                                  \
    X(0x01, MOUSE, "accepts pointer hit-testing")                             \
    X(0x02, SCROLL_INPUT, "accepts scroll / wheel hit-testing")               \
    X(0x04, TOUCH_DRAG, "accepts touch-drag hit-testing")

#define ALIA_DEFINE_REGION_FLAG(code, name, description)                      \
    ALIA_REGION_##name = (code),
enum
{
    ALIA_REGION_FLAGS(ALIA_DEFINE_REGION_FLAG)
};
#undef ALIA_DEFINE_REGION_FLAG

// element (interaction region) in a display list
typedef struct alia_display_element
{
    alia_element_id element_id;
    // box in the local space of `scope`
    alia_box box;
    alia_scope_index scope;
    alia_z_index z;
    // hit-test queries that this element participates in
    alia_region_flags_t flags;
} alia_display_element;

// fixed-size header for one draw command
typedef struct alia_draw_command_header
{
    alia_draw_material_id material;
    alia_z_index z;
    alia_scope_index scope;
    alia_draw_id draw_id;
    uint32_t payload_offset;
    uint32_t payload_size;
} alia_draw_command_header;

// placement of a scope within its surface (or within its draw target, for
// scopes under a TARGET scope), with scroll offsets applied
typedef struct alia_resolved_scope
{
    // origin of the scope's local coordinates
    alia_vec2f origin;
    // effective clip, intersected with every enclosing clip
    alia_box clip;
} alia_resolved_scope;

// read-only view of one display list
//
// All arrays remain valid until the UI system builds the next display list
// of the same kind (see `alia_ui_latest_display_list`).
typedef struct alia_display_list
{
    // build counter - This is unique across all display lists built by a UI
    // system, so consumers can use it to detect a new display list.
    uint64_t revision;
    // flags that this display list was built with
    alia_output_flags_t flags;

    alia_display_scope const* scopes;
    alia_scope_index scope_count;
    // resolved placements, parallel to `scopes`
    alia_resolved_scope const* resolved;

    alia_display_scope_item const* scope_items;
    alia_scope_item_index scope_item_count;

    alia_display_clip const* clips;
    alia_clip_index clip_count;

    alia_display_scroll const* scrolls;
    alia_scroll_index scroll_count;

    alia_display_surface const* surfaces;
    alia_surface_index surface_count;

    alia_display_element const* elements;
    alia_element_index element_count;

    alia_draw_command_header const* headers;
    alia_command_index header_count;
    // base of the shared payload buffer
    uint8_t const* payloads;
    size_t payload_size;

    // instance ID ranges of the substrate blocks that were deactivated since
    // the previous display list of the same kind (i.e., with or without draw
    // commands) was built - The blocks were still inactive (or had been
    // destroyed) when this list was built, so content that was keyed by these
    // IDs is gone, and retained consumers can use this to discard it cheaply.
    // Note that content can also disappear without its block being
    // deactivated, and the log that this comes from is bounded, so this
    // doesn't necessarily cover everything that's gone. (See the deactivation
    // log in `alia/abi/kernel/substrate.h`.)
    alia_instance_id_range const* deactivated;
    uint32_t deactivated_count;
} alia_display_list;

// Build a display list by running an output pass. `flags` is a set of
// ALIA_OUTPUT_* flags.
void
alia_ui_build_display_list(alia_ui_system* ui, alia_output_flags_t flags);

// Get the most recently built display list that includes everything in
// `flags`. Return NULL if there isn't one.
//
// Display lists that include draw commands and display lists that only include
// elements are stored separately, so building one with only elements doesn't
// invalidate the display list that was last drawn.
alia_display_list const*
alia_ui_latest_display_list(
    alia_ui_system const* ui, alia_output_flags_t flags);

// Find the surface whose identity is `id`. Return ALIA_SURFACE_INDEX_NONE if
// there isn't one.
alia_surface_index
alia_display_list_find_surface(
    alia_display_list const* list, alia_instance_id id);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DISPLAY_LIST_H */
