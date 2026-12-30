// The default definitions of Alia's own style symbols, which are listed in
// `alia/abi/ui/styling/symbols.h`.
//
// The first part of this file has the definitions. The rest generates the
// symbols and their groups from the list.

#include <alia/impl/ui/styling/symbols.hpp>

#include <iterator>

namespace alia { namespace style { namespace {

// the steps of the formula that a lambda of type `F` returns
template<class Type, class F>
inline constexpr auto static_steps = steps_of<Type>(F{});

// Get the definition for the formula that `F` (a lambda with no captures)
// returns. `Type` is the type of the symbol that it's for.
template<class Type, class F>
consteval alia_style_definition
formula_definition(F)
{
    return {
        .kind = ALIA_STYLE_FORMULA,
        .step_count = uint32_t(static_steps<Type, F>.size()),
        .data = {.steps = static_steps<Type, F>.data()}};
}

// a definition and where it was written
struct default_definition
{
    alia_style_definition definition;
    alia_substrate_site site;
};

// `DEFINE(name, formula)` defines a symbol whose value is a number, a color or
// a paint.
//
// `DEFINE_RECIPE(name, parameters, formula)` defines a recipe.
//
// `name` is the symbol's name in C without its prefix (e.g., `button_accent`).
// The formula has to have the type that the list gives the symbol, and every
// symbol in the list needs a definition here. Otherwise, this doesn't compile.
//
#define DEFINE_RECIPE(name, parameters, ...)                                  \
    constexpr default_definition name##_default                               \
        = {formula_definition<detail::name##_type>([] parameters -> expr {    \
               return __VA_ARGS__;                                            \
           }),                                                                \
           ALIA_SITE(nullptr)};
#define DEFINE(name, ...) DEFINE_RECIPE(name, (), __VA_ARGS__)

// SETTINGS

DEFINE(dark, 0)
DEFINE(roundness, 0.5)

// These come from WCAG. Its AA level asks for 4.5 for normal text and 3 for
// large text. Its AAA level asks for 7 and 4.5. The minimum is about the same
// fraction of `legibility` as in both of those pairs, so a theme can ask for
// more contrast everywhere by only setting `legibility`.
DEFINE(legibility, 4.5)
DEFINE(legibility_minimum, legibility * 2 / 3)

// ROLES

DEFINE(primary, oklch(0.48, 0.17, 258))
DEFINE(danger, oklch(0.49, 0.2, 25))

// The background and the text have a hint of the primary color's hue.
DEFINE(
    surface,
    oklch(0.94, min(chroma(primary) * 0.06, 0.012), hue(primary))
        | when(dark, set_lightness(0.11)))
DEFINE(
    text,
    oklch(0.15, min(chroma(primary) * 0.12, 0.02), hue(primary))
        | when(dark, set_lightness(0.92)))

DEFINE(
    text_muted,
    mix(surface, text, 0.66)
        | contrast(surface, legibility, legibility.minimum))
DEFINE(disabled_text, mix(surface, text, 0.45))
DEFINE(border, mix(surface, text, 0.14))
DEFINE(
    border_strong,
    mix(surface, text, 0.4) | contrast(surface, 3, legibility.minimum))

// SHAPES

DEFINE(shape_small, roundness * 12)

// RECIPES THAT RETURN COLORS

DEFINE_RECIPE(
    strengthen, (expr c, expr amount), c | shift(surface, text, amount))
DEFINE_RECIPE(
    interaction,
    (expr c),
    c | when(hovered, strengthen(interaction.hover))
        | when(pressed, strengthen(interaction.press)))
// `solid` uses these too. There, they're simply changes in lightness. Here,
// they're fractions of the difference in lightness between the surface and the
// text, so the changes are a bit smaller.
DEFINE(interaction_hover, 0.05)
DEFINE(interaction_press, 0.1)
DEFINE_RECIPE(
    ink,
    (expr accent),
    accent | contrast(surface, legibility, legibility.minimum))
DEFINE_RECIPE(
    wash,
    (expr accent),
    none | when(hovered, tint(surface, accent, 0.1))
        | when(pressed, tint(surface, accent, 0.18))
        | contrast(ghost.text(accent), legibility, legibility.minimum)
        | when(disabled, none))

// TREATMENTS
//
// Each of these chooses the color of its text first, and then limits its fill
// so that the text stays legible on it in every state. So the text never has
// to change when something is hovered or pressed.
//
// `ghost` and `outline` are looks for something that's off (or that can't be
// on), so they also say what it looks like when it's selected. `solid` and
// `soft` are looks for something that's already on, so they don't.
//

// The fill is first moved far enough away from the surface to be seen.
DEFINE_RECIPE(
    solid,
    (expr accent),
    paint(
        accent | contrast(surface, 1.5, legibility.minimum)
            | contrast(solid.text(accent), legibility, legibility.minimum)
            | when(hovered, away(solid.text(accent), interaction.hover))
            | when(pressed, away(solid.text(accent), interaction.press))
            | when(disabled, mix(surface, text, 0.1)),
        solid.text(accent) | when(disabled, disabled_text)))
DEFINE_RECIPE(
    solid_text, (expr accent), on(accent, solid.white_text_threshold))

// This is a matter of taste, since the fill moves until the text is legible
// either way. White text and near-black text are about equally legible on a
// color that has a ratio of 4.5 against white. A lower threshold favors white
// text, and some fills have to get darker for it. 1 means that the text is
// always white. A higher threshold favors near-black text, and some fills have
// to get lighter for it.
DEFINE(solid_white_text_threshold, 3)

// Hovering moves the fill toward the text, so the text starts out with a bit
// more contrast than it needs. (The same goes for `ghost`.)
DEFINE_RECIPE(
    soft,
    (expr accent),
    paint(
        tint(surface, accent, soft.strength) | interaction
            | contrast(soft.text(accent), legibility, legibility.minimum)
            | when(disabled, mix(surface, text, 0.06)),
        soft.text(accent) | when(disabled, disabled_text)))
DEFINE_RECIPE(
    soft_text,
    (expr accent),
    mix(accent, text, 0.35)
        | contrast(
            tint(surface, accent, soft.strength),
            legibility + 1,
            legibility.minimum))
DEFINE(soft_strength, 0.18)

DEFINE_RECIPE(
    ghost,
    (expr accent),
    paint(wash(accent), ghost.text(accent) | when(disabled, disabled_text))
        | when(selected, soft(accent)))
DEFINE_RECIPE(
    ghost_text,
    (expr accent),
    ink(accent) | contrast(surface, legibility + 1, legibility.minimum))

DEFINE_RECIPE(
    outline,
    (expr accent),
    ghost(accent)
        | with_border(
            accent | contrast(surface, 3, legibility.minimum)
            | when(disabled, border)))

// BUTTON

DEFINE(button_accent, primary)
DEFINE(button_look, solid(button.accent))
DEFINE(button_paint, button.look)
DEFINE(button_radius, shape.small)

// `DEFINE_STYLE(name, ...)` defines a named style as a list of modifications.
// `SET(name, formula)` is a modification that redefines a symbol. (Both take
// names in the same form as `DEFINE`.)
#define SET(name, ...)                                                        \
    alia_style_mod                                                            \
    {                                                                         \
        .symbol = &alia_style_##name,                                         \
        .definition = formula_definition<detail::name##_type>([]() -> expr {  \
            return __VA_ARGS__;                                               \
        }),                                                                   \
        .site = ALIA_SITE(nullptr)                                            \
    }
#define DEFINE_STYLE(name, ...)                                               \
    constexpr alia_style_mod name##_mods[] = {__VA_ARGS__};                   \
    constexpr alia_style name##_style = {                                     \
        .mods = name##_mods, .mod_count = uint32_t(std::size(name##_mods))};  \
    constexpr default_definition name##_default                               \
        = {{.kind = ALIA_STYLE_NESTED, .data = {.style = &name##_style}},     \
           ALIA_SITE(nullptr)};

// To what's inside of a button, the button's fill is the surface.
DEFINE_STYLE(
    button_contents,
    SET(surface, fill_of(button.paint)),
    SET(text, text_of(button.paint)))

// A variant only sets the look, so it can be combined with any accent.
DEFINE_STYLE(button_secondary, SET(button_look, soft(button.accent)))
DEFINE_STYLE(button_outlined, SET(button_look, outline(button.accent)))
DEFINE_STYLE(button_quiet, SET(button_look, ghost(button.accent)))

// THE SYMBOLS

// Everything from here on is generated from the list.

// `declared_type<T>` provides the parts of a symbol's declaration that depend
// on its type. `T` is the type as it's written in the list.
template<class T>
struct declared_type
{
    static constexpr alia_style_type type = T::type;
    static constexpr uint8_t parameter_count = 0;

    // Get the type of a parameter. (This is 0 if there's no such parameter.)
    static constexpr alia_style_type
    parameter(unsigned)
    {
        return 0;
    }
};
template<>
struct declared_type<named_style>
{
    static constexpr alia_style_type type = ALIA_STYLE_NAMED;
    static constexpr uint8_t parameter_count = 0;

    static constexpr alia_style_type
    parameter(unsigned)
    {
        return 0;
    }
};
template<class R, class... P>
struct declared_type<R(P...)>
{
    static_assert(sizeof...(P) <= ALIA_STYLE_MAX_PARAMETERS);

    static constexpr alia_style_type type = R::type;
    static constexpr uint8_t parameter_count = sizeof...(P);

    static constexpr alia_style_type
    parameter(unsigned index)
    {
        alia_style_type const types[] = {P::type...};
        return index < sizeof...(P) ? types[index] : alia_style_type(0);
    }
};

}}} // namespace alia::style

extern "C" {

#define NOTHING(...)

// (This doesn't use a function to make the symbols, because MSVC can't return
// the definition of a named style from a function at compile time.)
#define SYMBOL_IN(id, group_, name_, description_)                            \
    using id##_type                                                           \
        = alia::style::declared_type<alia::style::detail::id##_type>;         \
    static alia_style_symbol_slot id##_slot;                                  \
    constinit alia_style_symbol const alia_style_##id = {                     \
        .slot = &id##_slot,                                                   \
        .group = group_,                                                      \
        .name = name_,                                                        \
        .description = ALIA_STYLE_DESCRIPTION(description_),                  \
        .type = id##_type::type,                                              \
        .parameter_count = id##_type::parameter_count,                        \
        .parameter_types                                                      \
        = {id##_type::parameter(0),                                           \
           id##_type::parameter(1),                                           \
           id##_type::parameter(2),                                           \
           id##_type::parameter(3)},                                          \
        .definition = alia::style::id##_default.definition,                   \
        .site = alia::style::id##_default.site};
#define SYMBOL(name, type, description)                                       \
    SYMBOL_IN(name, &alia_style_ungrouped, #name, description)
#define SYMBOL_AND_GROUP(group, type, description)                            \
    SYMBOL_IN(group, &alia_style_##group##_group, nullptr, description)
#define MEMBER(group, name, type, description)                                \
    SYMBOL_IN(group##_##name, &alia_style_##group##_group, #name, description)
ALIA_STYLE_SYMBOLS(SYMBOL, NOTHING, SYMBOL_AND_GROUP, MEMBER, NOTHING)
#undef SYMBOL_IN
#undef SYMBOL
#undef SYMBOL_AND_GROUP
#undef MEMBER

// THE GROUPS

#define SYMBOL(name, type, description) &alia_style_##name,

// This makes an array of the symbols in each named group, and then the group.
#define GROUP(group)                                                          \
    static alia_style_symbol const* const group##_group_symbols[] = {
#define SYMBOL_AND_GROUP(group, type, description)                            \
    GROUP(group) SYMBOL(group, type, description)
#define MEMBER(group, name, type, description) &alia_style_##group##_##name,
#define END_GROUP(group, contents_)                                           \
    }                                                                         \
    ;                                                                         \
    constinit alia_style_group const alia_style_##group##_group               \
        = {.module = &alia_core_module,                                       \
           .name = #group,                                                    \
           .symbols = group##_group_symbols,                                  \
           .symbol_count = uint32_t(std::size(group##_group_symbols)),        \
           .contents = contents_};
ALIA_STYLE_SYMBOLS(NOTHING, GROUP, SYMBOL_AND_GROUP, MEMBER, END_GROUP)
#undef GROUP
#undef SYMBOL_AND_GROUP
#undef MEMBER
#undef END_GROUP

static alia_style_symbol const* const ungrouped_symbols[]
    = {ALIA_STYLE_SYMBOLS(SYMBOL, NOTHING, NOTHING, NOTHING, NOTHING)};
#undef SYMBOL
constinit alia_style_group const alia_style_ungrouped
    = {.module = &alia_core_module,
       .symbols = ungrouped_symbols,
       .symbol_count = uint32_t(std::size(ungrouped_symbols))};

alia_style_group const*
alia_style_get_group(unsigned index)
{
#define END_GROUP(group, contents) &alia_style_##group##_group,
    static alia_style_group const* const groups[]
        = {&alia_style_ungrouped,
           ALIA_STYLE_SYMBOLS(NOTHING, NOTHING, NOTHING, NOTHING, END_GROUP)};
#undef END_GROUP
    return index < std::size(groups) ? groups[index] : nullptr;
}

} // extern "C"
