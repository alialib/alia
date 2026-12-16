# Styling: Goals and Vocabulary

Status: proposal. The goals under "Decisions" are settled. Everything under
"Proposals" is unbuilt.

This covers what the style system is for, how it's judged and the vocabulary
(roles, treatments and contexts) that Alia would ship with. The mechanism is
in [style_model.md](style_model.md). What the code does today is in
[style_environment.md](style_environment.md) (palettes, vars and seeds) and
[resolved_styles.md](resolved_styles.md) (resolution and caching). Terms are
in [glossary.md](glossary.md).

## Decisions

### Goals

- **A developer can build a good-looking UI without a designer**, while
  thinking mainly about the UI's structure and logic. Nested panels are
  visually distinct, buttons have consistent colors, and light and dark modes
  both work, without the developer choosing a color.
- **Light and dark can each be tuned.** They work by default, and a theme can
  still adjust anything in one mode only.
- **There are a handful of built-in themes to pick from.**
- **There are obvious knobs for adjusting the result, at several levels of
  granularity** (see "Where to make a change").
- **Custom components have obvious places to get colors and obvious ways to
  adjust them**, so that a custom component looks good and sits well with the
  surrounding theme.
- **A custom component can be promoted to the same standing as a built-in
  one**: reusable, themed, overridable and visible to the tooling. (This is "No
  privileged access" in [principles.md](principles.md), applied to styling.)
- **All of this is fast and can be inspected in low-level terms.** A developer
  can see where any value on the screen came from.
- **Themes can change while the application runs**, including continuously
  (e.g., an accent slider), without a special path. Baking is optional.
- **A theme covers more than color**: shape, spacing, type, depth and motion
  as well.
- **A designer isn't required, but the architecture must support one.** A
  designer goes through the same system, building color programs in a tool
  rather than in code. That may take layers on top of the core, but not a
  different core.
- **Other design systems are a test of expressiveness.** A theme should be
  able to express Material's look, for example. Alia doesn't have to ship such
  themes.

### How the system is judged

- **Its weight is judged against a complete set of components** (what a web
  framework's component library offers), not the handful of widgets that
  exist now. So costs paid per component matter more than fixed costs.
- **Deriving colors relative to the palette is what serves the developer
  without a designer.** A designer picks absolute colors. A developer says
  "like the primary, but quieter, and fading toward the surface when
  disabled". Light and dark modes and nested panels fall out of the same
  derivations.
- **Color programs are data, not callbacks.** A function pointer would be
  opaque to the inspector, awkward for bindings and pure only on trust. A
  program can be inspected, serialized, cached against the environment and
  emitted by a designer's tool. That's the reason for a bytecode VM in a
  library at this level.
- **Users supply colors, not formulas.** Alia ships the formulas, and giving a
  color replaces one of them. So the quality of the default formulas is the
  main risk. They should be fitted to proven systems and tested with many
  palettes that weren't chosen for them.

## Rejected

- **A hand cursor over buttons and other controls.** Controls keep the normal
  arrow (`ALIA_CURSOR_DEFAULT`), as they do in desktop toolkits. The hand
  (`ALIA_CURSOR_HAND`, see "The native layer" in
  [display_lists.md](display_lists.md)) is for links.
- **Making resolved styles the whole normative interface, with color programs
  as one replaceable producer.** With promotion and inspection as goals,
  programs are part of the model. What survives is that the resolver may be
  optional at run time (see "Baking" in
  [style_model.md](style_model.md)).

## Proposals

### Where to make a change

Every row is the same operation (redefining a node for a scope), so this is a
guide and not a set of mechanisms. It runs from the widest effect to the
narrowest:

| To change | Edit | Example |
| --------- | ---- | ------- |
| the whole UI's character | a setting or a role, in the theme | rounder corners, a different accent |
| how one treatment looks everywhere | the treatment, in the theme | quieter soft fills |
| every instance of a kind of component | a field of the component, in the theme | all buttons have a border |
| a kind of region, wherever it occurs | the context, in the theme | raised panels are tinted |
| one region | an unnamed edit around it | a danger zone in a settings page |
| one widget | an edit passed to the call | a button without a border |

- **Documentation should present these in this order**, and each should be
  usable without understanding the ones below it.

### Roles

| Role | Use |
| ---- | --- |
| `base` | the color that a region's surfaces start from |
| `peak` | what surfaces approach as elevation increases |
| `surface` | what the current panel is made of |
| `well` | recessed areas (e.g., text fields) |
| `neutral` | controls without an accent (e.g., tracks and thumbs) |
| `text`, `text.muted` | text and icons |
| `border`, `border.strong` | dividing lines, and the edges that identify controls |
| `primary` | the main accent |
| `secondary`, `tertiary` | more accents, with no set meaning |
| `danger` | destructive actions and errors |
| `focus` | focus indicators |

- **Each role has a default formula**, so a palette is whatever evaluating
  them gives in a scope. A partial palette is a set of edits.
- **Formulas should read `surface` by default.** `base` is for things that
  should look the same on every panel.
- **Any module can declare roles**, with default formulas (e.g., a development
  tool's colors for its kinds of passes). This replaces the fixed range of
  palette slots for applications.
- **`warning` and `success` are left out for now.** An application can declare
  them.

### Elevation

- **`elevation` is a number, and `raised` adds one to it.** The surface
  approaches `peak` by a fraction that falls off with each level:

  ```cpp
  surface = mix(base, peak, 1 - pow(0.6, elevation))
  ```

  So nesting needs no maximum, and no fixed set of raised colors. Fractions
  work too.
- **Roles that are derived from `surface` follow it** (`well`, `border` and
  `text.muted`), while `primary` and `text` don't, unless a theme's formulas
  say so.
- **Deeper levels get hard to tell apart**, so panels need borders as well.
- **A region with a new `base` starts over at an elevation of 0**: an inverse
  section, or a callout whose `base` is `outer(soft(danger).fill)`.
- **It's standard vocabulary** so that panels, popups and dialogs that were
  written separately agree with each other.

### Treatments

- **A treatment is a named recipe for using color for a purpose, including its
  states.** It produces a *paint*: a fill, a border and a content color.
- **The standard set**, which any module can add to:

  | Treatment | Use |
  | --------- | --- |
  | `solid(accent)` | the strongest fill (e.g., the default button, a checked box) |
  | `soft(accent)` | a quiet tinted fill (e.g., a selected row) |
  | `outline(accent)` | a border with no fill |
  | `ghost(accent)` | nothing until it's hovered |
  | `ink(accent)` | accent-colored text and icons |
  | `field` | things that hold input (e.g., text fields, an empty checkbox) |
  | `track`, `thumb` | the parts of sliders, scrollbars and toggles |
  | `panel` | a surface with its border |
  | `halo` | the highlight around small controls |

- **Custom components reach for treatments first**, roles second and
  immediate colors last. Today, widgets repeat idioms from raw operations (the
  checkbox writes the same disabled fade four times).
- **`solid(primary)` and `ink(primary)` are separate nodes on purpose.** They
  both follow the accent, but a button's fill and a link's text can then be
  tuned separately.
- **Contrast is checked here**, on what components draw, rather than on the
  roles.

### Other nodes

- shape (`small`, `medium` and `full`, all from `roundness`), a spacing scale,
  type (`title`, `heading`, `body`, `label`, `caption` and `code`), depth,
  motion (`fast` and `normal`) and possibly `density`

### Pasted palettes

- **Colors that are given are exact at an elevation of 0.** Roles are guessed
  when they aren't known, as `alia_palette_spec_guess_roles` does now.
- **A role that's normally derived (e.g., `well`) is stored as a difference
  from its formula**, so that it keeps following the surface.
- **Accents keep their hue in the other mode**, and their lightness is
  adjusted.
- **Problems with legibility are reported**, as completion does now.

### Formulas that don't depend on the mode

- **The default formulas shouldn't need separate values for light and dark.**
  Five vars do today (`MATCH_STEP`, `INVERSE_STEP`, `MATCH_CHROMA`,
  `INVERSE_CHROMA` and `DARK_L`). A default with two values is two things to
  tune, and a theme has to set both.
- **The direction is already independent of the mode**, since the steps go
  from the surface toward the text. Only the magnitudes differ.
- **Lightness steps could become contrast targets against the surface.** This
  would also guarantee legibility, which the goals want.
- **Chroma could be a fraction of the gamut at that lightness and hue** (the
  OKHSL direction).

## Open questions

- Are these the right roles and treatments? The first test is a mock-up with
  real palettes (see "Migration" in [style_model.md](style_model.md)).
- How do sunken areas work? A negative elevation could approach a `floor`
  color, but does something raised inside of one return to `base`?
- How do `secondary`, `tertiary` and a longer series of colors (e.g., for
  charts) relate?
- Is `neutral` the only source for tracks and thumbs, or do they need roles?
- What are the built-in themes?
