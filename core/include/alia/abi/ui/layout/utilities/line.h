#ifndef ALIA_ABI_UI_LAYOUT_UTILITIES_LINE_H
#define ALIA_ABI_UI_LAYOUT_UTILITIES_LINE_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/layout/flags.h>
#include <alia/abi/ui/layout/protocol.h>

ALIA_EXTERN_C_BEGIN

static inline void
alia_layout_line_reset(alia_line_requirements* line)
{
    line->height = 0;
    line->natural_height = 0;
    line->ascent = 0;
    line->descent = 0;
    line->baseline_role = ALIA_BASELINE_ROLE_NONE;
}

// Fold a child's baseline into the requirements of its line.
static inline void
alia_layout_line_fold_in_baseline(
    alia_line_requirements* line,
    alia_baseline_role role,
    float ascent,
    float descent)
{
    if (role > line->baseline_role)
    {
        // This replaces the baseline of a child that isn't aligned by it.
        line->ascent = ascent;
        line->descent = descent;
        line->baseline_role = role;
    }
    else if (role == ALIA_BASELINE_ROLE_ALIGNED)
    {
        line->ascent = alia_max(line->ascent, ascent);
        line->descent = alia_max(line->descent, descent);
    }
}

static inline void
alia_layout_line_fold_in_child(
    alia_line_requirements* line, alia_vertical_requirements const* child)
{
    line->height = alia_max(line->height, child->min_size);
    line->natural_height = alia_max(line->natural_height, child->natural_size);
    alia_layout_line_fold_in_baseline(
        line, child->baseline_role, child->ascent, child->descent);
}

static inline float
alia_layout_line_final_height(alia_line_requirements const* line)
{
    // The children that are aligned by their baselines have to fit together.
    return line->baseline_role == ALIA_BASELINE_ROLE_ALIGNED
             ? alia_max(line->height, line->ascent + line->descent)
             : line->height;
}

static inline void
alia_layout_line_finalize_height(alia_line_requirements* line)
{
    line->height = alia_layout_line_final_height(line);
    line->natural_height = alia_max(line->natural_height, line->height);
}

static inline void
alia_layout_line_finalize_height_with_minimum(
    alia_line_requirements* line, float minimum_line_height)
{
    alia_layout_line_finalize_height(line);
    line->height = alia_max(line->height, minimum_line_height);
    line->natural_height = alia_max(line->natural_height, line->height);
}

typedef struct alia_layout_line_justification_spacing
{
    float before_items;
    float between_items;
} alia_layout_line_justification_spacing;

alia_layout_line_justification_spacing
alia_layout_justify_line(
    alia_layout_flags_t flags, float extra_space, int item_count);

// Returns the justify flags for an incomplete (or intentionally broken) line.
// Justification flags that were meant to insert space between fragments are
// replaced by JUSTIFY_START.
static inline alia_layout_flags_t
alia_layout_justify_flags_for_incomplete_line(alia_layout_flags_t flags)
{
    alia_layout_flags_t justify = flags & ALIA_JUSTIFY_MASK;
    return justify > ALIA_JUSTIFY_CENTER ? ALIA_JUSTIFY_START : justify;
}

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_LAYOUT_UTILITIES_LINE_H
