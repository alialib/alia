#ifndef ALIA_ABI_UI_LIBRARY_H
#define ALIA_ABI_UI_LIBRARY_H

#include <alia/abi/kernel/animation.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/kernel/signals.h>
#include <alia/abi/kernel/timing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/input/elements.h>
#include <alia/abi/ui/layout/flags.h>
#include <alia/abi/ui/styling/color_program.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/styling/paint.h>
#include <alia/abi/ui/styling/style_catalog.h>

#include <stdint.h>

ALIA_EXTERN_C_BEGIN

// toggle switch style (catalog slot ALIA_STYLE_TOGGLE_SWITCH)
typedef struct alia_toggle_switch_style
{
    // step array for this style's color programs
    alia_color_program_step const* steps;

    alia_responsive_color_program off_track;
    alia_responsive_color_program on_track;
    alia_responsive_color_program off_dot;
    alia_responsive_color_program on_dot;
    // hover ring - Resolve with `alia_color_program_resolve`. Recipes usually
    // end in `OVERLAY / SET A`.
    alia_color_program_ref highlight;

    // geometry (logical px unless noted)
    float layout_width;
    float layout_height;
    float track_width;
    float track_height;

    // corner radius as a fraction of track_height - For example, 0.5 yields a
    // pill shape.
    float track_corner_radius_fraction;

    // dot center X from left edge of switch content, logical px
    float dot_center_x_off;
    float dot_center_x_on;

    float dot_radius_off;
    float dot_radius_on;

    float highlight_radius;
    float flare_radius;
} alia_toggle_switch_style;

// Fill `out` with the toggle switch style for `seeds`.
// Seeds can be `NULL` to use the default seeds.
// Programs are emitted into `emitter`.
// `out->steps` is set to the emitter region origin.
void
alia_toggle_switch_style_generate(
    alia_toggle_switch_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// toggle switch style, resolved for a palette scope (see
// `alia_toggle_switch_style`)
typedef struct alia_toggle_switch_resolved_style
{
    alia_resolved_responsive_color off_track;
    alia_resolved_responsive_color on_track;
    alia_resolved_responsive_color off_dot;
    alia_resolved_responsive_color on_dot;
    // hover ring color
    alia_srgba8 highlight;
    // alpha of the drop shadow under the dot
    uint8_t shadow_alpha;

    // geometry, logical px (as in the style)
    float layout_width;
    float layout_height;
    float track_width;
    float track_height;
    float track_corner_radius_fraction;
    float dot_center_x_off;
    float dot_center_x_on;
    float dot_radius_off;
    float dot_radius_on;
    float highlight_radius;
    float flare_radius;
} alia_toggle_switch_resolved_style;
// Fill `out` by resolving `style` against `palette` and `vars`.
void
alia_toggle_switch_style_resolve(
    alia_toggle_switch_resolved_style* out,
    alia_toggle_switch_style const* style,
    alia_palette const* palette,
    float const* vars);

// Return the default toggle switch style.
static inline alia_toggle_switch_style const*
alia_toggle_switch_style_default(alia_ui_system const* ui)
{
    return (alia_toggle_switch_style const*) alia_style_default(
        ui, ALIA_STYLE_TOGGLE_SWITCH);
}

// Return the active toggle switch style.
static inline alia_toggle_switch_style const*
alia_toggle_switch_style_active(alia_ui_context* ctx)
{
    return (alia_toggle_switch_style const*) alia_style_active(
        ctx, ALIA_STYLE_TOGGLE_SWITCH);
}

// Return the active toggle switch style, resolved for the active palette scope.
static inline alia_toggle_switch_resolved_style const*
alia_toggle_switch_style_resolved_active(alia_ui_context* ctx)
{
    return (alia_toggle_switch_resolved_style const*)
        alia_style_resolved_active(ctx, ALIA_STYLE_TOGGLE_SWITCH);
}

// Emit a toggle switch bound to `value`, styled according to `style`. If
// `style` is NULL, the active toggle switch style is used.
alia_element_id
alia_toggle_switch(
    alia_ui_context* ctx,
    alia_bool_signal* value,
    alia_layout_flags_t layout_flags,
    alia_toggle_switch_resolved_style const* style);

// slider style (catalog slot ALIA_STYLE_SLIDER)
typedef struct alia_slider_style
{
    // step array for this style's color programs
    alia_color_program_step const* steps;

    // track behind the value
    alia_responsive_color_program track_color;
    // track from the minimum through the thumb
    alia_responsive_color_program track_fill;
    alia_responsive_color_program thumb_color;
    // hover ring - Resolve with `alia_color_program_resolve`. Recipes usually
    // end in `OVERLAY / SET A`.
    alia_color_program_ref highlight;

    // minimum leaf size, logical px - FILL stretches the track past
    // `layout_width`.
    float layout_width;
    float layout_height;

    // track thickness (cross-axis) and thumb radius, logical px
    float track_thickness;
    float thumb_radius;
    // extra ring radius when hovered/active, logical px
    float highlight_radius;
} alia_slider_style;

// Fill `out` with the slider style for `seeds`.
// Seeds can be `NULL` to use the default seeds.
// Programs are emitted into `emitter`.
// `out->steps` is set to the emitter region origin.
void
alia_slider_style_generate(
    alia_slider_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// slider style, resolved for a palette scope (see `alia_slider_style`)
typedef struct alia_slider_resolved_style
{
    alia_resolved_responsive_color track_color;
    alia_resolved_responsive_color track_fill;
    alia_resolved_responsive_color thumb_color;
    // hover ring color
    alia_srgba8 highlight;
    // alpha of the drop shadow under the thumb
    uint8_t shadow_alpha;

    // geometry, logical px (as in the style)
    float layout_width;
    float layout_height;
    float track_thickness;
    float thumb_radius;
    float highlight_radius;
} alia_slider_resolved_style;
// Fill `out` by resolving `style` against `palette` and `vars`.
void
alia_slider_style_resolve(
    alia_slider_resolved_style* out,
    alia_slider_style const* style,
    alia_palette const* palette,
    float const* vars);

// Return the default slider style.
static inline alia_slider_style const*
alia_slider_style_default(alia_ui_system const* ui)
{
    return (alia_slider_style const*) alia_style_default(ui, ALIA_STYLE_SLIDER);
}

// Return the active slider style.
static inline alia_slider_style const*
alia_slider_style_active(alia_ui_context* ctx)
{
    return (alia_slider_style const*) alia_style_active(ctx, ALIA_STYLE_SLIDER);
}

// Return the active slider style, resolved for the active palette scope.
static inline alia_slider_resolved_style const*
alia_slider_style_resolved_active(alia_ui_context* ctx)
{
    return (alia_slider_resolved_style const*) alia_style_resolved_active(
        ctx, ALIA_STYLE_SLIDER);
}

// radio button style (catalog slot ALIA_STYLE_RADIO_BUTTON)
typedef struct alia_radio_button_style
{
    // step array for this style's color programs
    alia_color_program_step const* steps;

    alia_responsive_color_program outline;
    alia_responsive_color_program dot;
    // hover ring - Resolve with `alia_color_program_resolve`. Recipes usually
    // end in `OVERLAY / SET A`.
    alia_color_program_ref highlight;

    // size of the radio button, logical px
    float layout_width;
    float layout_height;

    // outer ring radius and inner dot radius, logical px
    float ring_radius;
    float dot_radius;

    // highlight radius when hovered/active, logical px
    float highlight_radius;

    // outer ring outline width, logical px
    float border_width;

    // click flare radius, logical px
    float flare_radius;
} alia_radio_button_style;

// Fill `out` with the radio button style for `seeds`.
// Seeds can be `NULL` to use the default seeds.
// Programs are emitted into `emitter`.
// `out->steps` is set to the emitter region origin.
void
alia_radio_button_style_generate(
    alia_radio_button_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// radio button style, resolved for a palette scope (see
// `alia_radio_button_style`)
typedef struct alia_radio_button_resolved_style
{
    alia_resolved_responsive_color outline;
    alia_resolved_responsive_color dot;
    // hover ring color
    alia_srgba8 highlight;

    // geometry, logical px (as in the style)
    float layout_width;
    float layout_height;
    float ring_radius;
    float dot_radius;
    float highlight_radius;
    float border_width;
    float flare_radius;
} alia_radio_button_resolved_style;
// Fill `out` by resolving `style` against `palette` and `vars`.
void
alia_radio_button_style_resolve(
    alia_radio_button_resolved_style* out,
    alia_radio_button_style const* style,
    alia_palette const* palette,
    float const* vars);

// Return the default radio button style.
static inline alia_radio_button_style const*
alia_radio_button_style_default(alia_ui_system const* ui)
{
    return (alia_radio_button_style const*) alia_style_default(
        ui, ALIA_STYLE_RADIO_BUTTON);
}

// Return the active radio button style.
static inline alia_radio_button_style const*
alia_radio_button_style_active(alia_ui_context* ctx)
{
    return (alia_radio_button_style const*) alia_style_active(
        ctx, ALIA_STYLE_RADIO_BUTTON);
}

// Return the active radio button style, resolved for the active palette scope.
static inline alia_radio_button_resolved_style const*
alia_radio_button_style_resolved_active(alia_ui_context* ctx)
{
    return (alia_radio_button_resolved_style const*) alia_style_resolved_active(
        ctx, ALIA_STYLE_RADIO_BUTTON);
}

// checkbox colors for one checkedness
typedef struct alia_checkbox_state_style
{
    alia_responsive_color_program outline;
    alia_responsive_color_program fill;
} alia_checkbox_state_style;

// checkbox style (catalog slot ALIA_STYLE_CHECKBOX)
typedef struct alia_checkbox_style
{
    // step array for this style's color programs
    alia_color_program_step const* steps;

    alia_checkbox_state_style unchecked;
    alia_checkbox_state_style checked;

    alia_responsive_color_program checkmark;

    // hover ring highlight color program
    alia_color_program_ref highlight;

    // size of the checkbox leaf, logical px
    float layout_width;
    float layout_height;

    // square box size and corner radius, logical px
    float box_size;
    float box_corner_radius;

    // border width for the checkbox square, logical px
    float border_width;

    // size of the square that the checkmark icon fills, logical px - The
    // glyph is the standard icon `ALIA_STANDARD_ICON_CHECK` for the current
    // kind of surface.
    float checkmark_size;

    // hover/active highlight and click flare radius, logical px
    float highlight_radius;
    float flare_radius;
} alia_checkbox_style;

// Fill `out` with the checkbox style for `seeds`.
// Seeds can be `NULL` to use the default seeds.
// Programs are emitted into `emitter`.
// `out->steps` is set to the emitter region origin.
void
alia_checkbox_style_generate(
    alia_checkbox_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// checkbox colors for one checkedness, resolved
typedef struct alia_checkbox_resolved_state_style
{
    alia_resolved_responsive_color outline;
    alia_resolved_responsive_color fill;
} alia_checkbox_resolved_state_style;

// checkbox style, resolved for a palette scope (see `alia_checkbox_style`)
typedef struct alia_checkbox_resolved_style
{
    alia_checkbox_resolved_state_style unchecked;
    alia_checkbox_resolved_state_style checked;
    alia_resolved_responsive_color checkmark;
    // hover ring color
    alia_srgba8 highlight;

    // geometry, logical px (as in the style)
    float layout_width;
    float layout_height;
    float box_size;
    float box_corner_radius;
    float border_width;
    float checkmark_size;
    float highlight_radius;
    float flare_radius;
} alia_checkbox_resolved_style;
// Fill `out` by resolving `style` against `palette` and `vars`.
void
alia_checkbox_style_resolve(
    alia_checkbox_resolved_style* out,
    alia_checkbox_style const* style,
    alia_palette const* palette,
    float const* vars);

// Return the default checkbox style.
static inline alia_checkbox_style const*
alia_checkbox_style_default(alia_ui_system const* ui)
{
    return (alia_checkbox_style const*) alia_style_default(
        ui, ALIA_STYLE_CHECKBOX);
}

// Return the active checkbox style.
static inline alia_checkbox_style const*
alia_checkbox_style_active(alia_ui_context* ctx)
{
    return (alia_checkbox_style const*) alia_style_active(
        ctx, ALIA_STYLE_CHECKBOX);
}

// Return the active checkbox style, resolved for the active palette scope.
static inline alia_checkbox_resolved_style const*
alia_checkbox_style_resolved_active(alia_ui_context* ctx)
{
    return (alia_checkbox_resolved_style const*) alia_style_resolved_active(
        ctx, ALIA_STYLE_CHECKBOX);
}

// node expander style (catalog slot ALIA_STYLE_NODE_EXPANDER)
typedef struct alia_node_expander_style
{
    // step array for this style's color programs
    alia_color_program_step const* steps;

    alia_responsive_color_program triangle;
    // hover ring highlight color program
    alia_color_program_ref highlight;

    // layout size, logical px - The control does not stretch the glyph beyond
    // this allocated leaf. The glyph is centered in the leaf.
    float layout_width;
    float layout_height;

    // glyph sizing, logical px
    float triangle_side;

    // rotation in degrees (clockwise in screen space) - Values are animated
    // from collapsed to expanded.
    float collapsed_rotation_degrees;
    float expanded_rotation_degrees;

    // hover/active and click flare parameters, logical px
    float highlight_radius;
    float flare_radius;
} alia_node_expander_style;

// Fill `out` with the node expander style for `seeds`.
// Seeds can be `NULL` to use the default seeds.
// Programs are emitted into `emitter`.
// `out->steps` is set to the emitter region origin.
void
alia_node_expander_style_generate(
    alia_node_expander_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// node expander style, resolved for a palette scope (see
// `alia_node_expander_style`)
typedef struct alia_node_expander_resolved_style
{
    alia_resolved_responsive_color triangle;
    // hover ring color
    alia_srgba8 highlight;

    // geometry, logical px (as in the style)
    float layout_width;
    float layout_height;
    float triangle_side;
    float collapsed_rotation_degrees;
    float expanded_rotation_degrees;
    float highlight_radius;
    float flare_radius;
} alia_node_expander_resolved_style;
// Fill `out` by resolving `style` against `palette` and `vars`.
void
alia_node_expander_style_resolve(
    alia_node_expander_resolved_style* out,
    alia_node_expander_style const* style,
    alia_palette const* palette,
    float const* vars);

// Return the default node expander style.
static inline alia_node_expander_style const*
alia_node_expander_style_default(alia_ui_system const* ui)
{
    return (alia_node_expander_style const*) alia_style_default(
        ui, ALIA_STYLE_NODE_EXPANDER);
}

// Return the active node expander style.
static inline alia_node_expander_style const*
alia_node_expander_style_active(alia_ui_context* ctx)
{
    return (alia_node_expander_style const*) alia_style_active(
        ctx, ALIA_STYLE_NODE_EXPANDER);
}

// Return the active node expander style, resolved for the active palette scope.
static inline alia_node_expander_resolved_style const*
alia_node_expander_style_resolved_active(alia_ui_context* ctx)
{
    return (alia_node_expander_resolved_style const*)
        alia_style_resolved_active(ctx, ALIA_STYLE_NODE_EXPANDER);
}

// scrollbar style (catalog slot ALIA_STYLE_SCROLLBAR) - This is the style of
// standard scroll views and the stock scrollbar painter. (See "SCROLLING"
// below.)
typedef struct alia_scrollbar_style
{
    // step array for this style's color programs
    alia_color_program_step const* steps;

    // whether to leave the scrollbars to the native layer where the region
    // scrolls natively - If this is set, the native layer draws them (with the
    // rest colors of `thumb` and `track`), and the rest of this style only
    // applies on surfaces that don't scroll natively.
    bool native_scrollbars;
    // whether scrollbars are drawn over the edges of the content rather than
    // in gutters beside it
    bool overlay;
    // whether scrollbars fade out while idle - A scrollbar is idle when it
    // hasn't scrolled or been hovered for `idle_delay`. Hidden scrollbars
    // don't take input, and only scrolling brings them back.
    bool auto_hide;

    // color programs for the parts - Except for `track`, each part responds
    // to its own interaction status. `track` responds to that of the
    // scrollbar as a whole (so overlay tracks can appear on hover).
    alia_responsive_color_program track;
    alia_responsive_color_program thumb;
    alia_responsive_color_program button;
    alia_responsive_color_program arrow;

    // geometry, logical px
    // thickness of the scrollbar (and of its gutter, if it has one)
    float thickness;
    // inset of the visible thumb within its box (which covers the breadth of
    // the track) - The thumb is still hittable over its whole box.
    float thumb_inset;
    // inset of the thumb while the scrollbar is hovered or in use - Making
    // this smaller than `thumb_inset` widens the thumb on hover.
    float thumb_hover_inset;
    // corner radius of the thumb, as a fraction of its breadth (so 0.5 gives
    // a pill shape)
    float thumb_corner_radius_fraction;
    // length of each arrow button (or 0 for no buttons)
    float button_length;
    float minimum_thumb_length;
    // distance to scroll for each arrow button press or arrow key press
    float line_size;
    // multiplier applied to canonical scroll deltas - The default is 1.
    float scroll_sensitivity;

    // time that a scrollbar must be idle before it hides (with `auto_hide`)
    alia_nanosecond_count idle_delay;
    // transition for showing, hiding, widening and narrowing
    alia_animated_transition transition;
} alia_scrollbar_style;

// Fill `out` with the scrollbar style for `seeds`.
// Seeds can be `NULL` to use the default seeds.
// Programs are emitted into `emitter`.
// `out->steps` is set to the emitter region origin.
void
alia_scrollbar_style_generate(
    alia_scrollbar_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// scrollbar style, resolved for a palette scope (see `alia_scrollbar_style`)
typedef struct alia_scrollbar_resolved_style
{
    bool native_scrollbars;
    bool overlay;
    bool auto_hide;

    alia_resolved_responsive_color track;
    alia_resolved_responsive_color thumb;
    alia_resolved_responsive_color button;
    alia_resolved_responsive_color arrow;

    // geometry, logical px (as in the style)
    float thickness;
    float thumb_inset;
    float thumb_hover_inset;
    float thumb_corner_radius_fraction;
    float button_length;
    float minimum_thumb_length;
    float line_size;
    float scroll_sensitivity;

    alia_nanosecond_count idle_delay;
    alia_animated_transition transition;
} alia_scrollbar_resolved_style;
// Fill `out` by resolving `style` against `palette` and `vars`.
void
alia_scrollbar_style_resolve(
    alia_scrollbar_resolved_style* out,
    alia_scrollbar_style const* style,
    alia_palette const* palette,
    float const* vars);

// Return the default scrollbar style.
static inline alia_scrollbar_style const*
alia_scrollbar_style_default(alia_ui_system const* ui)
{
    return (alia_scrollbar_style const*) alia_style_default(
        ui, ALIA_STYLE_SCROLLBAR);
}

// Return the active scrollbar style.
static inline alia_scrollbar_style const*
alia_scrollbar_style_active(alia_ui_context* ctx)
{
    return (alia_scrollbar_style const*) alia_style_active(
        ctx, ALIA_STYLE_SCROLLBAR);
}

// Return the active scrollbar style, resolved for the active palette scope.
static inline alia_scrollbar_resolved_style const*
alia_scrollbar_style_resolved_active(alia_ui_context* ctx)
{
    return (alia_scrollbar_resolved_style const*) alia_style_resolved_active(
        ctx, ALIA_STYLE_SCROLLBAR);
}

// button style (catalog slot ALIA_STYLE_BUTTON)
typedef struct alia_button_style
{
    // step array for this style's color programs
    alia_color_program_step const* steps;
    // fill and border paint programs
    alia_responsive_box_paint_program paint;
    // label color program
    alia_responsive_color_program label;

    // geometry, logical px
    float padding_x;
    float padding_y;
    float corner_radius;
} alia_button_style;

// Fill `out` with the default (primary filled) button style for `seeds`.
// Seeds can be `NULL` to use the default seeds.
// Programs are emitted into `emitter`.
// `out->steps` is set to the emitter region origin in the buffer.
void
alia_button_style_generate(
    alia_button_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// button style, resolved for a palette scope (see `alia_button_style`)
typedef struct alia_button_resolved_style
{
    // fill and border paint
    alia_resolved_responsive_box_paint paint;
    // label color
    alia_resolved_responsive_color label;

    // geometry, logical px (as in the style)
    float padding_x;
    float padding_y;
    float corner_radius;
} alia_button_resolved_style;
// Fill `out` by resolving `style` against `palette` and `vars`.
void
alia_button_style_resolve(
    alia_button_resolved_style* out,
    alia_button_style const* style,
    alia_palette const* palette,
    float const* vars);

typedef uint32_t alia_button_chrome_t;

enum
{
    ALIA_BUTTON_CHROME_FILLED = 0,
    ALIA_BUTTON_CHROME_OUTLINE = 1,
    // filled accent fading toward accent-text lightness
    ALIA_BUTTON_CHROME_GRADIENT = 2,
};

// factory recipe for a standard button chrome variant
typedef struct alia_button_recipe
{
    alia_button_chrome_t chrome;
    // ignored for outline chrome
    alia_color_tone_t tone;
    // accent hue source (slot or immediate degrees)
    alia_style_channel_ref hue;
    // accent chroma source (slot or immediate OKLCH C)
    alia_style_channel_ref chroma;
} alia_button_recipe;

// Return the default recipe (primary filled, dark tone).
alia_button_recipe
alia_button_recipe_default(void);

// Update a button style's colors according to `recipe`.
// Padding and corner radius are left untouched.
// If `recipe->chrome` is `ALIA_BUTTON_CHROME_OUTLINE`,
// `style->paint.border_width` is set according to `seeds->outline_width`.
// Programs are re-emitted into `emitter`, and `style->steps` is retargeted.
void
alia_button_style_apply_recipe(
    alia_button_style* style,
    alia_button_recipe const* recipe,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// Return the default button style.
static inline alia_button_style const*
alia_button_style_default(alia_ui_system const* ui)
{
    return (alia_button_style const*) alia_style_default(ui, ALIA_STYLE_BUTTON);
}

// Return the active button style.
static inline alia_button_style const*
alia_button_style_active(alia_ui_context* ctx)
{
    return (alia_button_style const*) alia_style_active(ctx, ALIA_STYLE_BUTTON);
}

// Return the active button style, resolved for the active palette scope.
static inline alia_button_resolved_style const*
alia_button_style_resolved_active(alia_ui_context* ctx)
{
    return (alia_button_resolved_style const*) alia_style_resolved_active(
        ctx, ALIA_STYLE_BUTTON);
}

// separator style (catalog slot ALIA_STYLE_SEPARATOR)
typedef struct alia_separator_style
{
    // step array for this style's color programs
    alia_color_program_step const* steps;

    alia_color_program_ref color;
    // thickness, logical px - Note that this is technically the minimum size
    // along both layout axes, but separators default to stretching along the
    // cross axis, so this is effectively the size along the main container
    // axis (i.e., the thickness).
    float thickness;
} alia_separator_style;

// Fill `out` with the separator style for `seeds`.
// Seeds can be `NULL` to use the default seeds.
// Programs are emitted into `emitter`.
// `out->steps` is set to the emitter region origin.
void
alia_separator_style_generate(
    alia_separator_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// separator style, resolved for a palette scope (see `alia_separator_style`)
typedef struct alia_separator_resolved_style
{
    alia_srgba8 color;
    // thickness, logical px (as in the style)
    float thickness;
} alia_separator_resolved_style;
// Fill `out` by resolving `style` against `palette` and `vars`.
void
alia_separator_style_resolve(
    alia_separator_resolved_style* out,
    alia_separator_style const* style,
    alia_palette const* palette,
    float const* vars);

// Return the default separator style.
static inline alia_separator_style const*
alia_separator_style_default(alia_ui_system const* ui)
{
    return (alia_separator_style const*) alia_style_default(
        ui, ALIA_STYLE_SEPARATOR);
}

// Return the active separator style.
static inline alia_separator_style const*
alia_separator_style_active(alia_ui_context* ctx)
{
    return (alia_separator_style const*) alia_style_active(
        ctx, ALIA_STYLE_SEPARATOR);
}

// Return the active separator style, resolved for the active palette scope.
static inline alia_separator_resolved_style const*
alia_separator_style_resolved_active(alia_ui_context* ctx)
{
    return (alia_separator_resolved_style const*) alia_style_resolved_active(
        ctx, ALIA_STYLE_SEPARATOR);
}

// swatch style (catalog slot ALIA_STYLE_SWATCH)
typedef struct alia_swatch_style
{
    // step array for this style's color programs
    alia_color_program_step const* steps;

    alia_color_program_ref border_color;
    // size along both axes, logical px
    float size;
    // corner radius, logical px
    float corner_radius;
    // border width, logical px - The border helps colors that are close to
    // the background stand out from it.
    float border_width;
} alia_swatch_style;

// Fill `out` with the swatch style for `seeds`.
// Seeds can be `NULL` to use the default seeds.
// Programs are emitted into `emitter`.
// `out->steps` is set to the emitter region origin.
void
alia_swatch_style_generate(
    alia_swatch_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// swatch style, resolved for a palette scope (see `alia_swatch_style`)
typedef struct alia_swatch_resolved_style
{
    alia_srgba8 border_color;
    // size along both axes, logical px (as in the style)
    float size;
    // corner radius, logical px (as in the style)
    float corner_radius;
    // border width, logical px (as in the style)
    float border_width;
} alia_swatch_resolved_style;

// Fill `out` by resolving `style` against `palette` and `vars`.
void
alia_swatch_style_resolve(
    alia_swatch_resolved_style* out,
    alia_swatch_style const* style,
    alia_palette const* palette,
    float const* vars);

// Return the default swatch style.
static inline alia_swatch_style const*
alia_swatch_style_default(alia_ui_system const* ui)
{
    return (alia_swatch_style const*) alia_style_default(
        ui, ALIA_STYLE_SWATCH);
}

// Return the active swatch style.
static inline alia_swatch_style const*
alia_swatch_style_active(alia_ui_context* ctx)
{
    return (alia_swatch_style const*) alia_style_active(
        ctx, ALIA_STYLE_SWATCH);
}

// Return the active swatch style, resolved for the active palette scope.
static inline alia_swatch_resolved_style const*
alia_swatch_style_resolved_active(alia_ui_context* ctx)
{
    return (alia_swatch_resolved_style const*) alia_style_resolved_active(
        ctx, ALIA_STYLE_SWATCH);
}

typedef uint32_t alia_button_flags_t;

enum
{
    ALIA_BUTTON_DISABLED = 1u << 0,
    // reserved skip-focus flag - Omit from keyboard focus order once focus is
    // wired.
    ALIA_BUTTON_SKIP_FOCUS = 1u << 1,
};

// Emit a button container, styled according to `style`. (If `style` is NULL,
// the active button style is used.) Content goes between begin and end.
// Return whether the button was activated (by a left click) on this pass.
// `begin` temporarily overrides the active text style color to match the
// button label colors for the current interaction state, and it turns text
// selection off for the label. Outer layout spacing matches leaves. Pass
// `ALIA_FLUSH` to suppress it.
bool
alia_button_begin(
    alia_ui_context* ctx,
    alia_button_flags_t flags,
    alia_layout_flags_t layout_flags,
    alia_button_resolved_style const* style);
void
alia_button_end(alia_ui_context* ctx);

// Emit a slider bound to `value`, styled according to `style`. If `style` is
// NULL, the active slider style is used.
alia_element_id
alia_slider(
    alia_ui_context* ctx,
    alia_double_signal* value,
    double minimum,
    double maximum,
    double step,
    alia_layout_flags_t layout_flags,
    bool vertical,
    alia_slider_resolved_style const* style);

// Emit a radio button bound to `value`, styled according to `style`. If
// `style` is NULL, the active radio button style is used.
alia_element_id
alia_radio_button(
    alia_ui_context* ctx,
    alia_bool_signal* value,
    alia_layout_flags_t layout_flags,
    alia_radio_button_resolved_style const* style);

// Emit a checkbox bound to `value`, styled according to `style`. If `style`
// is NULL, the active checkbox style is used.
alia_element_id
alia_checkbox(
    alia_ui_context* ctx,
    alia_bool_signal* value,
    alia_layout_flags_t layout_flags,
    alia_checkbox_resolved_style const* style);

// Emit a node expander bound to `expanded`, styled according to `style`. If
// `style` is NULL, the active node expander style is used.
alia_element_id
alia_node_expander(
    alia_ui_context* ctx,
    alia_bool_signal* expanded,
    alia_layout_flags_t layout_flags,
    alia_node_expander_resolved_style const* style);

// Emit a separator leaf (layout and draw only, not hittable), styled
// according to `style`. (If `style` is NULL, the active separator style is
// used.) `content_size` is in logical px. A component `<= 0` uses the style's
// thickness on that axis. For axis-relative sizing, set
// `ALIA_AXIS_RELATIVE_SIZE` and pass (length, breadth).
void
alia_separator(
    alia_ui_context* ctx,
    alia_layout_flags_t layout_flags,
    alia_vec2f content_size,
    alia_separator_resolved_style const* style);

// Emit a swatch leaf, which shows `color` (e.g., to identify a series in a
// legend). It's layout and draw only, not hittable. It's styled according to
// `style`. (If `style` is NULL, the active swatch style is used.)
// `content_size` is in logical px. A component `<= 0` uses the style's size on
// that axis.
void
alia_swatch(
    alia_ui_context* ctx,
    alia_layout_flags_t layout_flags,
    alia_vec2f content_size,
    alia_srgba8 color,
    alia_swatch_resolved_style const* style);

// SCROLLING
//
// A scroll view is made of three parts, which apps can also use separately
// (e.g., to paint their own scrollbars, or to put a scrollbar somewhere other
// than the edge of its view):
//
// - A scroll region (`alia_scroll_region_begin`) is the container. It lays
//   out its content, clips it to its viewport and scrolls it. It also handles
//   scroll input (e.g., from a mouse wheel), keyboard scrolling and requests
//   to scroll things into view. It doesn't draw anything.
//
// - A scrollbar (`alia_scrollbar_do`) implements the behavior of one
//   scrollbar: the geometry of its parts (the thumb, the track and the
//   optional arrow buttons) and the interactions with them. It doesn't draw
//   anything either. Instead, it describes what should be drawn
//   (`alia_scrollbar`).
//
// - A painter draws a scrollbar from that description. The stock painter
//   (`alia_scrollbar_paint`) draws it according to the scrollbar style. Apps
//   that want a look that the style can't express can paint it themselves.
//
// Regions and scrollbars both separate using their fields of the substrate
// (`alia_scroll_region_use` and `alia_scrollbar_use`) from doing the rest (see
// "Widgets and the substrate" in `docs/design/c_abi.md`). The parts
// communicate through the region's handle. Anything that has the handle can
// scroll the region, even if it comes before the region in the component tree.
//
// On surfaces that scroll natively (e.g., the DOM), the native layer owns the
// scroll offset and handles scroll input. Scrollbars can either be left to the
// native layer (in which case the app only chooses their colors) or drawn by
// the app, as they are on other surfaces.
//
// The scrollbar style (`alia_scrollbar_style`) decides between those. If it
// leaves scrollbars to the native layer where it can, the native layer also
// decides whether they take room beside the content or float over it.
// Otherwise, the style decides that too:
//
// - Gutter scrollbars sit beside the content, in room that the region sets
//   aside for them (`alia_scroll_gutter_box`), in the background plane.
//
// - Overlay scrollbars sit over the edges of the content
//   (`alia_scroll_overlay_box`), in the accent plane, so that they're above
//   the content for input as well as drawing.
//
// Either kind can hide while idle and widen while it's hovered or in use.
// Those are behaviors, so the scrollbar implements them, but it only reports
// how visible and how expanded the scrollbar is (`alia_scrollbar`). It's up to
// the painter what those look like. (The stock painter fades the scrollbar and
// shrinks the thumb's inset.) Arrow buttons are supported but off by default.
//
// Hiding follows the macOS model: a hidden scrollbar is gone for input as well
// as drawing, so the content under it can be used, and hovering where it would
// be doesn't bring it back. Only scrolling does. Once it's showing, it takes
// input, and hovering it keeps it from hiding. The alternative is to have the
// edge of the content always belong to the scrollbar (so that hovering it can
// reveal the scrollbar), but then the content under it can never be used.

// scroll region flags
typedef uint32_t alia_scroll_view_flags_t;
#define ALIA_SCROLL_VIEW_FLAGS(X)                                             \
    /* which axes are scrollable */                                           \
    X(0x1, SCROLL_VIEW_X)                                                     \
    X(0x2, SCROLL_VIEW_Y)                                                     \
    /* which axes have reserved space for a scrollbar */                      \
    X(0x4, SCROLL_VIEW_RESERVE_X)                                             \
    X(0x8, SCROLL_VIEW_RESERVE_Y)
enum
{
#define ALIA_DEFINE_SCROLL_VIEW_FLAG(value, name) ALIA_##name = value,
    ALIA_SCROLL_VIEW_FLAGS(ALIA_DEFINE_SCROLL_VIEW_FLAG)
#undef ALIA_DEFINE_SCROLL_VIEW_FLAG
};

// the layout of a scroll region, as of its last placement - Sizes and
// positions are in physical pixels. The region updates this on each pass
// (other than refresh passes). It's all zeros until the region has been
// placed.
typedef struct alia_scroll_region_info
{
    // size of the content - This is at least as large as the viewport.
    alia_vec2f content_size;
    // the viewport, in the coordinates that the region was placed in
    alia_box viewport;
    // thickness of the gutter that the region sets aside for the scrollbar of
    // each axis (along the bottom for X and along the right for Y) when that
    // scrollbar is showing
    float gutter[2];
    // which axes can scroll (bit 0 = X, bit 1 = Y) - An axis can scroll when
    // scrolling is enabled along it and the content overflows the viewport.
    uint8_t scrollable;
    // whether the native layer scrolls the region (and so owns the offset)
    bool native;
    // whether the native layer shows its own scrollbars for the region
    bool native_scrollbars;
} alia_scroll_region_info;

// handle to the substrate fields of a scroll region - This is only valid for
// the pass that it was obtained in.
typedef struct alia_scroll_region_handle
{
    // element ID of the region
    alia_element_id id;
    // scroll offset - This is the position of the viewport within the content
    // (in physical pixels). Use `alia_scroll_to` to change it.
    alia_vec2f* offset;
    // layout of the region
    alia_scroll_region_info* info;
} alia_scroll_region_handle;

// Get the maximum scroll offset of `region` along `axis`.
static inline float
alia_scroll_max_offset(alia_scroll_region_handle region, unsigned axis)
{
    alia_scroll_region_info const* info = region.info;
    float const content
        = axis == 0 ? info->content_size.x : info->content_size.y;
    float const view
        = axis == 0 ? info->viewport.size.x : info->viewport.size.y;
    return content > view ? content - view : 0.f;
}

// Get the box of the gutter that `region` sets aside for the scrollbar of
// `axis`, in the coordinates that the region was placed in. This is where the
// region's own scrollbars go (when they're showing).
static inline alia_box
alia_scroll_gutter_box(alia_scroll_region_handle region, unsigned axis)
{
    alia_box const v = region.info->viewport;
    alia_box box;
    if (axis == 0)
    {
        box.min.x = v.min.x;
        box.min.y = v.min.y + v.size.y;
        box.size.x = v.size.x;
        box.size.y = region.info->gutter[0];
    }
    else
    {
        box.min.x = v.min.x + v.size.x;
        box.min.y = v.min.y;
        box.size.x = region.info->gutter[1];
        box.size.y = v.size.y;
    }
    return box;
}

// Use the fields of a scroll region. This doesn't emit the region itself (see
// `alia_scroll_region_begin`).
alia_scroll_region_handle
alia_scroll_region_use(alia_ui_context* ctx);

// Scroll `region` along `axis` so that its offset is `offset`
// (clamped to the content). If the region scrolls natively, this asks the
// native layer to scroll it.
void
alia_scroll_to(
    alia_ui_context* ctx,
    alia_scroll_region_handle region,
    unsigned axis,
    float offset);

// configuration of a scroll region - Lengths are in logical pixels.
typedef struct alia_scroll_region_config
{
    // which axes are scrollable and which have reserved space for a scrollbar
    // - If neither `SCROLL_VIEW_X` nor `SCROLL_VIEW_Y` is set, both axes are
    // scrollable.
    alia_scroll_view_flags_t flags;
    // thickness of the gutter to set aside for each of the app's own
    // scrollbars - This is 0 for scrollbars that are drawn over the content
    // or placed elsewhere. It's ignored when the native layer shows its own
    // scrollbars, since the native layer decides their thickness.
    float gutter;
    // minimum length of the viewport along a scrollable axis
    float minimum_length;
    // distance to scroll for each press of an arrow key
    float line_size;
    // multiplier applied to scroll input - The default is 1.
    float scroll_sensitivity;
    // colors for the native layer's own scrollbars - If this is set and the
    // region scrolls natively, the native layer shows its own scrollbars with
    // these colors. Otherwise, its scrollbars are hidden, and the app is
    // expected to draw its own.
    alia_scrollbar_colors const* native_scrollbars;
} alia_scroll_region_config;

// Begin a scroll region. `region` comes from `alia_scroll_region_use`.
void
alia_scroll_region_begin(
    alia_ui_context* ctx,
    alia_scroll_region_handle region,
    alia_layout_flags_t layout_flags,
    alia_scroll_region_config const* config);

// End a scroll region.
void
alia_scroll_region_end(alia_ui_context* ctx);

// Get the box for an overlay scrollbar of `thickness` (in physical pixels)
// along `axis` of `region`. This is the strip along the inside of the viewport
// edge where the region's gutter would be (along the bottom for X and along
// the right for Y). If the other axis can also scroll, the strip stops short
// of the corner, where the other scrollbar would cross it.
static inline alia_box
alia_scroll_overlay_box(
    alia_scroll_region_handle region, unsigned axis, float thickness)
{
    alia_box const v = region.info->viewport;
    float const corner
        = (region.info->scrollable & (1u << (1 - axis))) != 0
               && !region.info->native_scrollbars
            ? thickness
            : 0.f;
    alia_box box;
    if (axis == 0)
    {
        box.min.x = v.min.x;
        box.min.y = v.min.y + v.size.y - thickness;
        box.size.x = v.size.x - corner;
        box.size.y = thickness;
    }
    else
    {
        box.min.x = v.min.x + v.size.x - thickness;
        box.min.y = v.min.y;
        box.size.x = thickness;
        box.size.y = v.size.y - corner;
    }
    return box;
}

// configuration of a scrollbar - Lengths are in logical pixels.
typedef struct alia_scrollbar_config
{
    // length of each arrow button (or 0 for no buttons)
    float button_length;
    // minimum length of the thumb
    float minimum_thumb_length;
    // distance to scroll for each press of an arrow button
    float line_size;
    // whether the scrollbar is drawn over content - This puts it in the
    // accent plane (so it takes input ahead of the content) rather than the
    // background plane.
    bool overlay;
    // whether the scrollbar hides while idle - While it's hidden, it doesn't
    // take input.
    bool auto_hide;
    // time that the scrollbar must be idle before it hides
    alia_nanosecond_count idle_delay;
    // transition for `visibility` and `expansion` (see `alia_scrollbar`)
    alia_animated_transition transition;
} alia_scrollbar_config;

// a scrollbar, as its painter sees it - Boxes are in physical pixels, in the
// coordinates that the scrollbar was placed in.
typedef struct alia_scrollbar
{
    // instance ID of the scrollbar - Painters can use this for the IDs of
    // their draw commands.
    alia_instance_id id;
    // axis that the scrollbar scrolls (0 = X, 1 = Y)
    uint8_t axis;
    // whether the scrollbar is drawn over content (as configured)
    bool overlay;
    // the whole scrollbar
    alia_box box;
    // the track (the part of the scrollbar that the thumb travels along)
    alia_box track;
    // the thumb - This is the thumb's whole hittable box. Painters can draw
    // it smaller.
    alia_box thumb;
    // the arrow buttons (toward the start and toward the end) - These are
    // empty if there are no buttons.
    alia_box buttons[2];
    // interaction status of the scrollbar as a whole - It's hovered if any
    // part is hovered and active if any part is in use.
    alia_interaction_status_t status;
    // interaction status of the thumb - Note that it stays active while it's
    // being dragged, even if the pointer leaves it.
    alia_interaction_status_t thumb_status;
    // interaction status of each arrow button
    alia_interaction_status_t button_status[2];
    // how visible the scrollbar is, from 0 (hidden) to 1 - This is always 1
    // unless the scrollbar hides while idle. It changes smoothly.
    float visibility;
    // how far the scrollbar is expanded, from 0 to 1 - It expands while it's
    // hovered or in use, and it changes smoothly. Painters can use this to
    // widen the thumb.
    float expansion;
} alia_scrollbar;

// handle to the substrate fields of a scrollbar - This is only valid for the
// pass that it was obtained in.
typedef struct alia_scrollbar_handle
{
    // element ID of the scrollbar
    alia_element_id id;
    // the scrollbar's interaction state, which is private to it
    struct alia_scrollbar_data* data;
    // timer for repeating the press of a button or page area
    alia_timer_state* repeat_timer;
    // timer for hiding the scrollbar once it's idle
    alia_timer_state* idle_timer;
} alia_scrollbar_handle;

// Use the fields of a scrollbar. This doesn't do the scrollbar itself (see
// `alia_scrollbar_do`).
alia_scrollbar_handle
alia_scrollbar_use(alia_ui_context* ctx);

// Do a scrollbar that scrolls `region` along `axis`, occupying `box` (e.g.,
// `alia_scroll_gutter_box(region, axis)` or
// `alia_scroll_overlay_box(region, axis, thickness)`). `scrollbar` comes from
// `alia_scrollbar_use`. Call this on every pass in which the scrollbar exists.
// Return true if the scrollbar should be painted now (i.e., it's showing and
// this is a draw pass), in which case `out` describes it. A scrollbar is
// showing when its axis can scroll and the native layer isn't showing its own
// scrollbars.
bool
alia_scrollbar_do(
    alia_ui_context* ctx,
    alia_scrollbar_handle scrollbar,
    alia_scroll_region_handle region,
    unsigned axis,
    alia_box box,
    alia_scrollbar_config const* config,
    alia_scrollbar* out);

// Paint `scrollbar` according to `style`.
void
alia_scrollbar_paint(
    alia_ui_context* ctx,
    alia_scrollbar const* scrollbar,
    alia_scrollbar_resolved_style const* style);

// handle to the substrate fields of a scroll view - This is only valid for the
// pass that it was obtained in.
typedef struct alia_scroll_view_handle
{
    alia_scroll_region_handle region;
    // the scrollbar for each axis
    alia_scrollbar_handle scrollbars[2];
} alia_scroll_view_handle;

// Use the fields of a scroll view. This doesn't emit the view itself (see
// `alia_scroll_view_begin`).
alia_scroll_view_handle
alia_scroll_view_use(alia_ui_context* ctx);

// Begin a scroll view, which is a scroll region with scrollbars along its
// edges, configured and painted according to `style`. `view` comes from
// `alia_scroll_view_use`. If `style` is NULL, the active scrollbar style is
// used. (Otherwise, `style` must remain valid until the matching end.) Note
// that if neither `SCROLL_VIEW_X` nor `SCROLL_VIEW_Y` is set in `flags`, both
// axes are scrollable.
void
alia_scroll_view_begin(
    alia_ui_context* ctx,
    alia_scroll_view_handle view,
    alia_layout_flags_t layout_flags,
    alia_scroll_view_flags_t flags,
    alia_scrollbar_resolved_style const* style);

// End a scroll view.
void
alia_scroll_view_end(alia_ui_context* ctx);

// Begin a collapsible container.
// TODO: Decide on a more general return value for this.
bool
alia_collapsible_begin(
    alia_ui_context* ctx,
    bool expanded,
    alia_layout_flags_t column_flags,
    float offset_factor,
    alia_animated_transition const* transition);
void
alia_collapsible_end(alia_ui_context* ctx);

// NESTED SURFACES
//
// A nested surface puts its content on a surface of a different kind, e.g., a
// GPU surface (for custom shaders) inside a native one. On the web, a nested
// GPU surface is a `<canvas>` inside the DOM.
//
// It's a layout wrapper (like `alia_layout_inset_begin`): it takes a single
// child, which is laid out just as it would be without the surface, and the
// surface covers that child's box. To lay out several things on a nested
// surface, put them in a container, and to give the surface a background, have
// the child draw it.
//
// If the current surface can't host a nested surface of the requested kind,
// the content stays on the current surface. (See
// `alia_geometry_push_surface`.) In particular, content that asks for a GPU
// surface is already on one when the root surface is a GPU surface (e.g., on
// the desktop).

// Begin a nested surface of `kind`.
void
alia_nested_surface_begin(alia_ui_context* ctx, alia_surface_kind kind);

// End a nested surface.
void
alia_nested_surface_end(alia_ui_context* ctx);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_LIBRARY_H */
