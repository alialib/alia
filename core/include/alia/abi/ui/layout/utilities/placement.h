#ifndef ALIA_ABI_UI_LAYOUT_UTILITIES_PLACEMENT_H
#define ALIA_ABI_UI_LAYOUT_UTILITIES_PLACEMENT_H

#include <alia/abi/base/geometry/types.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/layout/flags.h>
#include <alia/abi/ui/layout/protocol.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_layout_axis_placement
{
    float offset;
    float size;
} alia_layout_axis_placement;

// FITTING

// amount (in physical pixels) that content can exceed its space by and still
// count as fitting - Sizes are added up on the way up the tree and taken apart
// again on the way down, and rounding can make the result slightly smaller
// than it was. Without a tolerance, text that's given exactly its natural
// width could wrap.
#define ALIA_LAYOUT_FIT_TOLERANCE (1.f / 64.f)

// Get the size that a node takes in `available_space` if it doesn't fill it.
// That's its natural size if there's room, and it's never less than its
// minimum.
static inline float
alia_layout_fit_size(float min_size, float natural_size, float available_space)
{
    return alia_max(min_size, alia_min(natural_size, available_space));
}

// CONTAINER PLACEMENT - If no alignment flags are set, the node will be
// stretched to fill its assigned region.

alia_layout_axis_placement
alia_resolve_container_x(
    alia_layout_flags_t flags, float assigned_size, float required_size);

alia_layout_axis_placement
alia_resolve_container_y(
    alia_layout_flags_t flags,
    float assigned_size,
    float baseline,
    float required_size,
    float ascent);

alia_box
alia_resolve_container_box(
    alia_layout_flags_t flags,
    alia_vec2f assigned_size,
    float baseline,
    alia_vec2f required_size,
    float ascent);

// LEAF PLACEMENT - Takes into account spacing. If no alignment flags are set,
// the node will be aligned to the start of its assigned region.

alia_layout_axis_placement
alia_resolve_leaf_x(
    alia_layout_flags_t flags,
    float assigned_size,
    float required_size,
    float spacing);

alia_layout_axis_placement
alia_resolve_leaf_y(
    alia_layout_flags_t flags,
    float assigned_size,
    float baseline,
    float required_size,
    float ascent,
    float spacing);

alia_box
alia_resolve_leaf_box(
    alia_layout_flags_t flags,
    alia_vec2f assigned_size,
    float baseline,
    alia_vec2f required_size,
    float ascent,
    alia_vec2f spacing);

float
alia_resolve_baseline(
    alia_layout_flags_t flags,
    float assigned_height,
    float ascent,
    float descent);

static inline float
alia_resolve_growth_factor(alia_layout_flags_t flags)
{
    return (flags & ALIA_GROW) ? 1.0f : 0.0f;
}

// Return `mask` if any bit of `flags & mask` is set and 0 otherwise.
static inline alia_layout_flags_t
alia_alignment_group_mask(alia_layout_flags_t flags, alia_layout_flags_t mask)
{
    return mask & (0u - (alia_layout_flags_t) ((flags & mask) != 0));
}

// Resolve caller and default alignment (including CROSS) into absolute X/Y
// for the given parent main axis. Overall priority order is: caller absolute,
// then caller CROSS, then default absolute, and finally default CROSS.
// Non-alignment flags are preserved.
static inline alia_layout_flags_t
alia_resolve_alignment_flags(
    alia_layout_flags_t flags, alia_main_axis_index main_axis)
{
    alia_layout_flags_t const xy_mask
        = ALIA_X_ALIGNMENT_MASK | ALIA_Y_ALIGNMENT_MASK;
    // Calculate the absolute mask corresponding to the cross axis.
    alia_layout_flags_t const cross_abs_mask
        = ALIA_X_ALIGNMENT_MASK << (6u - (unsigned) main_axis);

    alia_layout_flags_t const user = flags & ALIA_ALIGNMENT_MASK;
    alia_layout_flags_t const defs
        = (flags >> ALIA_DEFAULT_ALIGNMENT_BIT_OFFSET) & ALIA_ALIGNMENT_MASK;

    // Resolve absolute vs cross within the user flags.
    alia_layout_flags_t const user_xy = user & xy_mask;
    alia_layout_flags_t const user_level
        // Cross axis flags only apply when the corresponding absolute flag is
        // empty.
        = user_xy
        | ((((user & ALIA_CROSS_ALIGNMENT_MASK) >> main_axis) & cross_abs_mask)
           & ~alia_alignment_group_mask(user_xy, cross_abs_mask));

    // Do the same for the default flags.
    alia_layout_flags_t const def_xy = defs & xy_mask;
    alia_layout_flags_t const def_level
        = def_xy
        | ((((defs & ALIA_CROSS_ALIGNMENT_MASK) >> main_axis) & cross_abs_mask)
           & ~alia_alignment_group_mask(def_xy, cross_abs_mask));

    // Now resolve the user-level flags against the default-level flags.
    alia_layout_flags_t const valid_user_level_mask
        = alia_alignment_group_mask(user_level, ALIA_X_ALIGNMENT_MASK)
        | alia_alignment_group_mask(user_level, ALIA_Y_ALIGNMENT_MASK);
    return (flags & ~(ALIA_ALIGNMENT_MASK | ALIA_DEFAULT_ALIGNMENT_MASK))
         | user_level | (def_level & ~valid_user_level_mask);
}

// Returns true when a node participates in baseline alignment with its parent
// along the axis measured by measure_vertical.
static inline bool
alia_participates_in_parent_baseline_alignment(
    alia_layout_flags_t flags, alia_main_axis_index main_axis)
{
    return (alia_resolve_alignment_flags(flags, main_axis)
            & ALIA_Y_ALIGNMENT_MASK)
        == ALIA_BASELINE_Y;
}

// Get the minimum height that a node with this baseline role should report.
// (See `alia_vertical_requirements`.)
static inline float
alia_resolve_min_height(
    alia_baseline_role role, float min_height, float natural_height)
{
    return role == ALIA_BASELINE_ROLE_ALIGNED ? natural_height : min_height;
}

// Get the baseline role that a node with `flags` should report to its parent.
// `content_role` only has to say whether the node's content has a baseline
// (i.e., that it isn't `ALIA_BASELINE_ROLE_NONE`).
static inline alia_baseline_role
alia_resolve_baseline_role(
    alia_layout_flags_t flags,
    alia_main_axis_index main_axis,
    alia_baseline_role content_role)
{
    if (alia_participates_in_parent_baseline_alignment(flags, main_axis))
        return ALIA_BASELINE_ROLE_ALIGNED;
    return content_role != ALIA_BASELINE_ROLE_NONE
             ? ALIA_BASELINE_ROLE_AVAILABLE
             : ALIA_BASELINE_ROLE_NONE;
}

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_LAYOUT_UTILITIES_PLACEMENT_H
