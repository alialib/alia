#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/abi/ui/text.h>

#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>

using namespace alia::operators;

namespace alia {

struct layout_leaf_node
{
    alia_layout_node base;
    alia_layout_flags_t flags;
    float spacing;
    alia_layout_content_metrics content;
};

static float
leaf_effective_spacing(layout_leaf_node const& leaf)
{
    return (leaf.flags & ALIA_FLUSH) != 0 ? 0.f : leaf.spacing;
}

// Resolve leaf content size to absolute (x, y). When AXIS_RELATIVE_SIZE is
// set, content.size stores (length, breadth) relative to `main_axis`.
static alia_vec2f
leaf_absolute_size(
    layout_leaf_node const& leaf, alia_main_axis_index main_axis)
{
    if ((leaf.flags & ALIA_AXIS_RELATIVE_SIZE) == 0)
        return leaf.content.size;
    if (main_axis == ALIA_MAIN_AXIS_X)
        return leaf.content.size;
    return alia_vec2f_make(leaf.content.size.y, leaf.content.size.x);
}

alia_horizontal_requirements
leaf_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    (void) ctx;
    auto& leaf = *reinterpret_cast<layout_leaf_node*>(node);
    float const spacing = leaf_effective_spacing(leaf);
    alia_vec2f const size = leaf_absolute_size(leaf, main_axis);
    return alia_horizontal_requirements{
        .min_size = size.x + spacing * 2,
        .natural_size = size.x + spacing * 2,
        .growth_factor = alia_resolve_growth_factor(leaf.flags)};
}

alia_vertical_requirements
leaf_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    (void) ctx;
    (void) assigned_width;
    auto& leaf = *reinterpret_cast<layout_leaf_node*>(node);
    float const spacing = leaf_effective_spacing(leaf);
    alia_vec2f const size = leaf_absolute_size(leaf, main_axis);
    // The content's ascent and descent are extended by the spacing, so that
    // they're measured from the edges of the spaced box. (They only add up to
    // the box's height if the content's ascent and descent add up to its
    // height.)
    bool const has_baseline
        = leaf.content.ascent != 0.f || leaf.content.descent != 0.f;
    return alia_vertical_requirements{
        .min_size = size.y + spacing * 2,
        .natural_size = size.y + spacing * 2,
        .growth_factor = alia_resolve_growth_factor(leaf.flags),
        .ascent = leaf.content.ascent + spacing,
        .descent = leaf.content.descent + spacing,
        .baseline_role = alia_resolve_baseline_role(
            leaf.flags,
            main_axis,
            has_baseline ? ALIA_BASELINE_ROLE_AVAILABLE
                         : ALIA_BASELINE_ROLE_NONE)};
}

void
leaf_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& leaf = *reinterpret_cast<layout_leaf_node*>(node);
    float const spacing = leaf_effective_spacing(leaf);
    alia_vec2f const size = leaf_absolute_size(leaf, main_axis);
    alia_box* placement = arena_alloc<alia_box>(ctx->arena);
    auto const padded_placement = alia_resolve_leaf_box(
        alia_resolve_alignment_flags(leaf.flags, main_axis),
        box.size,
        baseline,
        size,
        leaf.content.ascent,
        {spacing, spacing});
    placement->min = box.min + padded_placement.min;
    placement->size = padded_placement.size;
}

alia_layout_node_vtable leaf_vtable
    = {leaf_measure_horizontal,
       leaf_measure_vertical,
       leaf_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

} // namespace alia

using namespace alia;

extern "C" {

void
alia_layout_leaf_emit(
    alia_ui_context* ctx,
    alia_layout_content_metrics content,
    alia_layout_flags_t flags)
{
    auto& emission = alia_ctx_layout(ctx)->emission;
    layout_leaf_node* new_node = arena_alloc<layout_leaf_node>(emission.arena);
    *emission.next_ptr = &new_node->base;
    emission.next_ptr = &new_node->base.next_sibling;
    *new_node = layout_leaf_node{
        .base = {.vtable = &leaf_vtable, .next_sibling = 0},
        .flags = flags,
        .spacing = alia_px(ctx, alia_spacing_active(ctx)),
        .content = alia_layout_content_metrics{
            .size
            = {alia_px(ctx, content.size.x), alia_px(ctx, content.size.y)},
            .ascent = alia_px(ctx, content.ascent),
            .descent = alia_px(ctx, content.descent)}};
}

void
alia_layout_control_leaf_emit(
    alia_ui_context* ctx, alia_vec2f size, alia_layout_flags_t flags)
{
    alia_resolved_font const* font = alia_ctx_style(ctx)->text.font;
    float const cap_height = font ? font->metrics.cap_height : 0.f;
    float const ascent = (size.y + cap_height) * 0.5f;
    alia_layout_leaf_emit(
        ctx,
        alia_layout_content_metrics{
            .size = size, .ascent = ascent, .descent = size.y - ascent},
        (flags & ALIA_DEFAULT_Y_ALIGNMENT_MASK) != 0
            ? flags
            : flags | ALIA_DEFAULT_BASELINE_Y);
}

bool
alia_layout_leaf(
    alia_ui_context* ctx,
    alia_layout_content_metrics content,
    alia_layout_flags_t flags,
    alia_box* box)
{
    ALIA_ASSERT(box);
    if (is_refresh_event(*ctx))
    {
        alia_layout_leaf_emit(ctx, content, flags);
        return false;
    }
    *box = alia_layout_consume_box(ctx);
    return true;
}

} // extern "C"
