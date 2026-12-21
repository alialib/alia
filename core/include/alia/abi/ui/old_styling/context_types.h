#ifndef ALIA_ABI_UI_OLD_STYLING_CONTEXT_TYPES_H
#define ALIA_ABI_UI_OLD_STYLING_CONTEXT_TYPES_H

#include <alia/abi/base/color.h>
#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_resolved_font alia_resolved_font;
typedef struct alia_palette alia_palette;
typedef struct alia_style_environment alia_style_environment;
typedef struct alia_style_override alia_style_override;
typedef struct alia_resolved_style_table alia_resolved_style_table;

// whether text can be selected (e.g., to be copied) - This is modeled on the
// CSS `user-select` property. Text is selectable by default, and controls
// turn selection off for their own labels.
typedef uint8_t alia_text_selection;
enum
{
    // In an explicit style (e.g., the one given to `alia_text`), this means
    // that the active setting applies. As the active setting, it means that
    // the text is selectable.
    ALIA_TEXT_SELECTION_AUTO = 0,
    // The text can't be selected.
    ALIA_TEXT_SELECTION_NONE = 1,
    // The text can be selected.
    ALIA_TEXT_SELECTION_TEXT = 2
};

// font, color and selectability of text - Note that a style that's built
// from scratch leaves `selection` as `ALIA_TEXT_SELECTION_AUTO`.
typedef struct alia_text_style
{
    // resolved font
    alia_resolved_font const* font;
    // text color - Resolved against the active palette (default: TEXT role).
    alia_srgba8 color;
    // whether the text can be selected
    alia_text_selection selection;
} alia_text_style;

// thickness and outset of the focus indicator
typedef struct alia_focus_ring
{
    // focus indicator thickness, logical px
    float thickness;
    // focus indicator outset beyond the control bounds, logical px
    float outset;
} alia_focus_ring;

// active focus indicator
typedef struct alia_focus
{
    // focus-indicator color - Resolved against the active palette (default:
    // FOCUS role). Rebinds on palette change. There is no stored recipe.
    alia_srgba8 color;
    // when false, draw focus only while keyboard interaction is set
    bool show_on_pointer;
    // focus indicator thickness and outset
    alia_focus_ring ring;
} alia_focus;

// `alia_style_context` is the pass-local style state for a UI traversal.
typedef struct alia_style_context
{
    // active style overrides, indexed by slot - This is NULL until something
    // overrides a style in this pass. (See `alia_style_override_push`.)
    alia_style_override* overrides;
    // active text font and color - `font` is NULL until one is pushed.
    alia_text_style text;
    // sibling gap, logical px
    float spacing;
    // active focus indicator
    alia_focus focus;
    // active palette - See `alia_palette_push`.
    alia_palette const* palette;
    // serial number of the active palette
    uint64_t palette_serial;
    // style var values for the active palette's lightness mode (see
    // `alia_style_vars_for_palette`)
    float const* vars;
    // active environment serial number - This identifies everything that
    // resolving a style reads (the palette, the style vars, the style defaults
    // and the active overrides). (See docs/design/resolved_styles.md.)
    uint64_t environment_serial;
    // resolved style cache for the active palette scope
    alia_resolved_style_table* resolved_styles;
    // style environment for this pass - Note that its palette is the root
    // palette, which isn't necessarily the active one.
    alia_style_environment const* environment;
} alia_style_context;

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_OLD_STYLING_CONTEXT_TYPES_H */
