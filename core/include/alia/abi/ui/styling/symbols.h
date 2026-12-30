#ifndef ALIA_ABI_UI_STYLING_SYMBOLS_H
#define ALIA_ABI_UI_STYLING_SYMBOLS_H

// This file declares the symbols that Alia itself defines: its settings, its
// color roles, its treatments and the symbols of its components. See "Roles"
// and "Treatments" in docs/design/styling.md for how they're meant to be used.

#include <alia/abi/prelude.h>
#include <alia/abi/ui/styling/declarations.h>

ALIA_EXTERN_C_BEGIN

// `ALIA_STYLE_SYMBOLS` lists the symbols. The declarations below, the C++
// names for the symbols and the core's own tables are all made from this list.
//
// Its arguments are macros for the different kinds of entries:
//
// - `SYMBOL(name, type, description)` is a symbol that isn't in a named group
//   (e.g., `primary`).
//
// - `GROUP(group)` starts a named group (e.g., `button`).
//
// - `SYMBOL_AND_GROUP(name, type, description)` defines a symbol and also
//   starts a group with the same name. For example, `text` is a color, and
//   it's also the group that `text.muted` is in.
//
// - `MEMBER(group, name, type, description)` is a symbol in the group that was
//   just started (e.g., `button.accent`).
//
// - `END_GROUP(group, contents)` ends the group. `contents` is the address of
//   the named style that a component's contents get, or NULL if the group
//   isn't a component with contents.
//
// The types are written as they are in C++ (see
// `alia/impl/ui/styling/formulas.hpp`). A recipe has the type of a function.
// For example, `paint(color)` is a recipe that takes a color and returns a
// paint.

// clang-format off
#define ALIA_STYLE_SYMBOLS(                                                   \
    SYMBOL, GROUP, SYMBOL_AND_GROUP, MEMBER, END_GROUP)                       \
    /* settings */                                                            \
    SYMBOL(dark, number,                                                      \
      "1 in dark mode, and 0 in light mode")                                  \
    SYMBOL(roundness, number,                                                 \
      "how round corners are in general, from 0 to 1 - The default corner "   \
      "radii are all calculated from this.")                                  \
    SYMBOL_AND_GROUP(legibility, number,                                      \
      "the contrast ratio that text should have against what it is on")       \
      MEMBER(legibility, minimum, number,                                     \
        "the lowest contrast ratio that a text color can settle for when "    \
        "it cannot reach the one it needs and the background color cannot "   \
        "change - Below this, light text becomes dark, or dark text becomes " \
        "light.")                                                             \
    END_GROUP(legibility, NULL)                                               \
    /* roles */                                                               \
    SYMBOL(primary, color,                                                    \
      "the main accent")                                                      \
    SYMBOL(danger, color,                                                     \
      "the accent for destructive actions and errors")                        \
    SYMBOL(surface, color,                                                    \
      "what the current panel is made of")                                    \
    SYMBOL_AND_GROUP(text, color,                                             \
      "text and icons")                                                       \
      MEMBER(text, muted, color,                                              \
        "text that matters less")                                             \
    END_GROUP(text, NULL)                                                     \
    SYMBOL(disabled_text, color,                                              \
      "text and icons that are disabled")                                     \
    SYMBOL_AND_GROUP(border, color,                                           \
      "dividing lines and the edges of panels")                               \
      MEMBER(border, strong, color,                                           \
        "the edges that identify controls")                                   \
    END_GROUP(border, NULL)                                                   \
    /* shapes */                                                              \
    GROUP(shape)                                                              \
      MEMBER(shape, small, number,                                            \
        "the corner radius of small things (e.g., buttons)")                  \
    END_GROUP(shape, NULL)                                                    \
    /* recipes that return colors */                                          \
    SYMBOL(strengthen, color(color, number),                                  \
      "the color with its lightness moved from the surface's toward the "     \
      "text's")                                                               \
    SYMBOL_AND_GROUP(interaction, color(color),                               \
      "the color with a reaction to being hovered and pressed")               \
      MEMBER(interaction, hover, number,                                      \
        "how strong the reaction to being hovered is, roughly as a change "   \
        "in lightness")                                                       \
      MEMBER(interaction, press, number,                                      \
        "how strong the reaction to being pressed is, in the same terms - "   \
        "If something is also hovered, the two add up.")                      \
    END_GROUP(interaction, NULL)                                              \
    SYMBOL(ink, color(color),                                                 \
      "the accent as a color for text and icons on the surface")              \
    SYMBOL(wash, color(color),                                                \
      "a fill that is only there while something is hovered or pressed")      \
    /* treatments */                                                          \
    SYMBOL_AND_GROUP(solid, paint(color),                                     \
      "the strongest fill")                                                   \
      MEMBER(solid, text, color(color),                                       \
        "the color of the text on a solid fill")                              \
      MEMBER(solid, white_text_threshold, number,                             \
        "the contrast ratio that an accent needs against white for the text " \
        "on it to be white - Below this, the text is near-black. Either way, "\
        "the accent then moves as far as it takes for the text to be "        \
        "legible.")                                                           \
    END_GROUP(solid, NULL)                                                    \
    SYMBOL_AND_GROUP(soft, paint(color),                                      \
      "a quiet, tinted fill")                                                 \
      MEMBER(soft, text, color(color),                                        \
        "the color of the text on a soft fill")                               \
      MEMBER(soft, strength, number,                                          \
        "how much of the accent is in a soft fill, from 0 to 1")              \
    END_GROUP(soft, NULL)                                                     \
    SYMBOL_AND_GROUP(ghost, paint(color),                                     \
      "no fill until it is hovered, pressed or selected")                     \
      MEMBER(ghost, text, color(color),                                       \
        "the color of the text of something with no fill")                    \
    END_GROUP(ghost, NULL)                                                    \
    SYMBOL(outline, paint(color),                                             \
      "the same as `ghost`, with a border")                                   \
    /* components */                                                          \
    GROUP(button)                                                             \
      /* parts of the button's style */                                       \
      MEMBER(button, accent, color,                                           \
        "the color that the button's look is made from")                      \
      MEMBER(button, look, paint,                                             \
        "the look that is chosen where the button is used")                   \
      MEMBER(button, paint, paint,                                            \
        "what is drawn, which is the look unless a theme adds to it")         \
      MEMBER(button, radius, number,                                          \
        "the corner radius")                                                  \
      MEMBER(button, contents, named_style,                                   \
        "what the contents of the button get")                                \
      /* variants */                                                          \
      MEMBER(button, secondary, named_style,                                  \
        "a button that matters less than a default one")                      \
      MEMBER(button, outlined, named_style,                                   \
        "a button with a border and no fill")                                 \
      MEMBER(button, quiet, named_style,                                      \
        "a button with no fill or border")                                    \
    END_GROUP(button, &alia_style_button_contents)
// clang-format on

// This code uses the above list to create the C declarations for the symbols
// and named groups (e.g., `alia_style_primary`, `alia_style_button_accent`,
// and `alia_style_button_group`).
#define ALIA_STYLE_DECLARE_SYMBOL(name, ...)                                  \
    extern alia_style_symbol const alia_style_##name;
#define ALIA_STYLE_DECLARE_GROUP(group)                                       \
    extern alia_style_group const alia_style_##group##_group;
#define ALIA_STYLE_DECLARE_SYMBOL_AND_GROUP(group, ...)                       \
    ALIA_STYLE_DECLARE_SYMBOL(group)                                          \
    ALIA_STYLE_DECLARE_GROUP(group)
#define ALIA_STYLE_DECLARE_MEMBER(group, name, ...)                           \
    extern alia_style_symbol const alia_style_##group##_##name;
#define ALIA_STYLE_DECLARE_NOTHING(...)
ALIA_STYLE_SYMBOLS(
    ALIA_STYLE_DECLARE_SYMBOL,
    ALIA_STYLE_DECLARE_GROUP,
    ALIA_STYLE_DECLARE_SYMBOL_AND_GROUP,
    ALIA_STYLE_DECLARE_MEMBER,
    ALIA_STYLE_DECLARE_NOTHING)
#undef ALIA_STYLE_DECLARE_SYMBOL
#undef ALIA_STYLE_DECLARE_GROUP
#undef ALIA_STYLE_DECLARE_SYMBOL_AND_GROUP
#undef ALIA_STYLE_DECLARE_MEMBER
#undef ALIA_STYLE_DECLARE_NOTHING

// the group of the symbols that aren't in a named group
extern alia_style_group const alia_style_ungrouped;

// Get one of Alia's groups, or return NULL if `index` is past the last one.
// (A tool can walk the groups by counting up until it gets NULL.)
alia_style_group const*
alia_style_get_group(unsigned index);

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_STYLING_SYMBOLS_H
