# The Style Model

Status: proposal. What's under "Decisions" and "Contracts" is settled within
the proposal. There's a prototype in the `alia-labs` repo (see "Prototypes"),
and the core's version is being built (see "Migration"). So far, that's the
color math, the declarations, writing formulas and styles in C++, and the
symbols that a button needs.

This covers how styles would be defined, changed, resolved and shown in tools.
It would replace the mechanisms in
[style_environment.md](style_environment.md) and
[resolved_styles.md](resolved_styles.md), which describe the current code, and
it supersedes [style_programs.md](style_programs.md). The goals that it serves
and the vocabulary that Alia would ship with are in [styling.md](styling.md).

In one sentence: **how everything looks is a set of named formulas, a style
redefines some of them for a part of the UI, and widgets read the results and
pick from them by state.**

The C++ in this document shows the intended shape. The exact spelling isn't
settled. A dot joins a group and a member in a name (e.g., `button.paint`), and
it also reads a part of a paint (e.g., `fill_of(soft(primary))`).

## Decisions

### Symbols, formulas and scopes

- **A formula is a tree** of operations, constants and references to symbols.
  Formulas are data, for the reasons given under "How the system is judged" in
  [styling.md](styling.md).
- **A symbol is a name with a default definition** (e.g., `primary`,
  `elevation`, `solid(a)` or `raised`). Roles, settings, recipes, named styles
  and the fields of components are all symbols. There's no fixed number of
  stages between a palette and a widget, and no distinction between an input
  and a derived value. This replaces roles, vars, seeds and style fields as
  separate mechanisms.
- **Symbols are at one of three levels:**

  | Level | Examples | A symbol's definition is |
  | ----- | -------- | ------------------------ |
  | values | `primary`, `roundness`, `button.paint` | a formula that computes a number, a color or a paint |
  | recipes | `solid(a)`, `interaction(c)` | a formula with parameters |
  | styles | `raised`, an inline override | a list of definitions |

  Only values are computed. Recipes are called, and styles are applied. (See
  "Recipes" and "Styles".)
- **A scope is a style applied at a place in the UI**, so it has a surrounding
  scope. The kinds of override differ only in where they reach:

  | Override | Reach |
  | -------- | ----- |
  | theme | the whole UI (the outermost scope) |
  | named (e.g., `raised`) | a region or one widget, through a named style |
  | inline | the same, through a style without a name |

  All of them are entered on refresh. A component adds two scopes of its own
  (see "A component's scopes").

- **The innermost definition wins.** There are no selectors, no specificity
  and no other order of precedence. Anything that seemed to need one (e.g., a
  theme that insists on borders) is done by redefining something further in
  (see "Cases").
- **References are late.** A name in a formula means that symbol's definition
  in the scope where the result is needed, not where the formula was written.
  This is what makes an override of `primary` reach everything that's derived
  from it, and an override of `solid` reach every component that uses it.
- **In its own definition, a symbol's name means the definition that's being
  replaced.** For example,
  `set(button.paint, button.paint | with_border(border.strong))` adds a border
  to whatever `button.paint` was. It's the one exception to the rule above, and
  it's the usual choice for adjusting a look.
  - The old definition is still evaluated in the current scope, so it keeps
    adapting.
  - Without the exception, the name would refer to its own definition, which
    is a cycle, so nothing that would otherwise work means something else.
  - Only what's written in the definition itself counts. If the new `ghost`
    calls `outline`, and `outline` calls `ghost`, that's still a cycle.
  - Inside of `outer`, `base` and `theme`, the name is looked up in another
    scope as usual. So `set(primary, theme(primary))` goes back to the theme's
    `primary`. `dark_mode` and `light_mode` stay in the current scope, so the
    exception applies inside of them.
  - It's the same for recipes (see "Recipes") and named styles (see "Styles").
- **`outer(x)` is `x` evaluated in the surrounding scope, with every state
  off.** It becomes a constant when the scope is entered, like a function
  argument. It's needed wherever an override would otherwise depend on itself,
  as in `set(surface, outer(fill_of(soft(danger))))`. Every state can be off
  because a component's states reach its contents through the constants of
  the contents' scope (see "A component's scopes"), so nothing inside needs
  `outer` to see them.
- **`base(x)` is `x` evaluated in the base scope**, which is the nearest scope
  around this one that set up a background, a text color and a mode (see "Base
  scopes"). It's a constant too, for as long as that scope stays the same.
- **`theme(x)` is `x` evaluated in the outermost scope**, which is the theme's.
  All three of these mean the same kind of thing: the value somewhere else, as
  a constant here.
- **The lightness mode is a symbol** (`dark`). A condition on it (e.g.,
  `when(dark, ...)`) is settled when a formula is evaluated (see "Modes").
- **The style language is a mapping from inputs to resolved styles, not a
  programming language.** It has no types or general functions of its own.
  Avoiding repetition is the host language's job (e.g., a C++ function that
  returns a style). This keeps the core small, and it keeps every formula
  something that a tool can show as written. Recipes are the one exception,
  and they're limited (see the next section).

### Recipes

A recipe is a formula with parameters. The treatments in
[styling.md](styling.md) are recipes that return a paint:

```cpp
ALIA_STYLE_RECIPE(solid, (color a),
    paint(a | contrast(surface, 1.5) | contrast(solid.text(a), legibility)
            | when(hovered, away(solid.text(a), interaction.hover))
            | when(pressed, away(solid.text(a), interaction.press)),
          solid.text(a)))
ALIA_STYLE_RECIPE(interaction, (color c),
    c | when(hovered, strengthen(interaction.hover))
      | when(pressed, strengthen(interaction.press)))
```

- **A recipe is stored like any other formula**, with a node that means "the
  first argument". A call is a node that holds the recipe's symbol and the
  trees of its arguments. So the program can declare its own recipes with the
  same machinery as anything else, C can declare them as static data, and a
  theme file could define them if it can parse formulas.
- **A call means substituting the arguments into the definition.** The
  evaluator doesn't have to copy anything to do that, but that's the meaning.
  Arguments are evaluated where the result is needed, like any other
  reference.
- **Recipes are looked up like any other symbol**, so a theme can redefine
  `solid` everywhere, and an inline override can redefine it for one region.
  The checkbox follows a theme's new `solid`, though the theme never mentions
  checkboxes. This is what makes "how one treatment looks everywhere" (in
  "Where to make a change" in [styling.md](styling.md)) a single override.
- **Anything a recipe returns, it can also take.** Parameters and results are
  values (numbers, colors and paints), so a recipe can add a gradient or a
  border to a paint.
- **Recipes aren't values.** One can be called, but it can't be stored in a
  value or passed to another recipe. `button.paint` holds a paint, not the
  recipe that made it. That's what keeps this from becoming a general
  programming language.
- **A recipe's new definition can call the old one with other arguments**, so
  a theme can change what goes into a recipe as well as what comes out of it.
  With `solid(a) = solid(a | darken(0.1))`, the label, the contrast limits and
  the hover changes all follow the darker accent. Darkening the fill afterward
  would leave them as they were.
- **A recipe is redefined whole, never for one argument.** There's no
  `solid(danger)` to override separately from `solid(a)`, since that's
  specialization, and it needs rules of precedence. A theme that wants danger
  buttons to differ redefines a named style that the application uses for them
  (see "Cases").
- **Pipes are notation for calls.** `a | f(x)` is `f(a, x)` if `f` takes one
  more argument than it's given. `a | when(c, f(x))` is `f(a, x)` if `c` holds
  and `a` otherwise, and `a | when(c, b)` replaces `a` with `b`.
- **Parts of a recipe that other parts depend on should have names of their
  own** (e.g., `solid.text(a)`). A theme that overrides `solid.text`
  gets fills that are limited against the new label. One that changes the
  label through `solid(a) = solid(a) | with_text(...)` doesn't. (In the
  prototype, the first gave a contrast of 4.5:1 and the second 2.4:1.)
- **A recipe that refers to another one follows it.** If `outline` is built
  from `ghost`, a theme's new `ghost` changes outline buttons too. Alia's
  recipes only refer to each other where that's intended, and otherwise share
  a helper, so that the coupling is visible by name.

### Paint

- **A paint is everything needed to draw a box and what's on it**: its fill,
  its border and the color of its text (and of any icons that follow it). It's
  built in layers, each with defaults for what it doesn't say:

  ```cpp
  paint(fill)                    // text that's readable on the fill
  paint(fill, text)
      | with_border(color)       // the standard width
      | with_border_width(w)
      | with_gradient(end, angle)
      | with_text(color)
  ```

  Most formulas never go past the first two lines. Adding a layer later (e.g.,
  gradients with more stops, as a new form of `with_gradient`) doesn't change
  existing formulas.
- **The operations that add a layer are spelled with `with_`**, since `border`
  and `text` are also symbols. The formula language could tell them apart by
  position (`border(border)`), but C++ can't, and one spelling for both is
  easier to learn. In C++, `paint` is both the type and the operation: the
  type's constructor builds the step.
- **Its structure is internal to the core.** What the renderer receives is
  today's `alia_resolved_box_paint`, and it can change freely.
- **Formulas can only read a small, stable set of parts**, with `fill_of` (one
  color that represents the fill, which is the average of a gradient),
  `text_of`, `border_of` and `border_width_of`. So a label's contrast against a
  gradient is checked against its average.
- **Reading a part is a function**, like reading a component of a color (e.g.,
  `lightness(c)`). The names end in `_of` because `text` and `border` are roles.
  An earlier version wrote `soft(a).fill`, but a dot also names a symbol in a
  group, so `solid(a).text` (a part) was easy to confuse with `solid.text(a)` (a
  recipe).
- **A paint is never computed as a whole.** Reading a part follows only that
  part's formula, so unused parts cost nothing. (The prototype never builds a
  paint at all.)
- **What a component draws is one paint variable** (e.g., `button.paint`). Its
  other fields (e.g., `radius` and `padding`) are ordinary variables, and so
  are inputs to its paint (e.g., `button.accent`).

### Looks and variants

A component whose look is chosen where it's used (e.g., a button or a badge)
has two symbols for it:

```cpp
button.accent = primary
button.look = solid(button.accent)   // what a call site chooses
button.paint = button.look           // what's drawn
```

- **A call site sets `button.look`, and a theme adjusts `button.paint`.** The
  definition that the theme replaces is just `button.look`, and references are
  late. So a theme's `button.paint | with_border(border.strong)` reaches a
  button that the application made a ghost.
- **This isn't a second order of precedence.** Each symbol still goes to its
  innermost definition, and a call site that insists can set `button.paint`.
- **A theme that replaces `button.paint` without referring to the old one makes
  every button the same**, whatever the call sites chose. To change the default
  look, it sets `button.look`. Development builds could report the first.
- **A component whose look isn't chosen by call sites only has a paint** (e.g.,
  a checkbox, a row or a panel).
- **The standard variants of a component are named styles** (e.g.,
  `button.quiet`), so that a theme can change one of them and leave the others.
  An inline `set(button.look, ghost(button.accent))` looks the same by default,
  but it doesn't follow such a change.

  ```cpp
  button.secondary = set(button.look, soft(button.accent))
  button.outlined = set(button.look, outline(button.accent))
  button.quiet = set(button.look, ghost(button.accent))
  ```

- **A variant only sets the look, never the accent.** So a variant and an
  accent can be applied in either order (e.g., a quiet delete button), and
  there's no need for a variant for each accent.
- **A variant works for one widget or for a region** (e.g., a toolbar whose
  buttons are all quiet), like any other. To combine one with
  something else, a set applies it (see "Styles").

### Styles

```cpp
ALIA_NAMED_STYLE(raised, raise(1))
ALIA_NAMED_STYLE(inactive_pane, set(attention, 0.5f))

with(ctx, inactive_pane, [&] { ... });                     // named
with(ctx, set(roundness, 0.8f), [&] { ... });              // inline
button(ctx, "Delete", del,
    set(style::button.accent, danger));                    // one widget
with(ctx, set(primary, accent_signal), [&] { ... });       // a live value
```

- **A style is a list of definitions, and a named style is a symbol that stands
  for one.** So it can be redefined
  like anything else. That's how a theme changes what `raised` means, and also
  how it changes what `raised` means inside a card:

  ```cpp
  set(card, apply(card) & set(raised, raise(2)))
  ```

  The override applies at any depth inside a card, and tools can show it as
  `card / raised`. Inline overrides work the same way (e.g., a borderless
  button inside a card).
- **`&` joins definitions into a list.** They're done in order, so if two of
  them set the same symbol, the later one wins. Formulas already use `+` for
  arithmetic and `|` for passing a value through a step, so `&` always means
  that a style is being put together.
- **A recipe is redefined with a lambda** that has its parameters:

  ```cpp
  set(ghost, [](expr a) { return ghost(a) | with_border(a); })
  ```

- **A style can apply a named one**, which stands for everything that the named
  one does (lab):

  ```cpp
  toolbar = apply(button.quiet)                    // a region's buttons
  apply(button.quiet) & set(button.accent, neutral)  // one widget
  ```

  It's looked up where the style is entered, like any other reference, so a
  theme that changes what `button.quiet` means changes both of these. A named
  style that applies itself gets the definition that it's replacing. (Inside of
  the outer style, the named one's definitions count as if they'd been written
  there, so `outer` means the scope around the outer style.)
- **Containers enter a named style of their own** (cards, panels, dialogs),
  even if it's empty by default. Otherwise, a theme has nothing to attach such
  an override to.
- **The caller can name the style instead.** A container provides structure
  and layout, and doesn't decide how it looks. `raised` is only the default
  for a panel, and the same panel can be a callout, a sidebar or a toast,
  depending on the style that it's given.
- **Styles for regions should change inputs, not results.** This is advice, and
  the core doesn't enforce it. Formulas don't test which style they're in. They
  depend on the inputs that it changes.
- **`raised` is the exception**, since it sets `surface` as well as
  `elevation`. The surface has to be inherited rather than computed, so that
  a component's fill can stand in for it and the next panel is raised from
  there (see "A component's scopes").
- **Elevation isn't special to the core.** It's a number in the standard
  vocabulary, and `raise` is a helper that's built from ordinary parts (see
  "Elevation" in [styling.md](styling.md)).

### Modes

- **`dark` is set, never derived from a color.** The outermost scope sets it
  from the user's preference, and a base scope can set it again (see "Base
  scopes"). It's inherited like any other symbol.
- **A theme carries both modes in its definitions.** There's no second
  palette. A symbol whose value depends on the mode has one definition, which
  reads `dark`:

  ```cpp
  surface = rgb(0xffffff) | when(dark, rgb(0x0d1117))
  text = rgb(0x1f2328) | when(dark, rgb(0xe6edf3))
  primary = rgb(0x0969da) | when(dark, rgb(0x2f81f7))
  ```

  Alia's defaults are already written this way (see "Default formulas" in
  [styling.md](styling.md)). A helper builds such definitions from a light
  block and a dark block, and so would a theme file's loader.
- **Changing the mode is `set(dark, ...)` in the outermost scope, and nothing
  else.** An application that swapped between two themes instead would leave
  the other mode's colors out of reach.
- **A palette that only has one mode defines its own side**, and the other
  falls through to the definition that it replaces:

  ```cpp
  surface = surface | when(dark, rgb(0x282a36))   // a dark palette
  surface = rgb(0xffffff) | when(dark, surface)   // a light one
  ```

  The `surface` on the right is Alia's default, so the missing mode is derived.
  Every theme therefore has both modes. Adjusting something in one mode only is
  the same form.
- **`dark_mode(x)` and `light_mode(x)` are `x` evaluated in the current scope
  with the mode forced.** So `theme(dark_mode(text))` is the theme's text color
  for dark mode, from anywhere. That's how a base scope of another mode gets
  the theme's colors, since `surface` and `text` may have been set by
  something nearer than the theme.
  - The flag keeps the short name, since every palette line reads it
    (`when(dark, ...)`). `dark(x)` would have made one word both a flag and a
    form that evaluates something, and `in_dark(x)` reads less naturally.
- **A forced mode is an ordinary scope that nothing has entered.** "The
  outermost scope plus `set(dark, on)`" is found in the store like any other
  scope, and it's kept for as long as a result depends on it.
- **Only the mode can be forced.** A general form (`x` with any style applied)
  would be scoping inside of expressions, which is a lot more language. It's
  held back until something else needs it.
- **`dark` describes the base scope, not the surface.** Inside a solid button
  in a light base scope, it's off. Formulas there adapt through `on` and
  `contrast`, which work against any surface.
- **A color that arrives without a mode has to be guessed** (e.g., a
  background that the user picks at run time). The application computes the
  mode in code, or a helper guesses with the test that `on` uses, and
  development builds report the guess.
- **Development builds check `dark` against the colors**, and report a base
  scope whose `surface` and `text` are the wrong way around for it. That's
  only a check, so it can compare the two colors without a threshold. It
  catches a theme that doesn't carry both modes.

### Base scopes

- **A base scope sets up a background, a text color and a mode together**:
  `surface`, `text` and `dark`. It also sets `elevation` to 0. The window is
  one, and so are a dark sidebar and an inverse section.
- **The window is a scope just inside of the theme's, and it fixes the theme's
  `surface` and `text`** (lab). Their defaults are derived from `primary`.
  Without this, `set(primary, danger)` in a region also changed the color that
  the region is on and the color of its text, in 18 of 40 combinations of a
  palette and a mode.
  - The other base scopes already set both, as do the contents of components.
  - A theme's own definitions aren't affected, since they're in the scope
    around it. `theme(x)` still evaluates in the theme's.
  - `dark_mode(surface)` in the window is the fixed color. What was meant is
    `theme(dark_mode(surface))`, as in any other base scope.
  - `reset` goes back to what the window says (see "The C ABI").
- **There's no `base` color.** What was `base` is `base(surface)`, and the
  text color that goes with it is `base(text)`. Any other symbol can be read
  the same way.
- **Everything inside a base scope is measured from it.** `peak` and every
  raised step are derived from `base(surface)`, so nothing between the base
  scope and a panel can change which way the panel goes.
- **A base scope is only made through a helper that states the mode**, since
  whoever sets up a background knows which of these is meant:

  | Intent | Helper | `dark` becomes |
  | ------ | ------ | -------------- |
  | keep the mode (e.g., a tinted sidebar) | `rebase(surface, text)` | what it was |
  | make it dark or light | `rebase_dark(...)`, `rebase_light(...)` | a constant |
  | invert it | `rebase_inverse(...)` | the opposite of `outer(dark)` |

  Each is a C++ function that returns a style, marked as a base. There's no
  other way to change `base(surface)`, so the mode can't be forgotten.
- **Colors that are left out come from the theme, for the new mode.** A dark
  base scope takes `theme(dark_mode(surface))` and `theme(dark_mode(text))`, a
  light one takes the light pair, and an inverse one takes whichever pair is
  the opposite of `outer(dark)`. So `rebase_dark()` with nothing given is the
  theme's own dark mode for that part of the UI.
- **A text color that's taken from the theme is checked against a surface
  that isn't** (e.g., `theme(dark_mode(text)) | contrast(surface, legibility)`
  for a sidebar that's given navy).
- **A base scope that keeps the mode takes `outer(base(text))`** if its text
  is left out.
- **A theme's other choices for each mode follow on their own** (e.g.,
  `primary = a | when(dark, b)`), since `dark` is inherited and nothing nearer
  sets them.
- **`inverse` is a standard named style for the theme's other mode**:

  ```cpp
  ALIA_NAMED_STYLE(inverse, rebase_inverse())
  ```

  That's the mode that the theme designed, if it has one, and the derived one
  otherwise. Inside a base scope with colors of its own, it's still the
  theme's. An application that wants the surrounding colors swapped instead
  writes `rebase_inverse(outer(base(text)), outer(base(surface)))`.
- **A tinted area isn't a base scope.** A callout sets `surface` (and whatever
  else suits it). Panels that are raised inside of it keep the base scope's
  steps, and its popups don't take its tint.
- **A popup starts from its base scope, not from where it's declared.** Its
  scope is the base scope, plus the values that it carries across, plus its own
  named style (`popup`). So a menu in a dark sidebar is dark, and one that's
  opened from a solid button or a banner takes nothing from them.
- **An override says whether popups keep it** (lab), as in
  `carry(set(primary, brand))`. For each symbol that was set that way between
  the popup's declaration and its base scope, the value in the innermost of
  those scopes is set as a constant, if it's different from the one in the base
  scope. So a popup that carries nothing new shares its scope with every other
  popup there.
  - The override is what knows this. `primary` is redefined in a banner so that
    buttons show up on it, which a popup shouldn't keep, and in a section for a
    brand, which it should. A flag on the symbol couldn't tell these apart.
  - Only numbers and colors can be carried. Nothing has needed more yet.
  - An override for one widget doesn't reach a popup that's declared in the
    widget's contents, since it doesn't reach the contents.
- **`raise` carries `elevation`**, and the `popup` style goes one step
  above that. So a submenu sits one step above its menu, and a menu that's
  opened from a raised panel sits one step above the panel:

  ```cpp
  popup = carry(set(elevation, outer(elevation) + 1))
        & set(surface, base(surface) | lift(0, elevation))
  ```

- **`outer` in a popup's style means the base scope with the carried
  values**, as it would in any style that's entered there. A popup
  doesn't have two surrounding scopes.
- **A popup that should follow the place where it's declared** enters that
  scope instead, with `set(surface, base(surface)) & set(text, base(text))`.
  Both kinds are built from the same parts, so it's a choice for each popup.

### A component's scopes

A component resolves its own fields in one scope and enters another for its
contents. Both start from the surrounding scope (the one that the component
is in, after any style that it enters, e.g., `raised` for a panel by
default).

| Scope | The surrounding scope plus | Seen by |
| ----- | -------------------------- | ------- |
| own | the one-widget override, if there is one | the component's own fields |
| contents | what the component's `contents` says | its contents |

- **A one-widget override doesn't reach the contents.** `set(button.accent,
  danger)` on a button that has other buttons inside of it only changes the
  outer one. An override that's meant for the contents goes around them.
- **A component says what its contents get, in a named style of its own**
  (lab):

  ```cpp
  button.contents = set(surface, fill_of(button.paint))
                  & set(text, text_of(button.paint))
  ```

  So everything that's derived from `surface` and `text` (muted text, borders,
  nested treatments) adapts.
- **Its numbers and colors are worked out in the component's own scope, in its
  current states**, and they're set as constants in the contents' scope.
  Anything else in it (e.g., a look) is set as it's written, and evaluated
  where it's used.
- **A component or a theme can add to it**, so contents can react to their
  component without knowing about it. In the lab, the arrow at the end of a row
  turns to the accent color while the row is hovered, with `set(icon.tint, ...
  | when(hovered, ink(primary)))` in `row.contents`. A theme uses
  `apply(row.contents) & ...` for this, as for any named style.
- **Plain text is always in the color that `text` has in the current place**,
  and icons are too by default. There's no separate foreground color that's
  passed along. During a fade, the place is a mix, so plain text fades with the
  component that it's in. (In the lab, this gave the same colors as passing
  along the label color of the component, on every frame.)
- **It leaves `elevation` and the base scope alone.** A panel that's raised
  inside of a row takes the next step from the row's fill, in the same
  direction as a panel beside the row.
- **There's a contents' scope for each state that changes those constants.**
  Which one is entered is decided on refresh (see "States and contents").
- **A transparent `surface` is composited over the surface** before anything is
  checked or derived against it (e.g., the contents of a ghost button). If
  that leaves the surrounding `surface` and `text`, there's no scope to enter.

### Names

- **A name is required when something outside the formula refers to it** (other
  code, a theme or a tool). Intermediate steps and inline overrides don't need
  one.
- **Names are qualified by module** (e.g., `alia.raised` and `acme.raised`),
  in step with their C++ namespaces, so that two modules never collide.
- **A name is spelled the same in C++ as in theme files and tools.** Groups and
  members are joined with a dot (e.g., `button.paint`, `text.muted`). In C++,
  a group is an object with a member for each symbol, and it can be a symbol
  itself (as `text` is).
- **Symbols are in a C++ namespace of their own, and a component's group has
  the name of the component's function** (e.g., `style::button.paint` and
  `button(...)`). If code has a `using namespace` for both, an unqualified
  `button` is ambiguous, even in a call to the function. So code that calls
  widgets doesn't use the whole style namespace. It qualifies the names or
  picks out the ones that don't clash (e.g., `using style::danger`). Code that
  only defines styles has no such problem. (The name `style` isn't settled.)
- **Code refers to a declaration, not a string**, so a misspelled name is a
  compile error. A declaration gets an index for the whole process on first
  use, like block types (see "Block types" in [substrate.md](substrate.md)),
  and that's what scopes use at run time. The string is for theme files,
  tools and matching across modules:

  | Question | Answered by | When |
  | -------- | ----------- | ---- |
  | which symbol does this code mean? | a pointer to the declaration | always |
  | which symbol does a theme file mean? | its name | once, on loading |
  | are two modules' copies the same symbol? | its name | once for each module |
  | is this inline override the same as last time? | its content | on each refresh |

### States

- **State is the one thing that's separate from the symbols**, because it
  changes between refreshes, after formulas have been evaluated.
- **State rules are ordinary operations, applied in order**, so later ones
  take precedence:

  ```cpp
  surface
      | interaction
      | when(selected, fill_of(soft(primary)))
      | when(invalid, fill_of(soft(danger)))
  ```

  `interaction` is a recipe for hovered and pressed. An operation that isn't
  in a `when` applies to every state.
- **A treatment's states come along with it.** `fill_of(soft(primary))` already
  reacts to the pointer, so `interaction` goes before the `when` above.
  After it, it would apply twice.
- **`selected` and `invalid` are Alia's states**, like the universal ones
  (hovered, pressed, dragged, focused, focus visible and disabled). They
  count in everything that's evaluated for the component that's in them,
  including the recipes that its formulas call. So a treatment can say what it
  looks like when it's selected.
  - It's `invalid` rather than `error` because the other states all describe
    the component, and it matches ARIA's `aria-invalid` and CSS's `:invalid`.
    Something that failed in another way (e.g., an upload) is data, not a
    state.
  - `focus_visible` is CSS's `:focus-visible`: a focus ring follows it, since
    `focused` is also on after a click. `focused` is for looks that follow the
    focus however it came (e.g., a list's selection that turns gray when the
    list loses it). The core doesn't compute it yet.
  - The list is in two groups: the states that the core tracks from input
    (hovered, pressed, dragged, focused and focus visible), then the ones that
    the application or the component sets (disabled, selected and invalid).
- **`selected` covers everything that's on**: a selected row, a toggle button,
  a checked checkbox, a radio button and a switch. They mean the same thing to
  a style, and with a separate `checked`, a treatment that should react in both
  a button and a checkbox would have to name both. Components can still call it
  "checked" in their own APIs. A box that's half checked isn't a kind of
  `selected`. It would be a state of its own (e.g., `mixed`).
- **In Alia's treatments, only `ghost` and `outline` react to `selected`**:
  `ghost(a)` ends with `when(selected, soft(a))`, and `outline` follows it.
  They're looks for something that's off. `solid` and `soft` are what something
  that's on looks like, and formulas choose them for that (e.g.,
  `when(selected, soft(primary))` in a row). If they reacted as well, it would
  apply twice.
- **So a toggle button is a quiet button with a state**, and a button can stay
  selected while its menu is open. A theme's `ghost(a) = ghost(a) |
  when(selected, solid(a))` makes both bolder.
- **A component can declare more states** next to its fields. Those only count
  in the formulas of its own group, and they read as off everywhere else
  (including in recipes), so two components can use the same bits. (lab)
- **The states of a component never change what it's on.** Its scopes were
  entered with every state off (see `outer`), so a callout whose surface comes
  from a treatment stays the same when something inside of it is selected.
- **Each field has an outcome for each combination of the states that make a
  difference to it.** The fill above can have 12 (three for `selected` and
  `invalid`, times four for `interaction`), and a field without rules has one.
- **An outcome is resolved the first time that it's needed.** Evaluating a
  field records the states that it read and their values, and the outcome is
  kept with those. So picking one compares states, and it only runs formulas
  if no outcome matches. Most widgets are never hovered, and a screen at rest
  took about half as long to resolve this way (see "Prototypes"). It also means
  that there's no limit on how many states a field can read.
- **So drawing can run a formula**, the first time that something in a scope
  is hovered (for example). It has to be allowed to add to the store.

### Components

A component declares its fields once, and any states that Alia doesn't have:

```cpp
#define SPOT_CARD_STATES(X) X(pinned)

#define SPOT_CARD_FIELDS(X)                                                   \
    X(paint, paint,                                                           \
      paint(surface | interaction, text) | with_border(border)                \
          | when(selected, soft(primary))                                     \
          | when(pinned, with_border(border.strong)))                         \
    X(number, radius, shape.medium)                                          \
    X(layout_number, padding, spacing.medium)

ALIA_COMPONENT_STYLE(spot_card, SPOT_CARD_STATES, SPOT_CARD_FIELDS)
```

Then it asks for the result and supplies its state:

```cpp
auto const& style = use_resolved_style<spot_card>(ctx);
// ... lay out the contents, inset by `style.padding` ...
if (alia_is_draw_pass(ctx))
    draw_box(ctx, id, box, style, interaction_state(ctx, id)
        | state_if(selected, style::selected)
        | state_if(pinned, spot_card.pinned));
```

- **The declaration generates everything else**: the symbols (so that themes
  can override `spot_card.paint`), the resolved struct and the schema for
  tools. There are no generators or resolvers for each component.
- **A component doesn't mention themes, elevation or overrides.**
- **The built-in widgets are declared the same way**, so promoting a custom
  component to the same standing takes no further work.
- **Declarations are static**, and there's no limit on their number.

### Resolution

- **Resolution is on demand, like a spreadsheet.** When a value is needed, its
  symbols are replaced by their innermost definitions until only operations
  are left, and those run. Each value that's computed is kept for its scope,
  so anything else that needs it finds it ready. A symbol that's asked for
  while it's being resolved is a cycle.
- **Results are shared, not flattened.** Nearly everything reads `surface`, so
  copying every definition into one program would repeat it everywhere. (In
  the prototype, a selectable row's fill was 227 operations when flattened.
  With sharing, a whole button took 30 for all of its states, and a checkbox
  after it took 6 more.)
- **A result is kept in the innermost scope that it depends on.** Evaluation
  records which symbols were read, so scopes inside that one share it. A
  checkbox inside a delete button's scope needed no new work, since nothing
  it reads was overridden there. A change of `roundness` doesn't resolve any
  colors again.
  - A call is kept no further out than what its arguments depend on.
    Otherwise, the results for every accent that a region has ever had collect
    in the theme's scope. In the lab, 2,000 colors left 10,000 of them there
    before this rule, and none after it.
- **Entering a scope normally evaluates nothing.** Two things decide which
  scope is entered: the surrounding scope and the identity of the style. Each
  place in the UI remembers both, along with a counted reference to the scope.
  If neither has changed, it's still the right scope. This is only checked on
  refresh passes, and other passes use what's there.

  | Style | Identity |
  | ----- | -------- |
  | a named style | its declaration |
  | a live value | the symbol and the signal's value ID, compared exactly |
  | an inline override | its content, compared with the copy from last time |
  | an inline override with a key | the key, compared exactly |

- **A scope knows its base scope**, so `base(x)` is a lookup there, and it's
  a constant to whatever reads it.
- **External changes arrive through the surrounding scope.** A theme change
  gives the outermost scope a new identity, and everything below it notices on
  the next refresh.
- **Scopes and resolved styles live in a central store.** A scope is identified
  by the scope around it and the content of its style. So two panels that are
  raised from the same place share a scope, and switching back to an earlier
  theme finds what's already there. This replaces the cache table in each
  palette scope.
- **The store counts references to scopes**, and it keeps a limited number of
  unused ones, so that switching back and forth stays cheap. A place in the UI
  lets go of its scope when it moves on to another one and when it's
  deactivated, as it does with resolved styles now.
- **An outcome of a field is resolved once for each scope that asks for it.**
  After that, asking for it is a comparison and a pointer.
- **A miss is resolved on the spot, and drawing never shows a partial
  result.** There are no fallback values while something is being resolved.
  That depends on a miss being cheap.
- **There are three budgets for speed** (see "Prototypes" for what's been
  measured):
  - **When nothing has changed**, a widget's styles cost tens of nanoseconds.
    This is what nearly every frame pays.
  - **While something that everything depends on is changing** (e.g., an
    accent color that's being dragged), all of it is resolved on every frame.
    So this is the one that has to stay a small part of a frame, even on an old
    phone. (How small is under "Open questions".)
  - **When everything changes once** (e.g., another theme), taking a frame is
    fine, since nobody would notice.
  - The last two grow with the number of different pairs of a scope and a
    style, not with the number of widgets.
- **Live values go through the store like anything else.** The place in the UI
  detects a change by the value's ID, and the scope is found by the value
  itself. The place then lets go of the previous scope, so dragging a color
  leaves behind no more than the unused scopes that the store keeps.
- **Colors that come from data** (e.g., tags with their own colors, or a heat
  map's cells) can evaluate a recipe directly, without a scope. A scope for
  each of a few dozen colors is fine, but not one for each of thousands. The
  results of such calls aren't kept, since nothing limits how many there are.
- **Resolved styles have a layout part and a paint part.** A theme change that
  leaves the layout part as it was doesn't cause a relayout.
- **Animation blends two resolved paints.** It doesn't run formulas. (For the
  contents of something that's animating, see "States and contents".)

### States and contents

Some changes of state have to reach the contents of a component (e.g., the
icons and badges inside of a button that's hovered).

- **A state that's known on refresh needs nothing special** (e.g., selected,
  disabled and invalid). The component enters the contents' scope for
  its current states, so a checkbox in a selected row sees the selected fill.
  When such a state changes, the contents are in a different scope on the next
  refresh.
- **An interaction state is treated the same way by a component whose contents
  depend on it.** The component marks itself dirty when that state changes, and
  the refresh enters the other scope. These states change at the speed of a
  hand, so a refresh for each change is affordable.
- **It only takes a change in the constants of its contents' scope.** The
  component doesn't find out whether anything inside uses them, so a button
  that only holds a label is refreshed as well.
  - The lab used to track whether anything in the contents asked for a style.
    While every frame of a fade causes a refresh anyway, that saved 1 refresh
    in 20 (moving the mouse onto a button and off again). It also meant that a
    memoized component had to report a use of a style when it was skipped.
  - Once fades don't cause refreshes, it would save all four of them for such
    a button (one at the start of each fade and one at the end). A flag can do
    that without tracking, with which the caller promises that the contents
    use no styles of their own, only plain text. The C++ functions that take a
    label would set it.
- **Such a component takes the state as of the refresh for its own paint
  too**, so that it never draws hovered around contents that are still at
  rest. That's a state assumption (see "Backward dependencies" in
  [passes_and_effects.md](passes_and_effects.md)). Until those are designed as
  one, it's done the way that widgets already call `alia_ui_mark_dirty` when
  hovering changes what they show.
- **Every other component picks by state when it draws, with no refresh.**
  That's any component without contents, and any whose contents' scope is the
  same in every interaction state (e.g., a panel).
- **A component remembers its states and its scopes.** Its references keep the
  scopes in the store.
- **Children check nothing.** A child that asks for its style gets the one for
  the current scope.
- **These are ordinary scopes in the store**, so they're shared. Every default
  button uses the same scope for its contents while it's hovered.
- **A fade is two scopes at once.** While a component fades between two
  states, its contents are in the scope for each. A style that's asked for is
  resolved in both, and `pick` mixes the two by the fade's progress, which is
  read when drawing. So a fade starts with one refresh and needs none while
  it's going. (Today, every frame of an animation causes a refresh anyway. See
  "Frames that only render" in [passes_and_effects.md](passes_and_effects.md).)
  A fade inside of another fade follows it, but each level doubles the number
  of picks.
- **Colors are mixed in Oklab, each in proportion to its opacity**, so that a
  fade from a transparent fill doesn't pass through black.
- **The end of a fade causes a refresh**, which returns the contents to one
  scope. It isn't urgent. Until then, they stay in both, with the finished side
  at a weight of 0.
- **Fades work the same for every state**, since a change of a known state
  reaches the contents the same way.
- **A fade that's interrupted by going back turns around** from where it is.
- **One that's interrupted by a third state** accepts a small jump rather than
  blending three ways.
- **A change of theme can fade the same way**, as a fade across every style:
  each one keeps its old result next to its new one until the fade ends.
  Widgets can't tell. Layout values switch at the start, since blending them
  would take a layout on every frame. (untried)

### States that affect more than paint

Resolving a style shows which parts of it depend on state. What a change of
state causes follows from that:

| What depends on the state | What a change causes |
| ------------------------- | -------------------- |
| the component's own paint | output |
| the contents' paint | a refresh |
| layout (its own or the contents') | a refresh |

- **Layout takes the same path as the contents.** Layout nodes copy their
  values (e.g., padding) during refresh, so the state has to be known by
  then. It also has to be fixed for the frame, so that every pass agrees on
  it. That makes it a backward dependency (see "Backward dependencies" in
  [passes_and_effects.md](passes_and_effects.md)), and state assumptions are
  the mechanism.
- **The resolver already knows which states each value reads**, so it can say
  which layout values need such an assumption. Until the pipeline supports
  them, a layout value that reads an interaction state is reported.
- **This can come later**, and only the styles that need it pay for it.
- **An element that moves or shrinks when it's hovered can flicker**, since it
  can move out from under the pointer. (One that only grows in place can't.)
  Hit testing its resting position avoids this.

### Baking

- **Baking is loading the store ahead of time**, with scopes and resolved
  styles that were recorded by running the application. It saves work at
  startup. It doesn't change how styles are consumed.
- **The evaluator is included by default**, so a miss only costs an
  evaluation. Leaving it out is for small, static deployments, where a miss is
  an error.
- **Completeness is a coverage problem, and it can be tested**: run the
  application against a sheet and report each miss. Every dialog has to be
  opened. No run will hover everything, so the recording has to add the
  outcomes for the states that it didn't see (each outcome says which states it
  depends on) and the contents' scopes that go with them. Forced modes are
  recorded like any other scope.

### Cases

How the model handles the cases that seemed hard. Those marked (prototype) were
run in the JavaScript resolver (see "Prototypes"), before base scopes and a
component's two scopes. Those marked (lab) were run in the C++ one, which has
both. The cases are worded for the model as it is now.

- **A delete button** is `set(button.accent, danger)`, since `button.paint`
  is `solid(button.accent)` by default. (prototype)
- **A quiet Cancel button** is `button.quiet` with `set(button.accent,
  neutral)`. (lab)
- **A danger zone in a settings page** is a style whose `surface` is
  `outer(fill_of(soft(danger)))`. Everything inside derives from `surface`, so
  it adapts. A primary button inside kept a 4.9:1 label. (prototype)
- **A dark sidebar in a light application** is `rebase_dark()`, which takes
  the theme's dark mode for that part of the UI. (The prototype swapped the
  surrounding colors instead.) Labels inside kept 4.9:1, and muted text 6.4:1.
  (lab)
- **A menu that's opened inside that sidebar** is dark, since it starts from
  its base scope. One that's opened from a solid button, a callout or a banner
  looks like any other menu there, since none of those is a base scope. (lab)
- **A link in a dark tooltip in a light application** gets the theme's accent
  for dark mode, if the theme has one (`primary = a | when(dark, b)`), since
  the tooltip is an inverse base scope.
- **A dark-only palette with an inverse toast** gets a light toast from
  Alia's default formulas, since the palette only defined its dark side.
- **A panel that's raised inside a hovered row** takes the same step as one
  beside the row, from the row's hovered fill.
- **A delete button that has a menu button inside of it** only turns the outer
  one red, since the override is in the outer button's own scope.
- **Quieter soft fills everywhere** is a setting that `soft` reads
  (`soft.strength`). (prototype, lab)
- **A different recipe for everything solid** (e.g., glossy) is one
  redefinition of `solid` in the theme. Buttons and checkboxes both follow.
  The same override in an inline style applies to one region. (prototype, lab)
- **White labels everywhere** is a redefinition of `solid.text`, and the
  fills are limited against it. (prototype)
- **High contrast** is `legibility = 7` in the theme. Every label in the
  prototype reached 7:1, including those of soft and ghost buttons.
  (prototype, lab)
- **All delete buttons outlined** needs the application to mark them, with a
  named style of its own (e.g., `delete_button`). A theme redefines that named
  style as `apply(delete_button) & set(button.look, outline(button.accent))`.
  (prototype)
- **A theme that insists on borders, while the application has a ghost Cancel
  button**: the application sets `button.look`, and the theme's
  `set(button.paint, button.paint | with_border(...))` adds the border to that.
  (lab)
- **A company's own button** (`acme_button`) wraps Alia's and pushes its
  overrides innermost. With
  `set(button.paint, button.paint | with_border(...))`, it adds to what the
  application asked for rather than replacing it. (prototype)
- **A checkbox in a selected row** sees the selected fill, since the row
  builds its contents' scope from its paint for its current states. (The
  prototype showed the problem when they were dropped. The lab has tags and
  muted text in such rows, and they follow the row when it fades.)
- **Plain text inside a primary button** needs `text` set as well as
  `surface`. With only the surface, it was 3.2:1 in the prototype. The
  contents' scope sets both, which gives 4.9:1. (lab)
- **A live accent from a color picker** resolves its region again on each
  frame (29 values for a button, a checkbox and a row in the prototype). That's
  fine if a miss is as cheap as intended.
- **A focus ring** is drawn on its parent's surface, which is what its scope
  already is.
- **A disabled form** is behavior. Each widget gets its own disabled state,
  and its style follows.
- **A danger badge on a primary button** comes out almost invisible against
  it (1.1:1 in the prototype), since the badge's label limits its fill. That's
  a problem with the default formulas, not the model, but it comes up wherever
  two accents meet (see "Default formulas" in [styling.md](styling.md)).

## Contracts

- **A cycle is an error.** (For example, `border` is derived from
  `text.muted`, and a theme derives `text.muted` from `border`.) It's found
  during evaluation and reported by name, and the definition that closed it is
  ignored. Recipes can't be recursive for the same reason. (A symbol that
  refers to itself in its own definition isn't a cycle, since that means the
  definition that's being replaced.)
- **A definition with an error falls back to the one that it replaced**, and
  the error is reported once for each scope. Results that depended on the
  fallback are ordinary results. (The lab stops with an exception instead, so
  this is untried.)
- **Identity is exact.** Scopes and cached results are matched by exact
  content, never by text for display or rounded values. (The prototype once
  used a color's hex code in a key, and two similar reds shared a result.) A
  hash is only used to find an entry.
- **The ID of a live value is never hashed**, and the kinds of ID are kept
  distinct so that one can't be mistaken for another.
- **Formulas are pure.** They only read symbols and states.
- **Drawing never sees a partial result.**
- **A component and its contents agree on its states.** A component whose
  contents depend on an interaction state uses the state as of the refresh for
  its own paint as well.
- **`base(surface)` only changes at a base scope**, and a base scope always
  says what `dark` is.
- **A theme defines both modes**, and only `dark` changes between them.
- **A fade only blends layout values if it says so.** Otherwise, they switch
  when it starts.

## Proposals

### The C ABI

Redrafted after the lab. The declarations (symbols, groups, formulas and
styles) are in the core, in `alia/abi/ui/styling/declarations.h`, and a test
declares a component by hand in C with them
(`tests/core/abi/ui/styling/test_declarations.c`). The rest is still a draft
in the lab's `draft_abi.h`, with the same component beside it
(`draft_example.c`), and none of it is implemented. The lab's draft predates
the core's header: its formulas are in postfix order, and it has the old
names and operands. It all follows [c_abi.md](c_abi.md). This section has the
reasons. What was agreed on in review is marked.

**Formulas**

- **A formula is a static array of steps, with each operation right before its
  operands** (agreed), since it's evaluated from the top down. A step is 16
  bytes (12 on the web): the operation, flags, the number of operands, the part
  that it reads, a 4-byte constant and the address of a symbol.
  - With the address in the step, all of Alia's formulas (81, with 417 steps)
    take 6.7 KB. 8-byte steps that hold a position in a list of the symbols
    that the formula uses would take 4.5 KB, but someone who declares a formula
    in C would have to keep the list and the positions in step by hand.
- **The tree is recovered from the number of operands of each step.** A step
  with operands can also hold how many steps it has in total, in the 4 bytes
  that a constant would use. Evaluation uses that to skip the operands that it
  doesn't need.
  - It's optional. If it's 0, the core counts the steps itself.
  - The C++ functions that build formulas fill it in. A C macro can't count the
    steps of nested operands, so it's 0 from C.
  - So the same formula written in C and in C++ isn't the same byte for byte.
    An inline override written both ways makes two scopes, which is harmless.
  - The core keeps a small record for each definition that it has checked. A
    count that doesn't fit in the formula is an error there.
- **`a | when(c, f(x))` only has `a` once.** `when` has three operands (`a`,
  `c` and `f(x)`), and a `WORKING` step stands for `a` inside of the third.
- **A flag says that an operand was written before a `|`**, so that tools can
  show a formula as it was written.
- **One list describes the operations** (agreed): for each one, its spelling in
  the formula language, what the step holds besides its operands, and the
  types and names of its result and operands. The enum, each operation's
  number of operands and the descriptions that the core gives tools are all
  made from it.
  - Each operation has a fixed number of operands, except a call, whose
    operands are the recipe's arguments. So `paint(fill, text)` is
    `paint(fill) | with_text(text)` in steps.
  - In C, a step is written with a macro for its number of operands (e.g.,
    `ALIA_STYLE_DO_3(TINT, ...)`), and the macro checks that number against
    the list at compile time. A single macro can't count the operands itself,
    since the commas between the steps of an operand get counted too. A macro
    for each operation (e.g., `ALIA_STYLE_TINT(...)`) would need a generator,
    so it waits.
  - The value types, the parts, the kinds of definitions and Alia's states
    have lists of the same kind, and the core describes each entry for tools
    (`alia_style_enum_info`). A type's entry also has its code in the list of
    operations. Only the parts that formulas can read have spellings. A
    formula, a constant and a nested style are all spelled `set`, since
    that's how a modification with any of them is written. A state's bit is
    explicit, so moving an entry doesn't change it. A component's own states
    have their names in its group.
  - The core gives the descriptions through functions (e.g.,
    `alia_style_describe_op`), not exported arrays. Exported data needs
    `dllimport` on Windows, and on Linux a program that uses an array keeps a
    copy at the size it had when the program was linked, so the array couldn't
    grow. Each function returns NULL past the end of its list, so a tool can
    walk the list without knowing its length.
- **Every formula in the lab survives this form.** Each one reads the same
  after being turned into steps and back. Of the 29,920 colors, 6 change by one
  step in one channel, since a step's numbers are 32-bit floats.
- **Arguments are passed without copying trees.** The lab evaluates numbers and
  colors first and passes the values, which are also the key for the result. If
  an argument is a paint or the recipe evaluates it in another scope, it
  passes the argument's formula along with what that formula's own parameters
  stand for.

**Declarations**

- **A symbol is a static declaration**: its group, its name in that group, its
  type, its parameters (for a recipe), its default definition, its source line
  and a pointer to a slot for its index, which works like a block type's slot.
- **A component is declared as a group**: the module, the name before the dot,
  its symbols (its fields and variants), what its contents get and the names of
  its own states. So the core knows what a component consists of. Tools can
  list it, a style can refer to it as a whole (see below), and "Resolving in
  the background" knows which fields to resolve. Symbols that don't belong to a
  component have groups as well (e.g., `text`).
- **A style is an array of modifications** (`alia_style_mod`), each with a
  symbol, a definition (a formula, a run-time constant or a nested style) and
  a source line. A modification can also stand for everything that a named style
  does. A flag on a modification makes popups keep its value, and one on the
  style makes it a base.
  - It's "modification" rather than "item" because what each one does is
    change the definitions from around the style. "Edit" suggested editing by
    hand, "change" is used too much for other things here, and "override" is
    already the word for a whole style that a component enters. The code
    shortens it to `mod`.
  - A symbol that refers to itself in its own definition is stored like any
    other reference. The core sees that it's the symbol whose definition is
    being evaluated (or applied) and uses the one that was replaced.
- **Declarations have to outlive the UI**, since the core keeps pointers to
  them. `alia_ui_set_theme` copies the styles that it's given, but not the
  formulas and the nested styles that they point to, which have to live until
  the theme is replaced. A theme that's loaded from a file owns those.
- **A modification can send a whole group back to the theme**:
  `reset(button)` means "the default buttons here", without knowing what there
  is to override. (lab)
  - A single symbol can go back as well (e.g., `reset(button.accent)`). If a
    group has the same name as a symbol, `reset` means the whole group, so
    `reset(text)` includes `text.muted`.
  - It goes back to the theme's definitions, or to Alia's if the theme has
    none. They're evaluated where they're used, so the buttons still follow the
    local `surface`. That's different from `theme(x)`, which is a value from
    the outermost scope.
  - For `surface` and `text`, it goes back to the window's, which are fixed.
  - It only affects the group. If `primary` has been redefined around it, the
    buttons still use that.
  - What's written after it adds to the theme's definitions.
- **C can declare all of this as static data by hand**, with macros for the
  steps. `draft_example.c` compiles with MSVC and Clang.

**Places**

- **The current place is up to four scopes with weights**, since a style that's
  asked for inside of a fade is a mix (see "States and contents"). It's one
  scope otherwise. Four covers a fade inside of a fade, and a deeper one jumps.
  A change of theme that fades during such a fade would also need more than
  four, so it jumps as well.
- **`alia_style_push`, `_push_named`, `_push_popup` and `_push_contents`
  enter a scope, and `alia_style_pop` leaves any of them.** A push applies to
  each scope in the mix.
- **A place in the UI keeps a record in the substrate for each scope that it
  enters** (agreed): the scope around it, a copy of the style and a counted
  reference to the scope. On a refresh, the push compares the first two. It
  only looks in the store if they've changed. Other passes compare nothing and
  don't need the style.
  - Recognizing an inline override this way takes about 6 ns. Finding it in
    the store by its content took about 21 ns, or 40 ns with 64 different ones
    in the same scope. For a named style, both take about 4 ns. (These are
    from a benchmark of the substrate with stand-ins for the scopes, for a
    formula of 6 steps.)
  - **A push can be given a key instead**, which has to change whenever the
    style does (e.g., the condition that picks between two accents). It's
    optional, since it isn't faster for an ordinary override: with one or 6
    steps, building the style and comparing it took 10 or 13 ns, and comparing
    a key without building the style took 12. It's worth it if the style takes
    work to make (e.g., a color that's computed from data). A key that doesn't
    change when it should leaves the old style in place, so development builds
    also compare the styles.
  - Getting the record and pushing are separate calls
    (`alia_style_scope_use` and `alia_style_push`), as they are for overrides
    now. So a push can be conditional without putting what's inside of it in a
    conditional block.
  - When a live value changes, the record moves on to another scope and lets
    go of the last one, so a drag doesn't leave more behind than the limited
    number of unused scopes that the store keeps.
- **`alia_ui_set_theme` takes a list of styles**, between passes.

**Memoized components**

Not tried. See "Memoized components" in
[passes_and_effects.md](passes_and_effects.md).

- **`alia_style_current_id` is a key for everything that a style can depend on
  at a place** (agreed). It's meant to be cheap rather than exact, since the
  goal is only to avoid refreshing everything on every frame. It's the
  number of the current scope, or of each one in a mix. Scopes are found by
  their definitions, so entering the same overrides again gives the same
  number, and any change around the component (a theme, an override, or the
  state of a button that it's in) gives another. It's the style part of the
  paint ID in `alia_context_ids`.
- **It can change when nothing that the component uses did** (e.g., the region
  sets another `roundness`, and the component only uses colors). The component
  then reruns for nothing, and its styles are found rather than resolved again.
  The evaluator knows which symbols each result read, so a component could
  compare only those, but that isn't worth it until it's shown to matter.
- **There's one ID for layout and paint**, so any change of style reruns the
  component. Whether the layout is still good is a separate question, which
  comparing the layout parts of the styles answers.
- **The weights of a mix aren't in it**, since a refresh doesn't depend on
  them. Output does, so content whose output is kept as well can't be reused
  while something around it is fading.
- **Records are what keep a skipped component's scopes alive**, since it
  doesn't enter them again.
- **A style that's passed to a memoized component is one of its arguments**, so
  it needs a value ID. That's the key in `alia_style_own`, or its content.

**Widgets**

- **`alia_style_use` and `alia_style_update` are separate calls**, like
  `alia_style_scope_use` and `alia_style_push`. The first only gets what the
  substrate keeps for one component: references to the scopes for its fields
  and its contents, and its states while they fade. The second takes the
  component's group, what its caller asks for and its states. It finds the
  scopes on a refresh, and it keeps the fade going on every pass. The split
  allows a widget to find out its states in between.
  - The weights of a mix aren't kept, since they change on each frame of a
    fade. They come from whatever is fading around the component.
- **A widget then asks for a field by its symbol**: `alia_style_pick(ctx,
  style, field)` for a paint, and one function each for colors and numbers.
  They take the component's states and its fade into account, so a widget can't
  draw something that disagrees with its contents.
  `alia_style_pick_in_states` is for parts with states of their own.
  - The first one that needs an outcome resolves it. Finding it again took 4 to
    6 ns in the lab, so widgets don't keep outcomes themselves.
- **A fade says what it blends**: everything, only the paint, or nothing.
  Whatever it doesn't blend jumps when the fade starts. Blending nothing also
  suits users who turn animations off.
  - A number says in its declaration whether it affects the layout, since
    "only the paint" depends on that. Any other number (e.g., a radius) counts
    as paint.
  - Blending everything needs a new layout on each frame of the fade, so it can
    come later.
- **A caller styles one widget through a last parameter that can be null**
  (agreed): `alia_style_own`, which holds a style and an optional key. It
  replaces the resolved style that widgets take there now. It has no place for
  a variant, since a style can apply one.
- **Fades are in the core, and so are the refreshes that contents need**
  (agreed). A component only supplies its states. The rules in "States and
  contents" are easy to get wrong, and every component with contents needs
  them.
- **Entering any scope sets the color of plain text**, as `text` in that place.
  It's worked out on every pass, so it follows a fade without a refresh.
- **Widgets that draw by state pick by state.** Alia's checkbox, radio button,
  toggle switch and slider currently take a struct with the colors for every
  state, so all of them have to be resolved ahead of time.
- **Popups carry what an override flags, not what a symbol's declaration
  does.** This replaces what was agreed on before (see "Base scopes").

**Tools**

- **The core has no tracing of its own.** It gives read access to scopes, their
  styles and their definitions, and `alia_style_evaluate` evaluates any part of
  a formula. The lab's viewer needs nothing else.
- **An argument is a value or a formula.** To evaluate part of a recipe's body,
  a tool has to say what the recipe was called with. Numbers and colors are
  passed as values. A paint isn't a value (only its parts are), so for one of
  those it passes the formula and what that's evaluated with.
- **`alia_style_find_symbol` finds a symbol by its name**, for theme files. It
  only knows the groups that have been used so far (see "Theme files and the
  editor").

**Other points**

- **Alia's own symbols are in one list** (`ALIA_STYLE_SYMBOLS` in
  `alia/abi/ui/styling/symbols.h`), and the C declarations, the C++ handles and
  the core's groups are generated from it. So C and C++ refer to the same
  symbols. The default formulas are written in C++, in the core's
  `symbols.cpp`, where each one is checked against the type in the list.
  - The symbols are exported data (e.g., `alia_style_primary`), unlike the
    descriptions of operations, because static data has to be able to hold
    their addresses.
  - Symbols that have no dot in their names (e.g., `primary`) are in a group
    with no name.
  - Release builds leave out the symbols' descriptions, unless the development
    features are on (like sites). A symbol points directly to its description,
    so the linker can't remove the text. The descriptions of operations,
    states, etc. are only reached through functions, so the linker drops them
    from programs that never call those functions.
- **On Windows, static data can't hold the address of something in another
  DLL.** If Alia is built as a DLL, each module compiles its own copy of the
  declarations that it uses, and the core matches them by name when they're
  registered. Alia isn't built as a DLL today.
- **The C names don't collide with the current system's**, so both can exist
  during the migration. In C++, `alia::color` already has names like `surface`
  and `lighten`, so the new handles are in a namespace of their own.

### Refinements to try

Proposed in review and agreed in principle, but untested. The C++ resolver
(see "Migration") is where each gets tried. Experience should settle them,
rather than more discussion.

- **Results that are shared between siblings.** Each result would be found by
  the definitions that it read, rather than only in the scopes around it. Two
  regions with another `roundness` would then share their colors, even if
  nothing around them had resolved those.
- **Conditions on values** (e.g., `when(a == danger, ...)` in a recipe), so
  that a theme can give one accent an exact color without specialization. It's
  fragile if two roles have the same color.
- **Checking a formula's types once**, when it's first used, rather than each
  time that it's evaluated. Evaluation is then simpler, and an error is found
  before anything depends on it.
- **An index of its own for each field that's drawn.** The lab gives each scope
  a table with an entry for every symbol, though only a few of them are ever
  picked there.
- **Both contrast limits at once.** An operation that takes two colors and a
  ratio for each would let a fill keep its label readable and stay visible
  against what it's on (see "Default formulas" in [styling.md](styling.md)).
- **Development builds check the contrast of every resolved paint** (its
  text against its fill), since a paint holds both. This would catch
  `solid(a) | with_text(...)` (see "Recipes").

### Formula steps

Favored, not settled. Today's color programs are a postfix stack machine whose
steps are small (get a channel, push an immediate, add, set a channel). The
DSL expands each operation into several: `lighten` is 4 steps, `lerp_l` is 7
and `strengthen` is 12.

- **There should be one step for each operation that an author writes** (a more
  CISC-like set). The reasons for small steps have gone away: a formula is
  only evaluated on a miss, so the cost of dispatch doesn't matter, while
  formulas are read by people and tools, compared and written to files.
- **A formula is a flat list of steps, with a fixed number of operands for each
  operation.** It can then always be turned back into the expression that it
  came from, so a tool can show `fill_of(soft(primary)) | lighten(0.1)` with a
  swatch after each operation. (The order is under "The C ABI".)
- **There are no stack operations** (dup, swap and drop), since they're what
  breaks that property. An intermediate value that's used twice gets a name
  and becomes a symbol.
- **Arithmetic remains available for unusual cases**, on scalar expressions
  (e.g., `set_lightness(lightness(text) * 0.5)`), without moving values
  between two stacks by hand.
- **Operands are expressions**, so `lighten(attention)` works as well as
  `lighten(0.1)`.
- **Recipes add three kinds of step**: a call, a parameter and reading a part
  of a paint. (How a call binds its arguments is under "The C ABI".)
- **Formulas are short this way.** Half of Alia's have 3 steps or fewer, 9 in
  10 have 12 or fewer, and the longest (`solid`) has 34.
- **Contrast is one operation, `contrast(color, ratio)`, against any color.**
  The current code has separate forms for a palette color, white and black. It
  moves the working color away from the other one. If the target can't be
  reached on that side, it stays there if it still has a minimum ratio and
  only crosses over otherwise. Choosing white or near-black text is a
  separate operation (`on(accent)`).
- **`legibility` is the overall setting for contrast** (agreed). It's the ratio
  that text should have, and it's 4.5 by default.
  - `legibility.minimum` is what a text color settles for when it can't reach
    its ratio and the background can't change. On a mid-tone surface, light
    text can get as far as white and still fall short. If it has the minimum
    there, it stays white, and if not, it becomes dark. So the color prefers
    the side of the background that it's already on.
  - The minimum is `legibility * 2 / 3`, so it's 3 by default, and raising
    `legibility` raises it too. WCAG's pairs for normal and large text are
    close to this (4.5 and 3, or 7 and 4.5).
  - *Rejected:* no minimum, so that text always changes sides when it can't
    reach its ratio. A solid fill can end up with exactly 4.5:1 against white,
    and a ghost button on it asks for 5.5:1, which neither side can reach. It
    would get dark text next to the fill's white text.
- **`solid.white_text_threshold` says when a solid fill has white text**
  (agreed). It's the ratio that the accent needs against white, before
  anything moves, for `on` to pick white over near-black. It's 3 by default.
  - The fill moves until the text is legible, so either choice works, and this
    is a matter of taste. At 3, it limits how far a fill is pushed to keep its
    text white. With no limit, a yellow accent (`#f2c037`) turns olive brown
    (`#947100`).
  - Above 4.5 or so, it favors near-black text, and some fills get lighter for
    it.
  - A theme can redefine `solid.text` instead. For example,
    `solid.text(accent) = text` makes labels follow the mode, and the fills
    move to suit them.
  - *Rejected:* `legibility.flip`, as part of `legibility`. The text is legible
    whichever way this goes.
- **The operations take these ratios as operands**, so Alia's formulas are what
  refer to the symbols.
  - *Rejected:* a `contrast` group for the ratios. `contrast` would have been
    both an operation and a group, and that took a special case in the list of
    symbols and in the C++ names.
- **Lightness is corrected near black** (Ottosson's `L_r`, which Okhsl also
  uses), in every operation that reads or changes it. OkLCh's lightness is
  nearly flat there, so a step that's visible elsewhere took a raised panel on
  black to `#010101`. Mixing otherwise stays in Oklab.
- **A color that isn't in sRGB loses chroma until it is, with a tolerance that
  shrinks near black.** The tolerance is needed because the line from gray to a
  pure blue leaves sRGB by a hair before it gets there. Without enough of it,
  darkening `#0000ff` a little gave `#0027e0`. A fixed one that's large enough
  for that draws a black that has some chroma as `#090000`. (The lab has a
  smaller fixed one, so it has both problems.)
- **`tint(surface, accent, t)` is an operation of its own.** It moves the
  color faster than the lightness, and it limits the saturation (chroma as a
  fraction of what sRGB allows at that lightness and hue). A plain mix gives
  dark tints the same chroma as light ones, which is far less of what's
  possible there. That's what made dark danger panels look brown.
- **Steps are evaluated as they're stored, and only where they're needed**
  (lab): the branch of a `when` that holds, and the parts of a paint that were
  asked for. Skipping an operand takes the number of steps in it. There's room
  for that in a step, since an operation with operands has no value of its own.
- **Verification gets simpler**, since the types and number of operands are
  fixed for each operation (see "Verifying data from outside the binary" in
  [memory_safety.md](memory_safety.md)).
- **The cost is a larger set of operations whose meaning is fixed in the
  core.** Changing what `strengthen` does changes every formula that uses it
  without changing the formulas themselves, so a baked sheet has to record the
  version of the operations that it was made with.

### Formulas built at compile time

Inline overrides run on every pass, so building their formulas there would cost
something even when nothing has changed. (`with_button_variant` has this
problem today.) In a prototype, a `consteval` version of `set` built the
formula in the compiler, with the syntax shown above. This is the cost of
entering a scope with a formula of 6 steps when nothing has changed, including
a stub in place of the core:

| | MSVC Release | MSVC Debug | Clang Release |
| --- | --- | --- | --- |
| no scope | 2 ns | 3 ns | 2 ns |
| built on every pass | 196 ns | 916 ns | 84 ns |
| built by the compiler | 7 ns | 17 ns | 6 ns |

- **The current DSL's functions can be made `constexpr` almost without
  change.** Copies of the headers compiled with both compilers.
- **An inline override is recognized by comparing its content** with the copy
  from last time, not by a hash that the compiler computes. In a second
  prototype (1,000 places, 6 steps), the comparison cost about 5 ns more for
  each inline override than comparing hashes:

  | | compare hashes | compare content |
  | --- | --- | --- |
  | MSVC Release | 6 ns | 11 ns |
  | MSVC Debug | 15 ns | 23 ns |
  | Clang Release | 4 ns | 8 ns |

  In return, there are no collisions to worry about, C needs no hash, and C++
  handles don't need to carry names. (A hash computed by the compiler has to
  use names, since the compiler can't know addresses, and hashing the name of
  an `extern` declaration in `consteval` doesn't compile on MSVC or Clang.)
- **The data has to be comparable byte for byte**: no padding, with unused
  entries zeroed. A nested style is compared deeply or needs a name.
- **A run-time number inside a formula doesn't compile.** The way to write it
  is to make the number a symbol: the formula says `lighten(attention)`, and
  the UI code says `set(attention, x)`. An override that only sets a symbol to
  a value needs no formula.
- **Inline formulas have a maximum length** (12 steps), since the steps are
  carried in the override. A longer one is written as a lambda without
  captures, as in `set(button.accent, [] { return ...; })`. Its steps are
  static data of exactly the right size.
- **MSVC gets unions wrong when a `consteval` function returns them** (as of
  19.43). It treats the first member as the active one, so a step count of 6
  silently became the bits of 6.0f. An inline formula stores the values of its
  steps as plain bits instead, and they're copied into real steps when the
  style is used.
- **The core's version costs somewhat more than the prototype's.** Making the
  override and comparing it with a copy takes 23 ns for a formula of 6 steps
  with MSVC and 12 ns with Clang (in Release, with a stand-in for the core's
  side). With MSVC, `apply(...) & set(...)` takes 43 ns, probably because
  joining modifications copies them. This is only paid on refreshes, and it's
  measured again once there are scopes.

### Resolving in the background

Not for the first version, but the design shouldn't rule it out. Resolution
is pure (it only reads scopes and the palette), and refresh is what finds the
styles that a frame needs.

- **Refresh queues the misses**, layout waits only for layout values, and
  drawing waits for colors.
- **Most of the benefit is in batches**, since misses are rare once the
  application is running: the first frame, and a theme change, where the new
  theme can be resolved while the old one is still drawn and then swapped in
  whole.
- **The contents' scopes for interaction states can be resolved as soon as
  refresh sees a component that can be hovered.**
- **What matters now is keeping asking separate from reading**, as
  `alia_style_use` and `alia_style_pick` are in the C ABI above.

### Typefaces

Later. `alia_font` is a typeface ID and a size, and the shell already maps
roles (e.g., sans and mono) to typefaces for each kind of surface.

- **A style holds a typeface role, not a typeface ID**, since the ID differs
  between a GPU surface and a DOM one. A role is a small index, and
  applications can add their own (by name, for theme files).
- **The size is an ordinary number** (e.g., `heading.size = text.size *
  1.5`).
- **The role table would move from the shell into the core.**
- **Both affect layout**, and a role can't be blended in a fade.

### The style viewer

A read-only development tool, built into the application like the pass log
overlay. It's part of the first slice (see "Migration"), because it's the test
of whether the system is as understandable as intended.

- **Pick a widget**, and see the contexts that it's in, its fields and their
  values. This is probably the main way in.
- **Trace a value** from a field back to what it's derived from, with a swatch
  for each step and the definition that won at each symbol (e.g.,
  `button.paint` from the inline scope, then `solid` from Alia's defaults).
- Later: a sheet for one named style at a time (with states that can be
  expanded), the list of what uses a symbol (including the recipes that use a
  recipe), links to the source (editors can open a file and line from a URL),
  and light and dark side by side.
- **It only knows about named styles that have run**, like the view of the
  substrate.

The lab has a first version that does the first two. What it settled:

- **A trace is the formula itself, not a list of what happened.** A formula
  that uses `|` is shown as a line for the value that it starts from and a line for
  each thing that the value goes through, with the value at that point. The
  first version listed what was read and worked out under the whole formula,
  and it wasn't clear that those were pieces of it.
  - A `when` that doesn't hold is grayed out in place, and so is whatever a
    `when` replaces.
  - A step that makes no difference (usually a `contrast` that was already met)
    says so instead of repeating the value.
  - What an operation is worked out from (e.g., both sides of a `mix`) is
    inside of its line, so a formula is short until something in it is opened.
- **Formulas are narrowed to the part that's being traced.** The fill of
  `paint(a, b)` is shown as `a`, and the fill of `button.look` as
  `fill_of(button.look)`. Otherwise, the trace of a fill would show the formula
  for the text as well.
- **Every value comes from the ordinary evaluator**, which doesn't know that
  it's being traced. Only the choice of what to show is separate. A trace goes
  one formula deep, and each symbol and call in it is a question that can be
  traced in turn, so a viewer only works out the lines that are open.
- **Definitions look different from expansions.** Opening a symbol or a call to
  a recipe shows where its definition is (the scope and the source line), and
  then the formula, starting with `=`. Opening any other expression just shows
  its parts. A definition that was replaced is shown the same way, grayed out.
- **Parameters are replaced by what was passed for them**, so the trace of a
  button's fill says `button.accent` and not `a`. This is always accurate,
  since a recipe's formula is evaluated where it's called. Only symbols and
  constants are substituted. Any other argument is shown as its value, or it
  would be repeated in full each time that the parameter is used.
- **Source lines are recorded by `set` and by each declaration**, through
  default arguments. A style that's made by a helper gets a line in the helper,
  so a helper has to pass its caller's line along if that's the useful one.
  Scopes are interned by value, so if two places set the same constant in the
  same scope, only the first one's line is known.
- **Opening lines is easier to follow than moving from page to page**, since
  the steps stay next to the value that they lead to. A formula that only reads
  one thing (e.g., `button.paint = button.look`) opens by itself.
- **The state buttons show the widget's current states** until one is changed,
  and changing one asks what would happen if the widget were in that state.
- **A widget describes itself** while it's being emitted: its name, its own
  scope, its states and its fields. So the viewer needs no list of widgets. It
  refers to the one that was picked by its element ID, which survives a change
  of theme when scopes don't.
- **A widget that's given a finished style can't say which state it's in.**
  Alia's own checkboxes and sliders are like that in the lab, so the viewer
  doesn't know when they're hovered. Forcing states covers it.
- **Formulas have to remember how they were written**, since `outline(accent)`
  and `accent | outline` are the same tree.

What it needs from the core:

- **Names, formulas and source locations in development builds**, for
  declarations and for inline overrides. (See "Sites" and "Modules and names"
  in [inspection.md](inspection.md).)
- **Formulas that can be shown as they were written** (see "Formula steps").
  A call to a recipe is shown as a call, with what it expands to.
- **Plain data to read**: the declarations, the store and the scope at each
  place in the UI.
- **Evaluation outside of the application's store**, for values that the
  application isn't using (e.g., the other mode, which `dark_mode(x)` and
  `light_mode(x)` already give). This is only needed for the later parts.
- **A theme of its own**, so that a broken theme doesn't break the tool. Its
  own styles are hidden by default. A second UI system would provide both (see
  "Inspecting the inspector" in [inspection.md](inspection.md)).

The mock-up (see "Migration") is a draft of this, with tracing, forced states
and a sheet.

It can grow into an editor, since a temporary change is just another override
in the outermost scope. What takes more design is keeping the result: copying
it as code first, and theme files later.

### Theme files and the editor

Later work. What's settled is what they must not do:

- **An editor's changes are overrides in a theme, by name.** They're never made
  in the code or in a baked sheet.
- **An editor adjusts the old definition by default**, so that an adjusted
  value keeps following what it's derived from. Replacing a formula with a
  fixed value is an explicit choice.
- **An override whose target no longer exists is reported**, not dropped
  silently.

What isn't settled is how a theme file finds a component that hasn't been used
yet, since the core only learns about a group when it's first used. Either
modules register their groups at startup, or names stay unresolved until
something uses them. The second makes it hard to tell a misspelled name from
one that hasn't come up.

### Prototypes

The first two were written in JavaScript, outside the repository, and they're
throwaway. The third is a lab, in C++.

- **The mock-up** is a web page with a sample of widgets, tracing, forced
  states and a sheet. It tested the default formulas with 20 palettes (see
  "Default formulas" in [styling.md](styling.md)).
- **The resolver** implements this document's model with nothing special for
  treatments: formulas as trees, scopes as tables, recipes looked up like
  other symbols, paints read part by part, and results shared by the scope
  that they depend on. Its colors matched the mock-up's in all 29,920
  comparisons (20 palettes in both modes, four kinds of regions and every
  state). It ran the cases above that are marked as such.
- **Both predate base scopes, forced modes, a component's two scopes and
  `raise`.** They had a `base` color, and a helper (`inside`) that built the
  contents' scope from it. A script with the mock-up's color math checked the
  new form of elevation (see "Elevation" in [styling.md](styling.md)) and
  measured what was wrong with the old one (see "Rejected").
- **The lab** has the whole model in C++, with Alia's widgets drawn from it.
  It's on the `style-model` branch of the `alia-labs` repo. To build it, clone
  that branch into `labs/style_model` in Alia's repo. It has base scopes,
  forced modes, the contents' scopes with fades, and popups. Of the 29,920
  colors, two differ from the JavaScript resolver's, by the smallest step in
  one channel. `alia_style_model_check` runs the cases and the timings.
  - It draws its own buttons and rows, since `alia_button_begin` doesn't let
    the caller know its state before its contents.
  - Any widget in the sample can be picked, to trace its fields (see "The style
    viewer"). The check traces every field in eight places, and each trace
    gives the same value as evaluating it does. The viewer uses the sample's
    theme, so a theme that's broken also breaks the viewer.
  - It also has the draft of the C ABI, and the check can put every formula
    through the draft's steps (see "The C ABI").

**The lab has two evaluators.** The first one (`model.cpp`) follows the design
as directly as possible, and it does the tracing. The fast one (`fast.cpp`)
does the same work differently. With the same color math, they agree exactly on
all 134,400 looks that the check compares (every field in ten places, seven
combinations of states and 40 palettes), including on which states each look
depends on. Nothing in the model had to change for this:

- Formulas are arrays of 16-byte steps, evaluated as they are (see "Formula
  steps").
- What's kept for a theme is in one arena with one hash table. The first
  evaluator made 521 allocations for the smaller screen below, and this one
  makes 119, most of which are for the scopes themselves.
- The parts of a paint are worked out together, and not by going through its
  whole definition once for each part.
- Trivial results (e.g., one symbol that's defined as another) aren't kept.
- The lightness for `contrast` is solved for, where the first evaluator
  searches for it in 20 steps. `tint` doesn't go through hues. These are the
  only differences in color: 4% of the looks are off by a level in 8 bits, and
  about 100 by more.
  - Of those, 75 are too close to tell apart. They're off by up to 7 levels in
    blue on a strong yellow, and by 2 levels elsewhere. The largest distance in
    Oklab is under 0.008, and about 0.02 is where a difference starts to be
    noticeable.
  - In the other 29, the surface is so dark that black only just reaches the
    required contrast or misses it, so a tiny difference decides which way to
    go. Both results have enough contrast. Any `contrast` can have a jump like
    this, however precisely it's worked out.

These are the times for resolving everything on a screen with 42 different
pairs of a scope and a component's style (six components in seven scopes), and
on one with 294 (seven regions on different surfaces). They're from Chrome on a
desktop, over and over.

| Screen | First evaluator | Fast evaluator |
| ------ | --------------- | -------------- |
| 42 pairs | - | 0.05 ms |
| 294 pairs | 0.80 ms | 0.40 ms |

- **Compiled natively**, the smaller screen takes 120 us with the first
  evaluator and 56 us with the fast one. In every interaction state, it's 214
  and 114 us. (With the first evaluator's color math, the fast one takes 74 us
  for the smaller screen.)
- **What's left is spread out.** About 40% is color math, and nothing else
  stands out.
- **A cache of the last colors that were converted to sRGB** saved another 8%.
  That wasn't worth having state in the color math.

`alia_style_model_timing` is a web page that measures this on any device.
These are from an old Android phone. The arithmetic is there to show how fast
the processor was running.

| When | 42 pairs | 294 pairs | 294, first evaluator | Plain arithmetic |
| ---- | -------- | --------- | -------------------- | ---------------- |
| over and over | 0.12 ms | 0.95 ms | 1.9 ms | 0.28 ms |
| right after a tap | 0.30 ms | 1.6 ms | 2.9 ms | 0.45 ms |
| during a light animation | 0.49 ms | 2.5 ms | 4.3 ms | 0.63 ms |
| after a pause, with nothing going on | 3.1 ms | 9.0 ms | 13 ms | 2.3 ms |

- **A phone slows down when there's little to do**, by a factor of 8 after a
  pause and 2 during a light animation. That's the processor, not the styles.
  A change of theme follows a tap, when it's running fast.
- **When nothing has changed**, the smaller screen takes 2 us on the phone and
  0.8 us on the desktop, so the first budget is met. One pick that's found
  again takes 5 ns natively.

## Rejected

- **A fixed pipeline** (roles, then treatments, then fields). The data flow
  has no fixed number of steps.
- **Settings as a separate kind of thing that can't be scoped** (today's vars
  and seeds). A round region in a sharp UI is as reasonable as a raised one,
  and recording what was read shows what it affects.
- **Formulas as C++ lambdas.** See "How the system is judged" in
  [styling.md](styling.md).
- **Types and general functions defined in the style language** (e.g.,
  structs with member lookup, or treatments as values that name a group of
  functions). They turn a mapping into a programming language, and the host
  language already is one.
- **Treatments only as C++ functions** that expand to plain formulas. A theme
  couldn't redefine a treatment everywhere, only the settings that it reads,
  and tools would only see the expansion.
- **`::` in names** (e.g., `button::paint`). It looks out of place outside of
  C++, and C++ can't have both `text` and `text::muted` when `text` is itself
  a symbol.
- **"Set" and "context" for what's now a style.** Both are used for other
  things (`set` also assigns a value, and Alia has plenty of contexts), and
  neither says that it's about styles in UI code.
- **`+` or `|` for joining the definitions in a style.** Formulas use both.
  With `+`, `roundness + 1` and `raised + set(...)` would do unrelated things,
  and with `|`, one line could have it at two levels with different meanings.
  `&` could be read as "only what's in both", but nobody has a use for that.
- **A keyword for the definition that's being replaced** (`previous`, or
  `self`). The compiler didn't know its type until the formula was finished,
  so checking it took a lot of bookkeeping, and in a recipe, it couldn't be
  used after a `|`. The symbol's own name has a type, and it reads like
  `x = x + 1`. The keyword did make it more obvious that a reference was to the
  old definition, and a symbol that refers to itself by accident is no longer
  reported as a cycle. (The lab still has `previous`.)
- **A choice between fast and accurate color math.** Nobody could see the
  difference, and the same theme would give different colors depending on the
  setting (and wouldn't match a baked sheet).
- **Families of symbols with a member for each role** (e.g., `soft(danger)`
  as a symbol of its own), with references to roles as values. Overriding a
  family and one member both needs rules of precedence like C++'s template
  specialization, and a recipe that takes a color doesn't need a role.
- **A variable for each part of a component's paint** (e.g., `button.border`
  as well as `button.paint`). It lets a theme's definition beat an inline one
  for that part, which is a second order of precedence. Redefining a recipe
  covers the need.
- **Flattening every formula into one program**, with each variable copied in.
  It repeats shared values (see "Resolution").
- **Fallback values while a style is resolved in the background.** They'd be
  complicated and visible as flicker. A miss has to be cheap instead.
- **Animating the mode (`dark`) for a change of theme.** It's a condition, not
  a number, and choices like `on()` would flip partway through. The results
  are blended instead.
- **Fading a change of theme by blending an image of the old frame with the new
  one.** It doesn't work for the DOM driver, and anything that's moving at the
  time would be drawn twice.
- **A foreground color that's separate from `text`, or another name for that
  part of a paint (e.g., `content`).** Both would always be set together, and
  one could be forgotten.
- **A flag on a symbol that makes popups carry it.** Whether a popup should
  keep a value depends on why it was overridden, not on what it is (see "Base
  scopes").
- **An escape hatch for "Alia's original definition"** (e.g., so that
  `outline` ignores a theme's `ghost`). Evaluating at the root doesn't do it,
  since the theme is there, and the hatch would stop themes from changing it.
- **Conditions on styles inside formulas** (`when(raised, ...)`). Every
  formula would have to know about every one of them.
- **A palette that's transformed for each region**
  (`alia_palette_elevate`). It leaves an unclear distinction between the
  palette before and after. With formulas, every name has exactly one value in
  a given scope.
- **Expanding every combination of a component's states for every field.**
- **Passing a component's state to its contents as bits**, with each child's
  style resolved for every combination. It needs a slot for each level of
  nesting and a rule for whose state is meant, the results multiply, and a
  fade has to be passed along as well.
- **A table that maps each child's resolved style to its replacement while a
  component is hovered.** A different scope for the contents does the same
  with nothing for children to look up.
- **Variants of the contents' scope that are made current while drawing**, so
  that hovering needs no refresh. Every nested scope had to swap in a variant
  of its own, each place had to remember a second scope, and `outer` meant two
  things (at rest when a scope was entered, and with the states in a variant).
  A refresh on the change is simpler, and the pipeline needs to support
  backward dependencies anyway.
- **A contents' scope that restarts elevation** (`inside(p)`, which set `base`
  to the fill and `elevation` to 0). A panel that was raised inside of a row
  took its direction from the row's fill, as if that were a new `base`. With 20
  palettes in both modes and three depths, it went the opposite way from a
  panel beside the row in 47 of 120 cases, and hovering the row reversed it in
  38 of 120.
- **Nesting the contents' scope inside of the one-widget override.** The
  override reached every component in the contents.
- **A `base` color with a text color to go with it**, as two more
  symbols that contents never set. `base(x)` gives both from the scope that's
  already there, and any other symbol as well.
- **Deriving `dark` from the colors.** It needs a threshold, which is a cliff
  for mid-tone backgrounds, and a condition that's computed from a value.
  Comparing the background with the text avoids the threshold only when both
  are constants, since the default `text` reads `dark`. Whoever sets up a
  background knows the mode.
- **A separate symbol for the user's preferred mode** (apart from `dark`).
  `theme(dark)` gives it from anywhere.
- **A second palette for the other mode, swapped in by the application.** The
  colors of the mode that isn't current would be out of reach, so a dark
  sidebar or an inverse section couldn't use them.
- **Swapping the surrounding colors as the standard `inverse`.** It needs
  nothing from the theme, but a text color often makes a poor background
  (Solarized's is a mid-gray), and a theme's designed other mode would go
  unused.
- **Two more symbols for the theme's background and text**, which only themes
  would set. `theme(dark_mode(x))` reaches the theme's own `surface` and
  `text`, and a theme can't set the wrong pair by mistake.
- **`theme(x)` as the theme's definition evaluated in the current scope**
  (like a symbol in its own definition). It would read whatever's set nearby,
  which is harder to predict, and it would look like `base(x)` while meaning
  something else.
- **Leaving `text` unset in a new base scope**, so that the nearest definition
  is evaluated with the new mode. That only works directly under the
  outermost scope.
- **A new base scope's text from `on(surface)`** when it isn't given. It's
  readable, but it isn't the theme's color.
- **Popups that inherit from where they're declared, by default.** Named styles
  set colors to suit their own surface (e.g., a banner redefines `primary` so
  that buttons show up on it), and nothing can tell those from overrides that
  are safe to carry. A popup would look different depending on where it was
  opened.
- **Choosing a popup's text from the mode alone** (near-white or near-black).
  It loses the theme's text color (Solarized's is far from black) and the one
  that a base scope was given.
- **Passing only a finished text color to the contents** (what
  `alia_button_begin` does now with the text color, and like CSS's
  `currentColor`). Nothing else inside can follow. Setting `text` along with
  `surface` keeps the convenience.
- **Evaluating a value in another state from within a formula** (e.g.,
  `during(pressed, fill)`, to choose a label that works on the pressed fill).
  Choosing the label first and limiting the fills makes it unnecessary (see
  "Treatments" in [styling.md](styling.md)).
- **Saturation as the main way to describe color** (as in Okhsl). Pale accents
  count as very saturated, so their dark tints came out vivid (Tokyo Night's
  selected row turned royal blue). It works as a limit (see `tint` above).
- **Selectors** for overrides that apply within a region. Nested
  redefinition covers them.
- **Themes that outrank the code.** Redefining recipes and named styles covers
  the need without a second order of precedence.

## Migration

1. Make throwaway prototypes, to test the default formulas with palettes that
   weren't chosen for them and to test the model on hard cases. This is done
   (see "Prototypes").
2. Write a C++ version of the resolver, to check that the syntax reads
   naturally, that a miss is cheap enough, and how trees, scope tables and keys
   are stored. This is done, with contents that follow their component, fades,
   popups and a basic viewer (see "Prototypes"). What's left is to try what's
   under "Refinements to try".
3. Settle the C ABI (see "The C ABI"). Its draft has been reviewed along with
   the rest of the design, and it has no open decisions. These parts haven't
   been tried in code: falling back when a
   definition has an error, counting references and dropping unused scopes,
   memoized components and fading a change of theme.
4. Build a first version in the core, up to a button on a sandbox page. It
   should cover a theme switch, `raised`, an inline override, a live value, a
   base scope with a popup inside of it, and a button whose contents follow it
   when it's hovered (including a fade), with their costs measured.
   - **The new system has its final names and places from the start** (agreed).
     What it replaces is in the `ui/old_styling/` directories, which shrink as
     widgets are ported. The button is converted in place, and its variants and
     recipes are deleted. Until the port is done, widgets don't match, but
     everything builds and the tests pass.
   - The pieces, in order: the color math (done), the declarations (done),
     writing formulas in C++ (done), the first symbols (done), writing styles
     in C++ (done), scopes and the store, the evaluator (values, then paints
     and recipes, then moving between scopes), themes and places, components,
     the button, fades, and popups.
   - The first symbols are the ones that the button needs. The others are added
     as the widgets that need them are ported.
   - The lab checks the core's evaluator against its own.
   - **What's left out at first** (agreed): the viewer (the lab's keeps
     working), falling back when a definition has an error (it panics and names
     the symbol, since the core can't report an error without stopping yet), and
     fades inside of fades (they jump, so a place is at most two scopes).
   - A theme's data has to be static at first.
5. Port the other widgets, and then delete what's left in `ui/old_styling/`:
   palette specs and completion, `alia_palette_elevate`, vars and seeds,
   generators and resolvers, style slots, override records and the tables in
   palette scopes. Add the viewer along the way.
6. Add the rest: theme files, the editor, baking, typefaces and
   state-dependent layout.

## Open questions

- **Can a theme change an inline override by matching its content** (e.g.,
  "wherever the code sets a button's paint to ghost")? It was part of the
  design, but now that a theme can redefine any recipe or named style, it may
  be unnecessary. It's the most fragile part, and it's deferred.
- **How far does a new `surface` reach?** Should `primary` itself change
  inside a callout, or only what's built from it? (The leaning is the latter.
  The mock-up worked that way. Only its banner, whose surface is the primary
  itself, had to redefine `primary`, and "Both contrast limits at once" under
  "Refinements to try" might remove that.)
- **Is a jump acceptable when a fade is interrupted by a third state?** An
  ordinary click does that if the button is released before the fade to its
  pressed look has finished.
- **What should a fade blend by default?** Only the paint is the likely answer.
  A theme should be able to choose this and the duration, but it isn't decided
  how (e.g., as symbols that the core reads).
- **How much of a frame can a live change take?** 10% (1.7 ms) for the larger
  screen on the old phone is the proposal. It takes 6% when the phone is busy
  and running fast, and 15% during a light animation, when the phone has
  slowed itself down because there's time to spare.
- Is a derived mode good enough for the inverse sections of a palette that
  only has one mode? It's only as good as the default formulas.
- **Will people remember to use `carry`?** A compact toolbar's density and a
  section's font don't reach its menus without it. Should development builds
  help, or should some helpers carry by default, as `raise` does?
- Should the four helpers that make a base scope be one, with the mode as an
  argument?
- **What are the variants called?** `secondary` says how important a button is,
  and `outlined` says how it looks, which stops being true if a theme changes
  it.
- If a theme fixes a role that's normally derived (e.g., `well`), it stops
  following raised panels. Is it enough for tools to store such a color as a
  difference from its formula?
- Can results be shared more widely than with the surrounding scope? (For
  example, two sibling scopes with different `roundness` and the same colors,
  under a parent that never resolved the style.) See "Refinements to try".
- **How should contrast be checked against a strong gradient?** Its average is
  enough for subtle ones.
- Which native escape hatch, if any, do formulas need? (The earlier proposal in
  [style_programs.md](style_programs.md) has a registered pure function.)
