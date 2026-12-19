#ifndef ALIA_ABI_UI_LAYOUT_UTILITIES_SHARING_H
#define ALIA_ABI_UI_LAYOUT_UTILITIES_SHARING_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/layout/protocol.h>

// Utilities for sharing the space along an axis between the children that are
// laid out along it (e.g., the width of a row).
//
// A child that grows starts from its minimum size, since its size is meant to
// come from the space rather than from its content. Any other child starts
// from its natural size. If there's space left over, the children that grow
// divide it by their growth factors. If there isn't enough, the others all
// give up the same fraction of what they have above their minimums, so they
// all reach those at the same time. No child ever gets less than its minimum.
//
// A container adds up its children with `alia_layout_sharing_totals_add`, gets
// the terms for the space that it ends up with from `alia_layout_share_space`,
// and then gets the size of each child from `alia_layout_shared_size`. The
// last two steps are repeated when the container is placed, since the space
// can be different by then.

ALIA_EXTERN_C_BEGIN

// totals over the children that share some space
typedef struct alia_layout_sharing_totals
{
    float min_size;
    float natural_size;
    // the sizes that the children start from
    float starting_size;
    float growth_factor;
} alia_layout_sharing_totals;

// terms on which children share some space
typedef struct alia_layout_sharing_terms
{
    // extra space per unit of growth factor
    float growth_unit;
    // fraction that children give up of the difference between their natural
    // and minimum sizes (from 0 to 1)
    float shrinkage;
} alia_layout_sharing_terms;

// Get the size that a child with these requirements starts from.
static inline float
alia_layout_starting_size(
    float min_size, float natural_size, float growth_factor)
{
    return growth_factor > 0.f ? min_size : natural_size;
}

// Add a child with these requirements to `totals`.
static inline void
alia_layout_sharing_totals_add(
    alia_layout_sharing_totals* totals,
    float min_size,
    float natural_size,
    float growth_factor)
{
    totals->min_size += min_size;
    totals->natural_size += natural_size;
    totals->starting_size
        += alia_layout_starting_size(min_size, natural_size, growth_factor);
    totals->growth_factor += growth_factor;
}

// Add space that isn't shared (e.g., the gaps between children).
static inline void
alia_layout_sharing_totals_add_fixed(
    alia_layout_sharing_totals* totals, float size)
{
    totals->min_size += size;
    totals->natural_size += size;
    totals->starting_size += size;
}

// Get the terms on which children with these `totals` share
// `available_space`.
static inline alia_layout_sharing_terms
alia_layout_share_space(
    alia_layout_sharing_totals const* totals, float available_space)
{
    alia_layout_sharing_terms terms = {0.f, 0.f};
    float const extra_space = available_space - totals->starting_size;
    if (extra_space > 0.f)
    {
        if (totals->growth_factor > 0.f)
            terms.growth_unit = extra_space / totals->growth_factor;
    }
    else
    {
        float const flexibility = totals->starting_size - totals->min_size;
        if (flexibility > 0.f)
            terms.shrinkage = alia_min(1.f, -extra_space / flexibility);
    }
    return terms;
}

// Get the size of a child with these requirements. (They have to be the same
// ones that were added to the totals.)
static inline float
alia_layout_shared_size(
    alia_layout_sharing_terms terms,
    float min_size,
    float natural_size,
    float growth_factor)
{
    if (growth_factor > 0.f)
        return min_size + growth_factor * terms.growth_unit;
    // Rounding can put this just below the minimum.
    return alia_max(
        min_size, natural_size - (natural_size - min_size) * terms.shrinkage);
}

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_LAYOUT_UTILITIES_SHARING_H
