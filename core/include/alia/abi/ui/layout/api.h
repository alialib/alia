#ifndef ALIA_ABI_UI_LAYOUT_API_H
#define ALIA_ABI_UI_LAYOUT_API_H

#include <alia/abi/base/geometry.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/layout/flags.h>
#include <alia/abi/ui/layout/metrics.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_ui_context alia_ui_context;

// COMPOSITION CONTAINERS

// simple

// Begin a column, which stacks its children vertically, `gap` apart.
//
// Columns are components, so like anything else that uses the substrate, each
// call must happen at the same place in its block on every pass. That rules
// out plain C control flow that changes from pass to pass (use Alia's control
// flow instead), and development builds check it.
void
alia_layout_column_begin(
    alia_ui_context* ctx, alia_layout_flags_t flags, float gap);
void
alia_layout_column_end(alia_ui_context* ctx);

// Begin a row, which places its children side by side, `gap` apart, and
// aligns the baselines of those that are baseline-aligned.
//
// Rows are components, so like anything else that uses the substrate, each
// call must happen at the same place in its block on every pass. That rules
// out plain C control flow that changes from pass to pass (use Alia's control
// flow instead), and development builds check it.
void
alia_layout_row_begin(alia_ui_context* ctx, alia_layout_flags_t flags, float gap);
void
alia_layout_row_end(alia_ui_context* ctx);

void
alia_layout_zstack_begin(alia_ui_context* ctx, alia_layout_flags_t flags);
void
alia_layout_zstack_end(alia_ui_context* ctx);

// Begin a flow, which lays out its children one after another and breaks them
// into lines, like text. `padding` is space around all of those lines.
//
// If the flow is nested in another flow, its children join the lines of the
// outer flow instead, so both can have content on the same line. All four
// sides of `padding` then apply to each line that the nested flow's content is
// on.
void
alia_layout_flow_begin(
    alia_ui_context* ctx,
    alia_layout_flags_t flags,
    alia_edge_offsets padding,
    float gap,
    float line_gap,
    float minimum_line_height);
void
alia_layout_flow_end(alia_ui_context* ctx);

void
alia_layout_block_flow_begin(
    alia_ui_context* ctx,
    alia_layout_flags_t flags,
    float gap,
    float line_gap,
    float minimum_line_height);
void
alia_layout_block_flow_end(alia_ui_context* ctx);

// grid

typedef struct alia_layout_grid_scope* alia_layout_grid_handle;

alia_layout_grid_handle
alia_layout_grid_begin(alia_ui_context* ctx, alia_layout_flags_t flags);
void
alia_layout_grid_end(alia_ui_context* ctx);

void
alia_layout_grid_row_begin(
    alia_ui_context* ctx,
    alia_layout_grid_handle grid,
    alia_layout_flags_t flags);
void
alia_layout_grid_row_end(alia_ui_context* ctx);

// WRAPPERS

// Begin an inset, which is a box with its child inside of it. `offsets` are
// the distances from the edges of the box to the child. (They can be
// negative.)
//
// `flags` places the box (and `ALIA_GROW` makes it grow). Where `flags`
// doesn't say otherwise, the box fills the region that its parent assigns to
// it and passes on its child's growth factor and baseline.
//
// This is the building block for padding. To draw behind some content, put it
// in an inset and ask for the box (with `ALIA_REPORT_BOX`). That always gives
// one box, even in a flow, since an inset never breaks across lines. (For
// padding around content that does, use a nested flow. For space outside of a
// component's box, use a margin.)
void
alia_layout_inset_begin(
    alia_ui_context* ctx, alia_edge_offsets offsets, alia_layout_flags_t flags);
void
alia_layout_inset_end(alia_ui_context* ctx);

// Begin a margin, which adds space around its child. `offsets` are the amounts
// to add on each side. (They can be negative.)
//
// Unlike an inset, a margin isn't a box, and it doesn't otherwise change how
// its child behaves. If the child breaks across lines in a flow (like text),
// it still does, and all four sides apply to each line that it's on.
void
alia_layout_margin_begin(alia_ui_context* ctx, alia_edge_offsets offsets);
void
alia_layout_margin_end(alia_ui_context* ctx);

void
alia_layout_alignment_override_begin(
    alia_ui_context* ctx, alia_layout_flags_t flags);
void
alia_layout_alignment_override_end(alia_ui_context* ctx);

void
alia_layout_growth_override_begin(alia_ui_context* ctx, float growth);
void
alia_layout_growth_override_end(alia_ui_context* ctx);

void
alia_layout_min_size_begin(alia_ui_context* ctx, alia_vec2f min_size);
void
alia_layout_min_size_end(alia_ui_context* ctx);

// Like `alia_layout_min_size`, but `min_lb` is (length, breadth) relative to
// the parent's main/cross axes.
void
alia_layout_min_axis_size_begin(alia_ui_context* ctx, alia_vec2f min_lb);
void
alia_layout_min_axis_size_end(alia_ui_context* ctx);

// Begin a box reader. This is a wrapper that reports the box that it's
// assigned (which is also its child's box) back to the component code, for
// consumption with `alia_layout_consume_box` right after this call (outside
// refresh passes). Otherwise, it doesn't change layout: its child is measured
// and placed just as it would be without it. The exception is in a flow, where
// a box reader is a single fragment, so its content can't break across lines.
// That way, it always reports exactly one box. (Other nodes that report their
// boxes report an array of boxes in a flow.)
//
// Note that the box is the one that the parent assigns, which the child may
// not fill (e.g., if it's aligned within it).
void
alia_layout_box_reader_begin(alia_ui_context* ctx);
void
alia_layout_box_reader_end(alia_ui_context* ctx);

// A clamped layout caps the size assigned to its child. (A `max_size`
// component `<= 0` means no cap on that axis.) It aligns the child within the
// original box according to `flags`.
void
alia_layout_clamped_begin(
    alia_ui_context* ctx, alia_vec2f max_size, alia_layout_flags_t flags);
void
alia_layout_clamped_end(alia_ui_context* ctx);

// LEAVES

// Emit a leaf node.
// This must be called on refresh passes (and ONLY on refresh passes).
void
alia_layout_leaf_emit(
    alia_ui_context* ctx,
    alia_layout_content_metrics content,
    alia_layout_flags_t flags);

// Emit a leaf node on refresh passes, or consume its box on other passes. On
// refresh passes, return false. On other passes, store the leaf's box in `box`
// and return true. This is the whole layout protocol for a leaf, so custom
// components can call it on every pass.
bool
alia_layout_leaf(
    alia_ui_context* ctx,
    alia_layout_content_metrics content,
    alia_layout_flags_t flags,
    alia_box* box);

// Emit a zero-height flow spring that absorbs extra horizontal space during
// line justification. This must be called on refresh passes (and ONLY on
// refresh passes).
void
alia_layout_flow_spring_emit(alia_ui_context* ctx, float min_width);

// BOX CONSUMPTION

// Consume the placement box for a node.
// This must be called on NON-refresh passes (and never on refresh passes).
alia_box
alia_layout_consume_box(alia_ui_context* ctx);

typedef struct alia_layout_box_array
{
    uint32_t count;
    alia_box* boxes;
} alia_layout_box_array;

// Consume the boxes that a flow reports if it's given `ALIA_REPORT_BOX`. A
// flow normally has a single box, but one that's nested in another flow has a
// box for each line that its content is on.
alia_layout_box_array
alia_layout_consume_box_array(alia_ui_context* ctx);

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_LAYOUT_API_H
