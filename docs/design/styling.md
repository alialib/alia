# Styling: Goals and Vocabulary

Status: proposal. The goals under "Decisions" are settled. Everything under
"Proposals" is unbuilt.

This covers what the style system is for, how it's judged and the vocabulary
(roles, treatments and named styles) that Alia would ship with. The mechanism
is in [style_model.md](style_model.md). What the code does today is in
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

Every row is the same operation (redefining a symbol for a scope), so this is a
guide and not a set of mechanisms. It runs from the widest effect to the
narrowest:

| To change | Where | Example |
| --------- | ----- | ------- |
| the whole UI's character | a setting or a role, in the theme | rounder corners, a different accent |
| how one treatment looks everywhere | the treatment's recipe or a setting that it reads, in the theme | quieter soft fills |
| every instance of a kind of component | the component's paint or another field, in the theme | all buttons have a border |
| one variant of a component | the variant's named style, in the theme | quiet buttons have a border |
| a kind of region, wherever it occurs | its named style, in the theme | raised panels are tinted |
| one region | an inline override around it | a danger zone in a settings page |
| one widget | an inline override in the call | a button without a border |

- **Documentation should present these in this order**, and each should be
  usable without understanding the ones below it.
- **A row doesn't reach what a row below it has overridden.** A theme's border
  on all buttons misses a button whose paint is set in the call. That's why
  call sites set a button's look instead, which the theme's border adds to (see
  "Looks and variants" in [style_model.md](style_model.md)).

### Roles

| Role | Use |
| ---- | --- |
| `surface` | what the current panel is made of |
| `peak` | what surfaces approach as elevation increases |
| `well` | recessed areas (e.g., text fields) |
| `neutral` | controls without an accent (e.g., tracks and thumbs) |
| `text`, `text.muted` | text and icons |
| `border`, `border.strong` | dividing lines, and the edges that identify controls |
| `primary` | the main accent |
| `secondary`, `tertiary` | more accents, with no set meaning |
| `danger` | destructive actions and errors |
| `focus` | focus indicators |

- **Each role has a default formula**, so a palette is whatever evaluating them
  gives in a scope. A partial palette is a set of overrides.
- **Formulas should read `surface` by default.** `base(surface)` is for things
  that should look the same on every panel (see "Bases and the mode").
- **Any module can declare roles**, with default formulas (e.g., a development
  tool's colors for its kinds of passes). This replaces the fixed range of
  palette slots for applications.
- **`warning` and `success` are left out for now.** An application can declare
  them.

### Bases and the mode

The mechanism is under "Base scopes" in [style_model.md](style_model.md).

- **A base is where a background, a text color and a mode are set up
  together**: the whole UI, a dark sidebar or an inverse section. Anywhere
  inside it, `base(surface)` and `base(text)` give those two colors, whatever
  panel or button the formula is evaluated in.
- **`dark` is the mode of the base.** It's stated where the base is made and
  inherited from there. It's never worked out from a color.
- **A theme defines both modes**, as definitions that read `dark` (see
  "Modes" in [style_model.md](style_model.md)). A palette that only has one
  mode gets the other from the default formulas. So the colors of either mode
  can be asked for at any time (e.g., `theme(dark_mode(text))`).
- **What reads it**: the default `surface` and `text` of the whole UI, a
  theme's choices for each mode (e.g., an accent's tone, or how strong shadows
  are) and an application's content that has two versions (e.g., logos and
  chart colors).
- **Those follow the base, not the application's setting.** A link in a dark
  tooltip in a light application gets the theme's accent for dark mode. (This
  is what Material's `inverse-surface` and `inverse-primary` are for.)
- **`inverse` is a standard named style** for a base of the other mode (e.g.,
  tooltips and toasts). It takes the theme's surface and text for that mode.
- **A dark sidebar in a light application is the theme's dark mode** for that
  part of the UI, unless it's given colors of its own.
- **Popups start from the base**, so a menu looks the same wherever it's
  opened from within one, except that it's one step above the panel that it's
  opened from. A popup can be made to follow the place where it's
  declared instead.

### Elevation

- **`elevation` is a number, and `raised` adds one to it.** It also moves the
  surface toward `peak`, by a step that shrinks with each level:

  ```cpp
  peak = base(surface) | lighten(0.1) | separate(base(surface), 0.05)
  lift(c, n, k) = c | shift(base(surface), peak,
                            pow(0.6, n) - pow(0.6, n + k))
  raise(k) = set(surface, outer(surface) | lift(outer(elevation), k))
                 & set(elevation, outer(elevation) + k)
  raised = raise(1)
  ```

  So nesting needs no maximum, and no fixed set of raised colors. Fractions
  work too. `lift` is a recipe, so a theme can change what raising looks
  like, and `raise` is a helper that returns a set.
- **On the base's own surface, this is the closed form that the mock-up
  used**: `mix(base(surface), peak, 1 - pow(0.6, elevation))`. With 20
  palettes in both modes, five levels gave the same colors both ways.
- **Each step starts from the surface that's there**, so a panel that's
  raised inside a tinted row or a callout keeps the tint. The size and
  direction of the step come from the base, so it matches the panels around
  it. (In the same check, panels inside rows that were at rest, hovered,
  pressed and tinted kept their whole step in all 600 cases.)
- **There may be no room for the step.** A panel inside a near-white solid
  button can't get lighter. (That was 1 of 40 default buttons in the check:
  Ink on white, in dark mode.)
- **Raised surfaces get lighter in both modes, unless there's no room.**
  `separate` moves `peak` the other way if it ends up too close to
  `base(surface)`, so panels on white get darker.
  - This leaves a cliff. Nord's `#eceff4` gets lighter panels, and
    Catppuccin's `#eff1f5` gets darker ones. That's acceptable for a default,
    since a theme can set `peak`.
- **Roles that are derived from `surface` follow it** (`well`, `border` and
  `text.muted`), while `primary` and `text` don't, unless a theme's formulas
  say so.
- **Deeper levels get hard to tell apart**, so panels need borders as well.
- **A base starts over at an elevation of 0** (e.g., an inverse section). A
  callout doesn't. It only sets `surface`, and the count carries on.
- **It's standard vocabulary** so that panels, popups and dialogs that were
  written separately agree with each other.

### Treatments

- **A treatment is a recipe for using color for a purpose, including its
  states.** It takes an accent and returns a *paint* (see "Recipes" and
  "Paint" in [style_model.md](style_model.md)).
- **The standard set**, which any module can add to:

  | Treatment | Use |
  | --------- | --- |
  | `solid(accent)` | the strongest fill (e.g., the default button, a checked box) |
  | `soft(accent)` | a quiet tinted fill (e.g., a selected row) |
  | `outline(accent)` | a border with no fill until it's hovered or selected |
  | `ghost(accent)` | nothing until it's hovered or selected |
  | `ink(accent)` | accent-colored text and icons |
  | `field` | things that hold input (e.g., text fields, an empty checkbox) |
  | `track`, `thumb` | the parts of sliders, scrollbars and toggles |
  | `panel` | a surface with its border |
  | `halo` | the highlight around small controls |

- **The text color is chosen first, and the fills are limited so that it
  stays readable on them** in every state, with an operation like
  `contrast(solid.text(accent), legibility)`.
  - The text color then doesn't change when the fill is hovered or pressed,
    so it can't flip between light and dark.
  - A theme that wants white labels everywhere redefines `solid.text`, and
    the fills follow.
  - Choosing the text color to suit the resting fill doesn't work. Pressing
    moves most fills toward the text, so the label loses its contrast.
  - The text has to start with some contrast to spare, or the fills have no
    room to react.
- **Custom components reach for treatments first**, roles second and
  immediate colors last. Today, widgets repeat idioms from raw operations (the
  checkbox writes the same disabled fade four times).
- **`solid` and `ink` are separate recipes on purpose.** They
  both follow the accent, but a button's fill and a link's text can then be
  tuned separately.
- **Contrast is checked here**, on what components draw, rather than on the
  roles.

### Other symbols

- shape (`shape.small`, `shape.medium` and `shape.full`, all from
  `roundness`), a spacing scale,
  type (`title`, `heading`, `body`, `label`, `caption` and `code`), depth,
  motion (`fast` and `normal`) and possibly `density`

### Pasted palettes

- **Colors that are given are exact, as roles.** Treatments can still adjust
  them. For example, a solid fill of `#2f81f7` becomes `#1f73e7`, so that it
  can carry a white label.
- **Roles are guessed when they aren't known**, as
  `alia_palette_spec_guess_roles` does now, with two differences. The primary
  is the most chromatic accent that isn't red, if there is one. Very light or
  dark tints count as grays. (The current rule ranks accents by chroma alone
  and has a fixed threshold for grays, so Tokyo Night's red becomes the
  primary and its text becomes an accent.)
- **The mode comes with the palette.** If it isn't given, it's taken from the
  pasted surface and text (whichever is darker), or guessed from the surface
  alone, and a guess is reported.
- **A pasted surface and text only apply in that mode.** The other mode's are
  derived, so that inverse sections and dark sidebars have something to use.
- **A role that's normally derived (e.g., `well`) is stored as a difference
  from its formula**, so that it keeps following the surface.
- **Accents carry over to the other mode as they are.** The treatments adjust
  them where they're used.
- **Problems with legibility are reported**, as completion does now, and so is
  a primary that looks like `danger`. The formulas don't try to fix that. It's
  up to whoever chose the color.

### Formulas that don't depend on the mode

- **Only the outermost `surface` and `text` read the mode.** Every other
  default formula is the same in light and dark. A default with two values is
  two things to tune, and a theme has to set both. Five vars work that way
  today (`MATCH_STEP`, `INVERSE_STEP`, `MATCH_CHROMA`, `INVERSE_CHROMA` and
  `DARK_L`).
- **What makes this work**: steps go from the surface toward the text, rather
  than lighter or darker. Lightness is corrected near black. Tints limit
  saturation rather than chroma. Legibility comes from contrast targets. (See
  "Formula steps" in [style_model.md](style_model.md).)

### Default formulas

These are the main ones from the mock-up. They're a starting point, and the
numbers haven't been tuned much. Lightness is corrected. The ones that a button
needs are in the core (`core/src/alia/ui/styling/symbols.cpp`).

```
primary         = oklch(0.48, 0.17, 258)
danger          = oklch(0.49, 0.2, 25)
surface         = oklch(0.94, min(chroma(primary) * 0.06, 0.012), hue(primary))
                      | when(dark, set_lightness(0.11))
text            = oklch(0.15, min(chroma(primary) * 0.12, 0.02), hue(primary))
                      | when(dark, set_lightness(0.92))
well            = surface | strengthen(-0.06)
text.muted      = mix(surface, text, 0.66) | contrast(surface, legibility)
border          = mix(surface, text, 0.14)
border.strong   = mix(surface, text, 0.4) | contrast(surface, 3)
neutral         = mix(surface, text, 0.5)
focus           = primary | contrast(surface, 3)

strengthen(c, t) = c | shift(surface, text, t)
interaction(c)   = c | when(hovered, strengthen(interaction.hover))
                     | when(pressed, strengthen(interaction.press))
ink(a)           = a | contrast(surface, legibility)

solid.text(a)     = on(a)
solid(a)          = paint(a | contrast(surface, 1.5)
                            | contrast(solid.text(a), legibility)
                            | when(hovered,
                                   away(solid.text(a), interaction.hover))
                            | when(pressed,
                                   away(solid.text(a), interaction.press)),
                          solid.text(a))
soft.text(a)      = mix(a, text, 0.35)
                        | contrast(tint(surface, a, soft.strength),
                                   legibility + 1)
soft(a)           = paint(tint(surface, a, soft.strength) | interaction
                            | contrast(soft.text(a), legibility),
                          soft.text(a))
ghost.text(a)     = ink(a) | contrast(surface, legibility + 1)
ghost(a)          = paint(none | when(hovered, tint(surface, a, 0.1))
                               | when(pressed, tint(surface, a, 0.18))
                               | contrast(ghost.text(a), legibility),
                          ghost.text(a))
```

- `legibility` is 4.5, and `soft.strength` is 0.18. The rules for disabled
  are left out.
- `interaction.hover` is 0.05, and `interaction.press` is 0.1. They're symbols
  so that a theme can adjust how strongly things react without rewriting
  `solid`. `ghost` doesn't use them, since its amounts are of tint rather than
  lightness.
  - *Rejected:* separate recipes for hovered and pressed. `solid` and `ghost`
    react in their own ways, so redefining one of those would only have changed
    some of the components.
- `surface` and `text` are the outermost scope's definitions here. Panels,
  bases and the contents of components set them further in (see "Elevation"
  and "Bases and the mode").
- `shift(from, to, t)` moves the lightness by `t` times the difference between
  `from` and `to`.
- `on` picks white if it has a contrast ratio of at least
  `solid.white_text_threshold`, and near-black otherwise. If `contrast` can't
  reach its ratio, it accepts `legibility.minimum`. Both are 3 by default, and
  both are operands in the actual formulas (e.g.,
  `on(a, solid.white_text_threshold)`). They're left out here.
- `away` moves the lightness away from a color, or toward it if there's no
  room.
- `tint(s, a, t)` moves the lightness by `t` and the color by
  `1 - (1 - t)^2.5`. It limits the saturation to the larger of `(1 - t)` times
  the surface's and `1 - (1 - t)^4` times the accent's.
- **They passed 7,834 of 7,840 contrast checks** (20 palettes in both modes, 7
  kinds of regions and 28 checks in each). The other 6 are all in Solarized,
  whose own text has little contrast. The checks only cover contrast. Whether
  the results look good was judged by eye, on a sample with about ten kinds of
  components.
- **The resolver prototype gives the same colors** in this syntax (see
  "Prototypes" in [style_model.md](style_model.md)).
- **Known weak spots**: soft buttons react less to being pressed, since their
  fill runs into its limit, and Material's dark danger panel is
  still brownish, since the danger color that was used is a pale pink.
- **A danger badge on a primary button is nearly invisible** (1.1:1 against
  it), since the badge's label limits its fill. The formulas don't handle two
  accents that meet yet.
  - With the 20 palettes in both modes, the badge had less than 1.5:1 against
    the button in 11 of 40 cases. In all 11, some lightness of the danger
    color meets both limits (1.5:1 against the button and 4.5:1 for its
    label), so an operation that takes both at once would fix them (see
    "Refinements to try" in [style_model.md](style_model.md)).
  - A primary button on a banner that's filled with the primary has the same
    problem (19 of 40), which is why the mock-up's banner redefines
    `primary`.

### Built-in themes

- The candidates are Alia's default, Tokyo Night, Ink on white (a black or
  white accent on neutral surfaces), Nord, Rose Pine and Material. GitHub's and
  Bootstrap's palettes work, but they're close to the default.
- Tokyo Night only has a dark palette here, so its light mode is derived.

## Open questions

- Are these the right roles and treatments? They were enough for the mock-up's
  sample, but a full set of components is a larger test.
- How do sunken areas work? A negative elevation could approach a `floor`
  color, but does something raised inside of one return to `base(surface)`?
- How do `secondary`, `tertiary` and a longer series of colors (e.g., for
  charts) relate?
- Is `neutral` the only source for tracks and thumbs, or do they need roles?
- Should `solid` react more gently in low-contrast themes, as `soft` does?
  `interaction.hover` and `interaction.press` are plain changes in lightness in
  `solid`, but in `interaction` (and so in `soft`), they're fractions of the
  difference between the surface and the text. Hovering a soft button moves its
  lightness by about 0.04 in the default theme and 0.02 in Solarized, and a
  solid button moves by 0.05 in both. This should be judged by eye once the
  button page works.
- Should `legibility` depend on the size of the text? Small text could use
  more contrast, and large text needs less. If it did by default, the same
  accent could give two slightly different colors on one panel, and a button's
  fill could depend on the size of its label. A named style (e.g., for
  captions) can already set its own `legibility`. This can wait until there
  are text styles.
