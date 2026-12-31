#ifndef ALIA_ABI_UI_STYLING_DECLARATIONS_H
#define ALIA_ABI_UI_STYLING_DECLARATIONS_H

// This file contains the type and enum declarations for the style system.
//
// Alia's style system is essentially a small programming language that
// operates over styling-related values like numbers and colors. At a very
// high level, the language includes:
// - variables (called 'symbols')
//   e.g., `surface` or `button.accent`
// - namespaces (called 'groups')
//   e.g., the `button` in `button.accent`
// - expressions (called 'formulas')
//   e.g., `primary | when(hovered, lighten(0.05))`
// - implicit Boolean parameters (called 'states')
//   e.g., `hovered` or `selected`, which describe the component being styled
// - built-in functions and operators (called 'operations')
//   e.g., `when`, `lighten`, `+`
// - user-definable functions (called 'recipes')
//   e.g., `soft(primary)`, which is one of Alia's default recipes
// - mixins (called 'named styles') - More on this below.
//
// The type system is very simple. There are three kinds of types:
// - the basic value types that formulas operate on - These are limited to
//   floating-point numbers, colors, and 'paints'. (A paint captures the
//   styling of a box or other simple shape - i.e., its fill, gradient, border
//   and text color. Formulas can read and replace these parts.)
// - function types (i.e., recipes) - These operate on value types (e.g.,
//   `soft` is `(color) -> paint`). Functions are NOT first-class values, so
//   recipes can be defined, assigned to symbols, and invoked, but they can't
//   be manipulated programmatically (at least not in the style language).
// - named styles - A named style is essentially a mixin: a mapping of symbols
//   to new definitions (e.g., a `compact` style might supply smaller values
//   for `padding` and `font_size`).
//
// Each symbol is declared once, with one of the above types and a default
// definition. Its type never changes, but nested scopes can give it new
// definitions. The theme defines the outermost scope, and styled components
// define nested scopes according to their nesting within the component tree.
//
// A nested scope is defined relative to its parent by a list of modifications
// (`alia_style_mod`s). A modification can do any of the following:
// - Redefine a symbol (`set(button.accent, danger)`).
// - Include the modifications of a named style (`apply(button.quiet)`).
// - Restore a group's symbols to the theme's definitions (`reset(button)`).
// `&` joins modifications into a list. They're done in order, so if two of
// them redefine the same symbol, the later one wins.
//
// Formulas are always evaluated lazily, within the scope where they are
// needed. Assigning a formula to a symbol captures the formula rather than
// evaluating it, and when it is eventually evaluated, any other symbol
// references in the formula are looked up in the scope where the evaluation
// happens (not where the formula is captured). Altogether, this means that
// redefining `primary` in a card changes everything in the card that's derived
// from `primary`, including what the theme itself derived from it.
//
// Note that there are exceptions to this symbol lookup strategy:
// - In a symbol's own definition, its name refers to the definition that's
//   being replaced (e.g., `set(primary, primary | darken(0.1))`).
// - It's possible to explicitly request evaluation in a different scope
//   (e.g., using `outer`).
//
// The sections below go from the bottom up (values, states, formulas,
// definitions, modifications and styles, then symbols and groups), since C
// needs a struct's type before another struct can hold one.
//
// For more, see "The C ABI" in docs/design/style_model.md.

#include <alia/abi/base/color.h>
#include <alia/abi/base/introspection.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_style_symbol alia_style_symbol;
typedef struct alia_style_group alia_style_group;
typedef struct alia_style alia_style;

// VALUES

// what one of the lists in this header (e.g., `ALIA_STYLE_PARTS`) says about
// an enumerator, for tools
typedef struct alia_style_enum_info
{
    // the name without its prefix (e.g., "FILL")
    char const* name;
    // how it's written in the formula language, or an empty string if it isn't
    char const* spelling;
    char const* description;
} alia_style_enum_info;

// `ALIA_STYLE_TYPES(X)` lists the types of values. Each entry is
// `X(NAME, code, spelling, description)`, where `code` is the type's code in
// `ALIA_STYLE_OPS` (or 0 if formulas don't work with values of the type). A
// paint doesn't fit in an `alia_style_value`, so it's only ever asked for by
// its parts.

// clang-format off
#define ALIA_STYLE_TYPES(X)                                                   \
    X(NUMBER, 'N', "number",                                                  \
      "a number")                                                             \
    X(COLOR, 'C', "color",                                                    \
      "a color, with its opacity")                                            \
    X(PAINT, 'P', "paint",                                                    \
      "everything that is needed to draw a box and what is on it (its "       \
      "fill, text, border, etc.)")                                            \
    X(NAMED, 0, "style",                                                      \
      "a list of definitions, which a symbol of this type (a named style) "   \
      "applies")
// clang-format on

typedef uint8_t alia_style_type;

enum
{
#define ALIA_STYLE_X(NAME, ...) ALIA_STYLE_##NAME,
    ALIA_STYLE_TYPES(ALIA_STYLE_X)
#undef ALIA_STYLE_X
    ALIA_STYLE_TYPE_COUNT
};

// Describe `type`, or return NULL if it's past the end of the list. (A tool
// can walk the list by counting up until it gets NULL.)
alia_style_enum_info const*
alia_style_describe_type(alia_style_type type);

// `ALIA_STYLE_PARTS(X)` lists the parts of a paint that can be asked for (or
// `WHOLE` for a number or a color). Each entry is
// `X(NAME, spelling, description)`, where `spelling` is the function that
// reads the part in the formula language (e.g., `fill_of(p)`). Formulas can
// only read the parts that have a spelling. The others are for drawing.

// clang-format off
#define ALIA_STYLE_PARTS(X)                                                   \
    X(WHOLE, "",                                                              \
      "the whole value, for a number or a color")                             \
    X(FILL, "fill_of",                                                        \
      "the color that represents the fill (the average of a gradient)")       \
    X(FILL_START, "",                                                         \
      "the color where the fill starts")                                      \
    X(FILL_END, "",                                                           \
      "the color where the fill ends")                                        \
    X(BORDER, "border_of",                                                    \
      "the color of the border")                                              \
    X(BORDER_WIDTH, "border_width_of",                                        \
      "the width of the border")                                              \
    X(TEXT, "text_of",                                                        \
      "the color of the text (and of any icons that follow it)")              \
    X(ANGLE, "",                                                              \
      "the angle of a gradient")                                              \
    X(GRADIENT, "",                                                           \
      "1 if the fill is a gradient, and 0 if not")
// clang-format on

typedef uint8_t alia_style_part;

enum
{
#define ALIA_STYLE_X(NAME, ...) ALIA_STYLE_##NAME,
    ALIA_STYLE_PARTS(ALIA_STYLE_X)
#undef ALIA_STYLE_X
    ALIA_STYLE_PART_COUNT
};

// Describe `part`, or return NULL if it's past the end of the list.
alia_style_enum_info const*
alia_style_describe_part(alia_style_part part);

// a number or a color
typedef struct alia_style_value
{
    // whether it's a number or a color (as an `alia_style_type`)
    uint32_t type;
    // the number, or the opacity of the color
    float number;
    alia_oklab color;
} alia_style_value;

// STATES

// a combination of states - The low 16 bits are Alia's, and the rest belong to
// the component (see `alia_style_group`).
typedef uint32_t alia_style_states;

// `ALIA_STYLE_STATES(X)` lists Alia's states. Each entry is
// `X(NAME, bit, spelling, description)`, where `bit` is the position of the
// state's bit, and `spelling` is how it's written in the formula language. The
// bits start at 0 and leave no gaps, so the list can be indexed by them. The
// core tracks the states up to `FOCUS_VISIBLE` from input. The application or
// the component sets the others.

// clang-format off
#define ALIA_STYLE_STATES(X)                                                  \
    X(HOVERED, 0, "hovered",                                                  \
      "the pointer is over it, and nothing else has captured the pointer")    \
    X(PRESSED, 1, "pressed",                                                  \
      "it is being pressed")                                                  \
    X(DRAGGED, 2, "dragged",                                                  \
      "it is being dragged")                                                  \
    X(FOCUSED, 3, "focused",                                                  \
      "it has the keyboard focus")                                            \
    X(FOCUS_VISIBLE, 4, "focus_visible",                                      \
      "it has the focus, and the focus should be shown (because the "         \
      "keyboard was used last)")                                              \
    X(DISABLED, 5, "disabled",                                                \
      "it cannot be used")                                                    \
    X(SELECTED, 6, "selected",                                                \
      "it is the one that is chosen (e.g., a tab or an item in a list)")      \
    X(INVALID, 7, "invalid",                                                  \
      "what it holds is invalid")
// clang-format on

// clang-format off
enum
{
#define ALIA_STYLE_X(NAME, bit, ...) ALIA_STYLE_##NAME = 1u << (bit),
    ALIA_STYLE_STATES(ALIA_STYLE_X)
#undef ALIA_STYLE_X
    // the first of the component's own states - These only count in the
    // formulas of the component's own group. Everywhere else, they're off.
    ALIA_STYLE_OWN_STATE = 1u << 16
};
// clang-format on

// the count of Alia's core states
enum
{
#define ALIA_STYLE_X(NAME, ...) +1
    ALIA_STYLE_STATE_COUNT = 0 ALIA_STYLE_STATES(ALIA_STYLE_X)
#undef ALIA_STYLE_X
};

// Describe the state whose bit is `1u << bit`, or return NULL if `bit` is past
// the end of the list.
alia_style_enum_info const*
alia_style_describe_state(unsigned bit);

// FORMULAS

// A formula is a tree that's written in prefix order, so each step comes
// right before its operands. Since each step says how many operands it has,
// the tree can always be recovered.

// `ALIA_STYLE_OPS(X)` lists the operations. Each entry is
// `X(NAME, spelling, immediate, result, operand types, operand names,
// description)`:
//
// - `spelling` is how the operation is written in the formula language, or
//   an empty string if it has no spelling of its own (e.g., for a symbol or a
//   part, it depends on which one it is).
// - `immediate` is what the step holds besides its operands (an
//   `ALIA_STYLE_IMMEDIATE_*` without its prefix).
// - The types are the codes in `ALIA_STYLE_TYPES` (e.g., `C` for a color) and
//   two more. `A` is any type, and everything that's marked `A` has the same
//   one. `*` is the type of what the step refers to (e.g., a symbol, a
//   recipe's parameter or a part).
// - The number of operand types is the number of operands. A `CALL` is the
//   exception: its operands are the arguments, which depend on the recipe, so
//   none are listed.
// - The operand names are separated by commas. The description refers to the
//   operands by these names.

// clang-format off
#define ALIA_STYLE_OPS(X)                                                     \
    X(NUMBER, "", NUMBER, 'N', "", "",                                        \
      "a constant number")                                                    \
    X(COLOR, "rgb", COLOR, 'C', "", "",                                       \
      "a constant color")                                                     \
    X(SYMBOL, "", SYMBOL, '*', "", "",                                        \
      "the value of a symbol. If this is in a definition of the same "        \
      "symbol, it is the value of the definition that this one replaces.")    \
    X(CALL, "", SYMBOL, '*', "", "",                                          \
      "a call to a recipe, whose operands are the arguments. If this is in "  \
      "a definition of the same recipe, it is a call to the definition that " \
      "this one replaces.")                                                   \
    X(PARAMETER, "", INDEX, '*', "", "",                                      \
      "a parameter of the recipe that this defines")                          \
    X(WORKING, "", NONE, '*', "", "",                                         \
      "what a WHEN is applied to, inside of its third operand")               \
    X(STATE, "", STATE, 'N', "", "",                                          \
      "1 if the component is in a state, and 0 if not")                       \
    X(PART, "", PART, '*', "P", "paint",                                      \
      "a part of a paint")                                                    \
    X(WHEN, "when", NONE, 'A', "ANA", "a, c, b",                              \
      "b if c holds, and a if not")                                           \
    X(OUTER, "outer", NONE, 'A', "A", "x",                                    \
      "x, in the surrounding scope")                                          \
    X(BASE, "base", NONE, 'A', "A", "x",                                      \
      "x, in the base scope")                                                 \
    X(THEME, "theme", NONE, 'A', "A", "x",                                    \
      "x, in the outermost scope")                                            \
    X(DARK_MODE, "dark_mode", NONE, 'A', "A", "x",                            \
      "x, with the mode forced to dark")                                      \
    X(LIGHT_MODE, "light_mode", NONE, 'A', "A", "x",                          \
      "x, with the mode forced to light")                                     \
    X(PAINT, "paint", NONE, 'P', "C", "fill",                                 \
      "a paint with a solid fill and text that's readable on it")             \
    X(WITH_BORDER, "with_border", NONE, 'P', "PC", "paint, color",            \
      "the paint with a border of the color")                                 \
    X(WITH_BORDER_WIDTH, "with_border_width", NONE, 'P', "PN",                \
      "paint, width",                                                         \
      "the paint with a border of the width")                                 \
    X(WITH_GRADIENT, "with_gradient", NONE, 'P', "PCN", "paint, end, angle",  \
      "the paint with its fill as a gradient that ends at end")               \
    X(WITH_TEXT, "with_text", NONE, 'P', "PC", "paint, color",                \
      "the paint with text of the color")                                     \
    X(ADD, "+", NONE, 'N', "NN", "a, b",                                      \
      "a + b")                                                                \
    X(SUBTRACT, "-", NONE, 'N', "NN", "a, b",                                 \
      "a - b")                                                                \
    X(MULTIPLY, "*", NONE, 'N', "NN", "a, b",                                 \
      "a * b")                                                                \
    X(DIVIDE, "/", NONE, 'N', "NN", "a, b",                                   \
      "a / b")                                                                \
    X(POWER, "pow", NONE, 'N', "NN", "a, b",                                  \
      "a to the power of b")                                                  \
    X(MIN, "min", NONE, 'N', "NN", "a, b",                                    \
      "the lesser of a and b")                                                \
    X(MAX, "max", NONE, 'N', "NN", "a, b",                                    \
      "the greater of a and b")                                               \
    X(MIX, "mix", NONE, 'C', "CCN", "a, b, t",                                \
      "a moved toward b by the fraction t")                                   \
    X(TINT, "tint", NONE, 'C', "CCN", "surface, accent, t",                   \
      "the surface colored with the accent, where t is how far to go")        \
    X(OKLCH, "oklch", NONE, 'C', "NNN", "lightness, chroma, hue",             \
      "an opaque color, with the hue in degrees")                             \
    X(CHROMA, "chroma", NONE, 'N', "C", "color",                              \
      "the chroma of the color")                                              \
    X(HUE, "hue", NONE, 'N', "C", "color",                                    \
      "the hue of the color in degrees")                                      \
    X(LIGHTNESS, "lightness", NONE, 'N', "C", "color",                        \
      "the lightness of the color")                                           \
    X(ON, "on", NONE, 'C', "CN", "color, ratio",                              \
      "white if it has the ratio against the color, and a near-black if "     \
      "not")                                                                  \
    X(LIGHTEN, "lighten", NONE, 'C', "CN", "color, amount",                   \
      "the color with its lightness raised by the amount")                    \
    X(DARKEN, "darken", NONE, 'C', "CN", "color, amount",                     \
      "the color with its lightness lowered by the amount")                   \
    X(SET_LIGHTNESS, "set_lightness", NONE, 'C', "CN", "color, lightness",    \
      "the color with its lightness replaced")                                \
    X(SHIFT, "shift", NONE, 'C', "CCCN", "color, from, to, t",                \
      "the color with its lightness moved by t times (the lightness of to "   \
      "- the lightness of from)")                                             \
    X(CONTRAST, "contrast", NONE, 'C', "CCNN",                                \
      "color, against, ratio, floor",                                         \
      "the color with its lightness moved as little as it takes to have "     \
      "the ratio against the other color. If that is out of reach on its "    \
      "side, it stops there if it still has the floor, and crosses over if "  \
      "not.")                                                                 \
    X(AWAY, "away", NONE, 'C', "CCN", "color, from, amount",                  \
      "the color with its lightness moved by the amount, away from the "      \
      "lightness of from")                                                    \
    X(SEPARATE, "separate", NONE, 'C', "CCN", "color, from, distance",        \
      "the color with its lightness at least the distance away from the "     \
      "lightness of from")                                                    \
    X(ALPHA, "alpha", NONE, 'C', "CN", "color, opacity",                      \
      "the color with its opacity replaced")                                  \
    X(SCALE_CHROMA, "scale_chroma", NONE, 'C', "CN", "color, factor",         \
      "the color with its chroma multiplied by the factor")
// clang-format on

typedef uint8_t alia_style_op;

enum
{
#define ALIA_STYLE_OP_X(NAME, ...) ALIA_STYLE_OP_##NAME,
    ALIA_STYLE_OPS(ALIA_STYLE_OP_X)
#undef ALIA_STYLE_OP_X
    ALIA_STYLE_OP_COUNT
};

// the number of operands of each operation (e.g.,
// `ALIA_STYLE_OP_TINT_OPERANDS`)
enum
{
#define ALIA_STYLE_OP_X(NAME, spelling, immediate, result, types, ...)        \
    ALIA_STYLE_OP_##NAME##_OPERANDS = sizeof(types) - 1,
    ALIA_STYLE_OPS(ALIA_STYLE_OP_X)
#undef ALIA_STYLE_OP_X
};

// what a step holds besides its operands
typedef uint8_t alia_style_immediate;

enum
{
    ALIA_STYLE_IMMEDIATE_NONE,
    // `value.number`
    ALIA_STYLE_IMMEDIATE_NUMBER,
    // `value.color`
    ALIA_STYLE_IMMEDIATE_COLOR,
    // `symbol`
    ALIA_STYLE_IMMEDIATE_SYMBOL,
    // `value.index`
    ALIA_STYLE_IMMEDIATE_INDEX,
    // `value.state`
    ALIA_STYLE_IMMEDIATE_STATE,
    // `part`
    ALIA_STYLE_IMMEDIATE_PART
};

// explicit modeling of the info provided by `ALIA_STYLE_OPS` list about each
// op, for tools and checks
typedef struct alia_style_op_info
{
    // the name without its prefix (e.g., "TINT")
    char const* name;
    char const* spelling;
    alia_style_immediate immediate;
    // the type code of the result
    char result;
    uint8_t operand_count;
    // the type codes of the operands
    char const* operand_types;
    char const* operand_names;
    char const* description;
} alia_style_op_info;

// Describe `op`, or return NULL if it's past the end of the list.
alia_style_op_info const*
alia_style_describe_op(alia_style_op op);

// style step flags
enum
{
    // The first operand was written before this, as in `c | lighten(0.1)`.
    // This is only for showing the formula the way that it was written.
    ALIA_STYLE_STEP_PIPED = 1u << 0
};

// `alia_style_step` is one step of a formula.
//
// Note that steps don't have any padding, and fields that aren't used are
// required to be set to zero. This allows formulas to be compared
// byte-for-byte.
//
typedef struct alia_style_step
{
    alia_style_op op;
    // ALIA_STYLE_STEP_* flags
    uint8_t flags;
    // number of operands
    uint8_t operand_count;
    // the part that a `PART` reads
    alia_style_part part;
    // A step without operands can have a value of its own. One with operands
    // never does, so it uses the space for the size of its subtree.
    union
    {
        // the value of a `NUMBER`
        float number;
        // the value of a `COLOR`
        alia_srgba8 color;
        // the state that a `STATE` tests
        alia_style_states state;
        // which parameter a `PARAMETER` is
        uint32_t index;
        // for a step with operands, the number of steps in the tree that
        // starts here (including this one) - This is optional. It lets the
        // core skip operands that it doesn't need without counting their
        // steps. If it's 0, the core counts them itself. Any other value has
        // to be correct. (The macros below always leave it as 0.)
        uint32_t subtree_size;
    } value;
    // what a `SYMBOL` or a `CALL` refers to
    alia_style_symbol const* symbol;
} alia_style_step;

// DEFINITIONS

// `ALIA_STYLE_DEFINITION_KINDS(X)` lists the kinds of definitions. Each entry
// is `X(NAME, spelling, description)`. `FORMULA`, `CONSTANT` and `NESTED` are
// all written with `set`, and what's being set decides which one it is.

// clang-format off
#define ALIA_STYLE_DEFINITION_KINDS(X)                                        \
    X(UNDEFINED, "",                                                          \
      "no definition (e.g., of a named style that is only there to be "       \
      "redefined)")                                                           \
    X(FORMULA, "set",                                                         \
      "a formula")                                                            \
    X(CONSTANT, "set",                                                        \
      "a constant that is only known at run time")                            \
    X(NESTED, "set",                                                          \
      "a list of definitions, for a named style")                             \
    X(RESET, "reset",                                                         \
      "the definition that the theme has, whatever has replaced it since. "   \
      "Only a modification in a style can have this.")                        \
    X(APPLY, "apply",                                                         \
      "everything that the modification's symbol, which is a named style, "   \
      "does where the style is entered. If this is in a definition of the "   \
      "same named style, it is everything that the definition that this one " \
      "replaces does. Only a modification in a style can have this.")
// clang-format on

typedef uint32_t alia_style_definition_kind;

enum
{
#define ALIA_STYLE_X(NAME, ...) ALIA_STYLE_##NAME,
    ALIA_STYLE_DEFINITION_KINDS(ALIA_STYLE_X)
#undef ALIA_STYLE_X
    ALIA_STYLE_DEFINITION_KIND_COUNT
};

// Describe `kind`, or return NULL if it's past the end of the list.
alia_style_enum_info const*
alia_style_describe_definition_kind(alia_style_definition_kind kind);

typedef struct alia_style_definition
{
    // ALIA_STYLE_UNDEFINED, ALIA_STYLE_FORMULA, etc.
    alia_style_definition_kind kind;
    // number of steps, for a formula
    uint32_t step_count;
    union
    {
        // the steps of a formula
        alia_style_step const* steps;
        // the style that a `NESTED` definition holds
        alia_style const* style;
    } data;
    // the value of a `CONSTANT`
    alia_style_value constant;
} alia_style_definition;

enum
{
    // Popups that are declared inside of the style's scope keep the value that
    // this gives its symbol, which has to be a number or a color.
    ALIA_STYLE_MOD_IS_CARRIED = 1u << 0
};

// a modification in a style
typedef struct alia_style_mod
{
    // the symbol that's redefined, or the named style that's applied
    alia_style_symbol const* symbol;
    // the group whose symbols a `RESET` restores, if there's no symbol
    alia_style_group const* group;
    alia_style_definition definition;
    // ALIA_STYLE_MOD_* flags
    uint32_t flags;
    // where this was written - This isn't compared.
    alia_substrate_site site;
} alia_style_mod;

enum
{
    // Applying this makes a base scope.
    ALIA_STYLE_IS_BASE = 1u << 0
};

// `alia_style` is a list of modifications that redefine symbols, as a theme,
// an override or the definition of a named style.
struct alia_style
{
    alia_style_mod const* mods;
    uint32_t mod_count;
    // ALIA_STYLE_IS_* flags
    uint32_t flags;
};

// SYMBOLS

#define ALIA_STYLE_MAX_PARAMETERS 4

// Declarations are static. The core keeps pointers to groups, symbols and the
// formulas of their defaults, so a library that declares any has to stay
// loaded for as long as there's a UI.

// `alia_style_group` is a static declaration of the symbols that belong
// together. A component's declaration is the group of its fields, its variants
// and its own states.
struct alia_style_group
{
    alia_module const* module;
    // what comes before the dot in the names of its symbols, or null if their
    // names don't have a dot (e.g., `primary`)
    char const* name;
    alia_style_symbol const* const* symbols;
    uint32_t symbol_count;
    // the named style that says what the component's contents get, or null if
    // it has no contents - Its numbers and colors are worked out in the
    // component's own scope, in its current states, and set as constants.
    // Anything else in it is set as it is.
    alia_style_symbol const* contents;
    uint32_t state_count;
    // the names of the component's own states, starting with the one for
    // `ALIA_STYLE_OWN_STATE`
    char const* const* state_names;
};

// where the core keeps a symbol's index - This has to be zero-initialized, and
// only the core writes to it.
typedef struct alia_style_symbol_slot
{
    uint32_t index;
} alia_style_symbol_slot;

enum
{
    // This number affects the layout, so a fade that only blends the paint
    // doesn't blend it.
    ALIA_STYLE_SYMBOL_AFFECTS_LAYOUT = 1u << 0
};

// Get the description to store in a symbol. `text` is a string that says what
// the symbol is for.
//
// Only tools use this, so it's null without the development features. Symbols
// are static data that point directly to their descriptions, so the linker
// would never be able to remove the text. (The other descriptions in this
// header don't need this. If a program never calls the functions that return
// them, the linker can leave them out.)
//
#if ALIA_DEVELOPMENT
#define ALIA_STYLE_DESCRIPTION(text) (text)
#else
#define ALIA_STYLE_DESCRIPTION(text) NULL
#endif

// `alia_style_symbol` is a static declaration of a value, a recipe or a
// named style.
struct alia_style_symbol
{
    alia_style_symbol_slot* slot;
    alia_style_group const* group;
    // the name within the group, or null for the symbol that's named after it
    char const* name;
    // what it's for, or null - Set this with `ALIA_STYLE_DESCRIPTION`.
    char const* description;
    alia_style_type type;
    // ALIA_STYLE_SYMBOL_* flags
    uint8_t flags;
    // This isn't 0 if the symbol is a recipe.
    uint8_t parameter_count;
    alia_style_type parameter_types[ALIA_STYLE_MAX_PARAMETERS];
    // the default definition
    alia_style_definition definition;
    alia_substrate_site site;
};

// WRITING FORMULAS IN C
//
// Each of these expands to its own step and then the steps of its operands.
// `name` is the operation without its prefix (e.g., `LIGHTEN`), and `symbol_`
// is a symbol rather than its address. `ALIA_STYLE_DO_n` is for an operation
// with `n` operands, and it's a compile error to use the wrong one.

// clang-format off
#define ALIA_STYLE_NUM(x)                                                     \
    {.op = ALIA_STYLE_OP_NUMBER, .value = {.number = (x)}}
#define ALIA_STYLE_RGB(r_, g_, b_)                                            \
    {.op = ALIA_STYLE_OP_COLOR, .value = {.color = {(r_), (g_), (b_), 255}}}
#define ALIA_STYLE_SYM(symbol_)                                               \
    {.op = ALIA_STYLE_OP_SYMBOL, .symbol = &(symbol_)}
#define ALIA_STYLE_PARAM(i)                                                   \
    {.op = ALIA_STYLE_OP_PARAMETER, .value = {.index = (i)}}
#define ALIA_STYLE_IN_STATE(bit)                                              \
    {.op = ALIA_STYLE_OP_STATE, .value = {.state = (bit)}}
#define ALIA_STYLE_WORKING                                                    \
    {.op = ALIA_STYLE_OP_WORKING}
#define ALIA_STYLE_PART_OF(part_, a)                                          \
    {.op = ALIA_STYLE_OP_PART, .operand_count = 1,                            \
     .part = ALIA_STYLE_##part_}, a
// Give `n`, after checking that it's the number of operands of `name`. A
// mismatch is a compile error (an array of negative size).
#define ALIA_STYLE_CHECKED_COUNT(name, n)                                     \
    ((n) + 0 * sizeof(char[ALIA_STYLE_OP_##name##_OPERANDS == (n) ? 1 : -1]))
#define ALIA_STYLE_DO_0(name)                                                 \
    {.op = ALIA_STYLE_OP_##name,                                              \
     .operand_count = ALIA_STYLE_CHECKED_COUNT(name, 0)}
#define ALIA_STYLE_DO_1(name, a)                                              \
    {.op = ALIA_STYLE_OP_##name,                                              \
     .operand_count = ALIA_STYLE_CHECKED_COUNT(name, 1)}, a
#define ALIA_STYLE_DO_2(name, a, b)                                           \
    {.op = ALIA_STYLE_OP_##name,                                              \
     .operand_count = ALIA_STYLE_CHECKED_COUNT(name, 2)}, a, b
#define ALIA_STYLE_DO_3(name, a, b, c)                                        \
    {.op = ALIA_STYLE_OP_##name,                                              \
     .operand_count = ALIA_STYLE_CHECKED_COUNT(name, 3)}, a, b, c
#define ALIA_STYLE_DO_4(name, a, b, c, d)                                     \
    {.op = ALIA_STYLE_OP_##name,                                              \
     .operand_count = ALIA_STYLE_CHECKED_COUNT(name, 4)}, a, b, c, d
#define ALIA_STYLE_CALL_1(symbol_, a)                                         \
    {.op = ALIA_STYLE_OP_CALL, .operand_count = 1, .symbol = &(symbol_)}, a
#define ALIA_STYLE_CALL_2(symbol_, a, b)                                      \
    {.op = ALIA_STYLE_OP_CALL, .operand_count = 2, .symbol = &(symbol_)}, a, b
#define ALIA_STYLE_CALL_3(symbol_, a, b, c)                                   \
    {.op = ALIA_STYLE_OP_CALL, .operand_count = 3, .symbol = &(symbol_)},     \
    a, b, c
#define ALIA_STYLE_CALL_4(symbol_, a, b, c, d)                                \
    {.op = ALIA_STYLE_OP_CALL, .operand_count = 4, .symbol = &(symbol_)},     \
    a, b, c, d
// clang-format on

// Make the definition for a formula that's a static array of steps.
#define ALIA_STYLE_FORMULA_OF(steps_)                                         \
    {                                                                         \
        .kind = ALIA_STYLE_FORMULA,                                           \
        .step_count = (uint32_t) (sizeof(steps_) / sizeof((steps_)[0])),      \
        .data = {.steps = (steps_)}                                           \
    }

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_STYLING_DECLARATIONS_H
