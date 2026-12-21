#ifndef ALIA_ABI_UI_OLD_STYLING_PAINT_H
#define ALIA_ABI_UI_OLD_STYLING_PAINT_H

#include <alia/abi/ui/input/elements.h>
#include <alia/abi/ui/old_styling/color_program.h>
#include <alia/abi/ui/old_styling/environment.h>

ALIA_EXTERN_C_BEGIN

// responsive color, resolved for each interaction state
typedef struct alia_resolved_responsive_color
{
    alia_srgba8 rest;
    alia_srgba8 hovered;
    alia_srgba8 active;
    alia_srgba8 disabled;
} alia_resolved_responsive_color;

// Return the color in `color` for the interaction `status`. This uses the same
// precedence as resolving the program (disabled, then active, then hovered).
static inline alia_srgba8
alia_resolved_responsive_color_pick(
    alia_resolved_responsive_color const* color,
    alia_interaction_status_t status)
{
    if (status & ALIA_INTERACTION_STATUS_DISABLED)
        return color->disabled;
    if (status & ALIA_INTERACTION_STATUS_ACTIVE)
        return color->active;
    if (status & ALIA_INTERACTION_STATUS_HOVERED)
        return color->hovered;
    return color->rest;
}

// Resolve the responsive color program `color` for every interaction state.
// The rest program is only evaluated once.
alia_resolved_responsive_color
alia_responsive_color_program_resolve_states(
    alia_palette const* palette,
    float const* vars,
    alia_color_program_step const* steps,
    alia_responsive_color_program const* color);

// colors of a resolved box paint for one interaction state - `border_width`
// is in physical px (see `alia_resolved_responsive_box_paint_pick`). `angle`
// stays in authoring degrees until the draw/packer boundary converts it.
typedef struct alia_resolved_box_paint
{
    alia_srgba8 fill;
    alia_srgba8 fill_end;
    alia_srgba8 border;
    alia_srgba8 border_end;
    bool gradient;
    float angle;
    float border_width;
} alia_resolved_box_paint;

// fill and border paint of a box, resolved for each interaction state
typedef struct alia_resolved_responsive_box_paint
{
    alia_resolved_responsive_color fill;
    alia_resolved_responsive_color fill_end;
    alia_resolved_responsive_color border;
    alia_resolved_responsive_color border_end;
    bool gradient;
    // shape-local degrees
    float angle;
    // outline width, logical px
    float border_width;
} alia_resolved_responsive_box_paint;

// Resolve the responsive box paint program `paint` for every interaction
// state.
alia_resolved_responsive_box_paint
alia_responsive_box_paint_program_resolve_states(
    alia_palette const* palette,
    float const* vars,
    alia_color_program_step const* steps,
    alia_responsive_box_paint_program const* paint);

// Return the box paint in `paint` for the interaction `status`. `px_scale`
// converts the logical border width to physical px.
static inline alia_resolved_box_paint
alia_resolved_responsive_box_paint_pick(
    alia_resolved_responsive_box_paint const* paint,
    alia_interaction_status_t status,
    float px_scale)
{
    alia_resolved_box_paint out;
    out.fill = alia_resolved_responsive_color_pick(&paint->fill, status);
    out.fill_end
        = alia_resolved_responsive_color_pick(&paint->fill_end, status);
    out.border = alia_resolved_responsive_color_pick(&paint->border, status);
    out.border_end
        = alia_resolved_responsive_color_pick(&paint->border_end, status);
    out.gradient = paint->gradient;
    out.angle = paint->angle;
    out.border_width = paint->border_width * px_scale;
    return out;
}

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_OLD_STYLING_PAINT_H
