#ifndef ALIA_PLATFORMS_DOM_DRIVER_H
#define ALIA_PLATFORMS_DOM_DRIVER_H

#include <alia/abi/base/color.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/base/object.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/types.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/text.h>

#include <stddef.h>
#include <stdint.h>

ALIA_EXTERN_C_BEGIN

// The DOM driver maintains a retained tree of DOM nodes that mirrors the
// native root surface of a display list. It's platform-neutral: it emits a
// stream of mutation ops, and a host (such as the web DOM host) applies them
// to a real DOM. Paint nodes, text nodes, hit regions, scroll containers and
// placeholders for embedded GPU surfaces all hang off the same mapping from
// scopes to DOM containers, which is why the DOM driver implements both the
// renderer for native surfaces and the DOM side of the platform interface.

typedef struct alia_dom_driver alia_dom_driver;

// unique driver-assigned DOM node handle - `0` represents the host's root
// mount container (e.g. `<div id="app">`).
typedef uint32_t alia_dom_node_id;

enum
{
    ALIA_DOM_ROOT_NODE_ID = 0,
};

// role of a DOM node created by the driver
typedef uint8_t alia_dom_node_kind_t;

enum
{
    // visual paint primitive (`pointer-events: none`)
    ALIA_DOM_NODE_PAINT = 1,
    // transparent hit-test box for an interactive Alia element
    ALIA_DOM_NODE_HIT_REGION = 2,
    // native scrollable viewport container (`overflow-x/y`)
    ALIA_DOM_NODE_SCROLL_VIEW = 3,
    // inner sizing spacer inside a scroll container (`0..content_size`)
    ALIA_DOM_NODE_SCROLL_CONTENT = 4,
    // clip container (`overflow: hidden`) for an `ALIA_SCOPE_KIND_CLIP` - The
    // host must not make this a stacking context (e.g., by giving it a
    // `transform`), since its contents are stacked among the nodes outside
    // it. It never gets a Z index.
    ALIA_DOM_NODE_CLIP = 5,
    // placeholder for an embedded GPU surface (e.g., a `<canvas>`)
    ALIA_DOM_NODE_SURFACE = 6,
    // run of text that Alia has laid out on a single line but that the host
    // renders (e.g., a `<span>` with `white-space: pre`) - The node's bounds
    // span the run's advance and the font's ascender and descender. It only
    // takes pointer input if it's selectable (see `alia_dom_text_style`).
    ALIA_DOM_NODE_TEXT = 7,
};

// opcode emitted into the driver's mutation buffer
typedef uint8_t alia_dom_op_kind_t;

enum
{
    // Create a node of `create.kind` with ID `node`.
    ALIA_DOM_OP_CREATE_NODE = 1,
    // Destroy `node` and detach it from the DOM.
    ALIA_DOM_OP_REMOVE_NODE = 2,
    // Place `node` under `parent` immediately before `before` (`0` = append).
    ALIA_DOM_OP_PLACE_NODE = 3,
    // Set `node`'s local CSS layout box (`left/top` via translate, `width`,
    // `height`).
    ALIA_DOM_OP_SET_BOUNDS = 4,
    // Set `node`'s CSS `z-index`.
    ALIA_DOM_OP_SET_Z_INDEX = 5,
    // Set or clear `node`'s clip rectangle (in `node`'s parent coordinate
    // space). When `has_clip` is false, clipping is removed.
    ALIA_DOM_OP_SET_CLIP = 6,
    // Set visual paint properties on an `ALIA_DOM_NODE_PAINT` node.
    ALIA_DOM_OP_SET_PAINT_STYLE = 7,
    // Configure an `ALIA_DOM_NODE_HIT_REGION` node's interactive flags.
    ALIA_DOM_OP_SET_HIT_REGION = 8,
    // Configure an `ALIA_DOM_NODE_SCROLL_VIEW` node's scrollable axes and
    // scrollbars.
    ALIA_DOM_OP_SET_SCROLL_CONFIG = 9,
    // Programmatically set `(scrollLeft, scrollTop)` on a scroll container.
    ALIA_DOM_OP_SET_SCROLL_OFFSET = 10,
    // Set the content of an `ALIA_DOM_NODE_TEXT` node. (See
    // `alia_dom_driver_op_text`.)
    ALIA_DOM_OP_SET_TEXT = 11,
    // Set the style of an `ALIA_DOM_NODE_TEXT` node.
    ALIA_DOM_OP_SET_TEXT_STYLE = 12,
};

// visual paint specification for an `ALIA_DOM_NODE_PAINT` node
typedef struct alia_dom_paint_style
{
    // `ALIA_PRIMITIVE_BOX`, `ALIA_PRIMITIVE_EQUILATERAL_TRIANGLE`, or
    // `ALIA_PRIMITIVE_SQUIRCLE`
    uint8_t shape;
    uint8_t gradient;
    alia_srgba8 fill_color;
    alia_srgba8 fill_end_color;
    alia_srgba8 border_color;
    alia_srgba8 border_end_color;
    float corner_radius;
    float border_width;
    float gradient_angle;
    float rotation_degrees;
} alia_dom_paint_style;

// style of an `ALIA_DOM_NODE_TEXT` node
typedef struct alia_dom_text_style
{
    // typeface of the text - The host resolves this to a font through the
    // text engine that it works with.
    alia_typeface_id typeface;
    // font size, in CSS pixels
    float font_size;
    alia_srgba8 color;
    // distance from the top of the node's bounds to the text's baseline
    float baseline;
    alia_text_direction direction;
    // whether the user can select the text - The host lets the browser
    // select it (and take pointer input over it) only if this is set.
    bool selectable;
} alia_dom_text_style;

// single mutation record in the driver's output stream
typedef struct alia_dom_op
{
    alia_dom_op_kind_t kind;
    alia_dom_node_id node;

    union
    {
        // ALIA_DOM_OP_CREATE_NODE
        struct
        {
            alia_dom_node_kind_t node_kind;
            // associated Alia element ID for `HIT_REGION` / `SCROLL_VIEW`, or
            // `ALIA_ELEMENT_ID_NONE`
            alia_element_id element_id;
            // associated surface identity for `SURFACE`, or
            // `ALIA_INSTANCE_ID_NONE`
            alia_instance_id surface_id;
        } create;

        // ALIA_DOM_OP_PLACE_NODE
        struct
        {
            alia_dom_node_id parent;
            alia_dom_node_id before;
        } place;

        // ALIA_DOM_OP_SET_BOUNDS
        alia_box bounds;

        // ALIA_DOM_OP_SET_Z_INDEX
        int32_t z_index;

        // ALIA_DOM_OP_SET_CLIP
        struct
        {
            bool has_clip;
            alia_box clip;
        } clip;

        // ALIA_DOM_OP_SET_PAINT_STYLE
        alia_dom_paint_style paint;

        // ALIA_DOM_OP_SET_HIT_REGION
        struct
        {
            alia_region_flags_t flags;
        } hit_region;

        // ALIA_DOM_OP_SET_SCROLL_CONFIG
        struct
        {
            // bit 0 = X scrollable, bit 1 = Y scrollable
            uint8_t scrollable_axes;
            // whether the browser shows its own scrollbars (or hides them)
            bool show_scrollbars;
            alia_vec2f content_size;
            // colors for the browser's scrollbars (if it shows them)
            alia_scrollbar_colors scrollbar_colors;
        } scroll_config;

        // ALIA_DOM_OP_SET_SCROLL_OFFSET
        alia_vec2f scroll_offset;

        // ALIA_DOM_OP_SET_TEXT - This refers to UTF-8 text in the driver's
        // text buffer. (See `alia_dom_driver_op_text`.)
        struct
        {
            uint32_t offset;
            uint32_t length;
        } text;

        // ALIA_DOM_OP_SET_TEXT_STYLE
        alia_dom_text_style text_style;
    };
} alia_dom_op;

alia_struct_spec
alia_dom_driver_object_spec(void);

alia_dom_driver*
alia_dom_driver_init(void* object_storage);

// Attach the driver to `ui`. This installs the driver as the renderer for
// native surfaces, and it installs `alia_dom_driver_native_ops` as the
// native ops. Hosts that provide more of the native layer (e.g., hit testing
// or cursors) can install an extended copy of those ops afterward.
void
alia_dom_driver_attach(alia_dom_driver* driver, alia_ui_system* ui);

// Get native ops that implement the DOM driver's part of the native layer: a
// native root surface with native scrolling and native hit testing, scroll
// offsets, scrollbar gutters, and synchronization of the DOM nodes. `hit_test`
// and `set_cursor` are left NULL for the host to fill in.
alia_native_ops
alia_dom_driver_native_ops(alia_dom_driver* driver);

void
alia_dom_driver_destroy(alia_dom_driver* driver);

// Bring the DOM nodes up to date with the native root surface of `list`. Do
// nothing if `list` was already applied. `list` must include draw commands,
// since the driver realizes elements and paint in the same DOM tree. (The
// driver's native ops ask for that through `sync_flags`.)
void
alia_dom_driver_update(alia_dom_driver* driver, alia_display_list const* list);

// Configure the reserved native scrollbar gutter (in CSS pixels) reported to
// layout along `axis` (0 = horizontal bar height, 1 = vertical bar width).
// This defaults to 0 (overlay scrollbars).
void
alia_dom_driver_set_scrollbar_gutter(
    alia_dom_driver* driver, unsigned axis, float thickness);

// Report a browser-driven scroll position change on `scroll_node` (e.g., from
// a passive DOM `scroll` listener). This updates the scroll offset that the
// driver reports to the UI system. Return true if `scroll_node` maps to an
// active scroll container.
bool
alia_dom_driver_notify_scroll(
    alia_dom_driver* driver,
    alia_dom_node_id scroll_node,
    alia_vec2f scroll_offset);

// Look up the element associated with a `HIT_REGION` or `SCROLL_VIEW` node.
// Return `ALIA_ELEMENT_ID_NONE` if there isn't one.
alia_element_id
alia_dom_driver_element_for_node(
    alia_dom_driver const* driver, alia_dom_node_id node);

// Look up the node currently materialized for `id` (either a `HIT_REGION` or a
// `SCROLL_VIEW`). Return `0` if there isn't one.
alia_dom_node_id
alia_dom_driver_node_for_element(
    alia_dom_driver const* driver, alia_element_id id);

// Look up the identity of the surface associated with a `SURFACE` node.
// Return `ALIA_INSTANCE_ID_NONE` if there isn't one.
alia_instance_id
alia_dom_driver_surface_for_node(
    alia_dom_driver const* driver, alia_dom_node_id node);

// Look up the `SURFACE` node for the surface whose identity is `id`. Return
// `0` if there isn't one.
alia_dom_node_id
alia_dom_driver_node_for_surface(
    alia_dom_driver const* driver, alia_instance_id id);

// Read the pending mutation ops emitted since the last `clear_ops`.
alia_dom_op const*
alia_dom_driver_ops(alia_dom_driver const* driver, size_t* out_count);

// Get the UTF-8 text that an `ALIA_DOM_OP_SET_TEXT` op refers to. `*length`
// receives its length in bytes. (The text isn't null-terminated.) The text
// remains valid until `alia_dom_driver_clear_ops`.
char const*
alia_dom_driver_op_text(
    alia_dom_driver const* driver, alia_dom_op const* op, size_t* length);

// Clear the pending mutation buffer (and the text that its ops refer to) after
// the host has applied it.
void
alia_dom_driver_clear_ops(alia_dom_driver* driver);

// Get the number of live retained DOM nodes after the most recent update
// (excluding the host root).
uint32_t
alia_dom_driver_last_node_count(alia_dom_driver const* driver);

// Get the number of mutation ops emitted during the most recent update.
uint32_t
alia_dom_driver_last_op_count(alia_dom_driver const* driver);

// Get the number of containers whose children couldn't be reconciled
// incrementally during the most recent update. (These containers fall back to
// a full reordering pass.)
uint32_t
alia_dom_driver_last_slow_path_count(alia_dom_driver const* driver);

ALIA_EXTERN_C_END

#endif /* ALIA_PLATFORMS_DOM_DRIVER_H */
