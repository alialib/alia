# The Style Model

Status: proposal. What's under "Decisions" and "Contracts" is settled within
the proposal. None of it is built.

This covers how styles would be defined, changed, resolved and shown in tools.
It would replace the mechanisms in
[style_environment.md](style_environment.md) and
[resolved_styles.md](resolved_styles.md), which describe the current code, and
it supersedes [style_programs.md](style_programs.md). The goals that it serves
and the vocabulary that Alia would ship with are in [styling.md](styling.md).

In one sentence: **a style is a set of named formulas that any scope can
redefine, and widgets read the results and pick from them by state.**

The C++ in this document shows the intended shape. The exact spelling isn't
settled.

## Decisions

### Nodes and scopes

- **A node is a named value with a type and a default formula** (e.g.,
  `primary`, `roundness`, `elevation` or `button.fill`). Roles, settings and
  the fields of components are all nodes. There's no fixed number of stages
  between a palette and a widget, and no distinction between an input and a
  derived value. This replaces roles, vars, seeds and style fields as separate
  mechanisms.
- **Formulas are data**, for the reasons given under "How the system is
  judged" in [styling.md](styling.md). Formulas produce colors, numbers and
  anything else that a style holds (e.g., shape, type, depth and motion).
- **A node can also hold something other than a plain value**: a reference to
  another node, a whole treatment (e.g., a button's `paint` is
  `solid(danger)`) or a list of operations (e.g., the shared rule
  `interaction`).
- **There's one operation: overriding a node for a scope.** The kinds of
  override differ only in where they reach and when they're in effect:

  | Override | Reach | In effect |
  | -------- | ----- | --------- |
  | theme | the whole UI (the outermost scope) | always |
  | context (e.g., `raised`) | a region, through a reusable, named set of overrides | always |
  | inline | a region or one widget, written where it's used and unnamed | always |
  | transient | the contents of a component (e.g., a button) | while it's hovered, fading, etc. |

  The first three are entered on refresh. Transient overrides come and go
  between refreshes, which takes an extra mechanism (see "Transient
  overrides").

- **The innermost definition wins.** There are no selectors and no
  specificity.
- **References are late.** A name in a formula means that node's value in the
  scope where the result is needed, not where the formula was written. This is
  what makes an override of `primary` reach everything that's derived from it.
- **`previous` is the formula that an override replaces, evaluated in the
  current scope.** So it keeps adapting (e.g., `set(button.fill, previous |
  lighten(0.1))`). It's the usual choice for adjusting a look.
- **`outer(x)` is `x` evaluated in the surrounding scope, at rest** (i.e., not
  hovered or pressed). It becomes a constant when the scope is entered, like a
  function argument. It's needed wherever an override would otherwise depend on
  itself, as in `set(base, outer(soft(danger).fill))`.
- **The lightness mode is a node.** A condition on it (e.g.,
  `when(dark, ...)`) is settled when a formula is evaluated.

### Contexts

```cpp
ALIA_STYLE_CONTEXT(raised, set(elevation, outer(elevation) + 1))
ALIA_STYLE_CONTEXT(inactive_pane, set(attention, 0.5f))

with(ctx, inactive_pane, [&] { ... });                       // named
with(ctx, set(roundness, 0.8f), [&] { ... });                // inline
button(ctx, "Save", save, set(button_style::border, none));  // one widget
with(ctx, set(primary, accent_signal), [&] { ... });         // a live value
```

- **The definition of a context is itself something that a scope can
  redefine.** That's how a theme changes what `raised` means, and also how it
  changes what `raised` means inside a card:

  ```cpp
  set(card, previous + set(raised, set(elevation, outer(elevation) + 2)))
  ```

  The override applies at any depth inside a card, and tools can show it as
  `card / raised`. Inline overrides work the same way (e.g., a borderless
  button inside a card).
- **Containers enter a named context of their own** (cards, panels, dialogs),
  even if it's empty by default. Otherwise, a theme has nothing to attach such
  an override to.
- **Contexts should change inputs, not results.** This is advice, and the core
  doesn't enforce it. `raised` only changes `elevation`, so that number is all
  that accumulates when panels are nested. Formulas don't test which context
  they're in. They depend on the inputs that it changes.
- **Elevation isn't special to the core.** It's a number in the standard
  vocabulary (see "Elevation" in [styling.md](styling.md)).

### Names

- **A name is required when something outside the formula refers to it** (other
  code, a theme or a tool). Intermediate steps and inline overrides don't need
  one.
- **Names are qualified by module** (e.g., `alia.raised` and `acme.raised`),
  in step with their C++ namespaces, so that two modules never collide. Code
  refers to a declaration, so a misspelled name is a compile error. The string
  is for themes, IDs and tools.
- **A theme can change an inline override by matching its content** (e.g.,
  "wherever the code sets a button's border to none"). The theme doesn't
  outrank the code. It changes the inline override itself, the way it changes
  what `raised` means.
  - Identical inline overrides are changed together.
  - If the code's version changes, the theme's override no longer matches and
    is reported.
  - One with a live value has no fixed content, so it needs a name.
  - Giving it a name (i.e., making it a context) makes the match sturdy.

### States

- **State is the one thing that's separate from the nodes**, because it
  changes between refreshes, after formulas have been evaluated.
- **State rules are ordinary operations, applied in order**, so later ones
  take precedence:

  ```cpp
  surface
      | interaction
      | when(selected, soft(primary).fill)
      | when(error, soft(danger).fill)
  ```

  `interaction` is a shared rule for hovered, pressed and disabled. An
  operation that isn't in a `when` applies to every state.
- **A treatment's states come along with it.** `soft(primary).fill` already
  reacts to the pointer, so `interaction` goes before the `when` above.
  After it, it would apply twice.
- **A component declares its own states** (e.g., `selected`) next to its
  fields. The universal ones (hovered, pressed, focused, focus visible,
  dragged and disabled) are Alia's.
- **Each field is expanded over the outcomes of its own rules only**, when
  it's resolved. The fill above takes 12 values (three outcomes for `selected`
  and `error`, times four for `interaction`), and fields without rules take
  one. The conditions are stored beside the values, so drawing tests
  conditions and picks a value. It never runs a formula. Expansion has a
  limit, and exceeding it is an error.

### Components

A component declares its states and fields once:

```cpp
#define SPOT_CARD_STATES(X) X(selected) X(error)

#define SPOT_CARD_FIELDS(X)                                                   \
    X(color, fill,                                                            \
      surface | interaction | when(selected, soft(primary).fill))             \
    X(color, border, style::border | when(error, danger))                     \
    X(scalar, radius, shape::medium)                                          \
    X(layout_scalar, padding, spacing::medium)

ALIA_STYLE(spot_card_style, SPOT_CARD_STATES, SPOT_CARD_FIELDS)
```

Then it asks for the result and supplies its state:

```cpp
auto const& style = use_style<spot_card_style>(ctx);
// ... lay out the contents, inset by `style.padding` ...
if (alia_is_draw_pass(ctx))
    draw_box(ctx, id, box, style, interaction_state(ctx, id)
        | state_if(selected, spot_card_style::selected));
```

- **The declaration generates everything else**: the nodes (so that themes can
  override `spot_card.fill`), the resolved struct and the schema for tools.
  There are no generators or resolvers for each component.
- **A component doesn't mention themes, elevation or overrides.**
- **The built-in widgets are declared the same way**, so promoting a custom
  component to the same standing takes no further work.
- **Declarations are static and get an index for the whole process on first
  use**, like block types (see "Block types" in
  [substrate.md](substrate.md)). There's no limit on their number.

### Resolution

- **Entering a scope normally evaluates nothing.** Two things decide which
  scope is entered: the surrounding scope and the ID of the overrides. Each
  place in the UI remembers both, along with a handle to the scope. If neither
  has changed, the handle is still good. This is only checked on refresh
  passes, and other passes use the handle.

  | Overrides | ID |
  | --------- | -- |
  | a named context | its declaration |
  | a live value | the node and the signal's value ID, compared exactly |
  | a constant inline override | a hash of its content |

- **External changes arrive through the surrounding scope.** A theme change
  gives the outermost scope a new identity, and everything below it notices on
  the next refresh.
- **Scopes and resolved styles live in a central store.** A scope is found by
  the overrides that are in effect in it, not by the route that led there. So
  two panels at the same elevation share a scope, and switching back to an
  earlier theme finds what's already there. This replaces the cache table in
  each palette scope.
- **A style is resolved once for each scope that asks for it.** After that,
  asking for it is a comparison and a pointer.
- **Evaluation records which nodes were read.** If none of a scope's overrides
  touch them, the surrounding scope's result is reused. So a change of
  `roundness` doesn't resolve any colors again.
- **A live value gets a scope that belongs to its place in the UI.** It's
  overwritten in place rather than added to the store, and so are the scopes
  nested inside of it. A live value for the whole UI (e.g., an accent slider)
  goes through the store like any theme change.
- **Animation blends two resolved paints.** It doesn't run formulas. (For the
  contents of something that's animating, see "Transient overrides".)
- **Paint that's computed outright** (e.g., a heat map's cells) is passed to
  the drawing call directly and bypasses all of this.
- **Resolved styles have a layout part and a paint part.** A theme change that
  leaves the layout part as it was doesn't cause a relayout.

### Transient overrides

Some changes of state have to reach the contents of a component (e.g., the
icons and badges inside of a button that's hovered), and they happen between
refreshes, after the contents have resolved their styles. So the component
pushes a **transient override** for its contents while it draws. It has the
same meaning as any other override, but it's applied through a table.

- **The table maps resolved styles to their replacements.** A child already has
  its usual one, which is the key. If no transient override is active (which is
  nearly always), the cost is one pointer check for each component that's
  drawn. If one is, the cost is a lookup. A child keeps nothing extra for this.
- **A replacement is the same component resolved in a variant of the contents'
  scope.** Usually, the contents are in a scope like `set(base,
  outer(button_style::fill))`. The variant evaluates that `outer` in the
  button's current state rather than at rest. So there's nothing new to
  define, and the result is an ordinary entry in the store.
- **Only combinations that occur are resolved**, on first use. States don't
  multiply through nested scopes ahead of time.
- **A state belongs to the component that pushes the override.** A danger
  callout uses `soft(danger).fill`, which reacts to being hovered, but nothing
  in a callout is hovered and it pushes nothing, so it costs nothing.
- **A fade is a transient override that blends.** It holds the two variants and
  the progress between them. The first child to ask for a given style in a pass
  causes the blend, and the rest of the pass reuses it. Children can't tell a
  fade from any other override.
- **The same mechanism covers changes that a refresh makes.** When a row is
  selected, its contents' scope changes on the refresh, and a transient
  override can fade them from the old scope. One at the root would fade a
  change of theme.

States that are known on refresh (e.g., selected, checked, error and normally
disabled) don't need any of this. The contents' scope is just the one for the
current value.

### States that affect more than paint

Resolving a style shows which parts of it depend on state. What a change of
state causes follows from that:

| What depends on the state | When the override is active | What a change causes |
| ------------------------- | --------------------------- | -------------------- |
| the component's own paint | not needed | output |
| the contents' paint | drawing | output |
| layout (its own or the contents') | refresh and every later pass | a refresh |

- **Layout could go through the same mechanism**, but layout nodes copy their
  values (e.g., padding) during refresh, so the override has to be active by
  then. The state also has to be fixed for the frame, so that every pass agrees
  on it. That makes it a backward dependency (see "Backward dependencies" in
  [passes_and_effects.md](passes_and_effects.md)), and state assumptions are
  the mechanism.
- **This can come later**, and only the styles that need it pay for it. Until
  then, transient overrides only affect paint, but their design shouldn't
  assume so.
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
  application against a sheet and report each miss. States don't need coverage,
  since resolving a style covers all of the component's own, but every dialog
  has to be opened. The recording has to add the variants that transient
  overrides use, since no run will hover everything.

## Contracts

- **A cycle is an error.** (For example, `border` is derived from `text.muted`,
  and a theme derives `text.muted` from `border`.) It's found during evaluation
  and reported by name, and the override that closed it is ignored.
- **The hash of an override only finds its entry.** The store and theme
  matching compare the content as well, so a collision there is harmless. The
  check at each place in the UI only compares IDs, and development builds
  compare the content there too.
- **The ID of a live value is never hashed**, and the kinds of ID are kept
  distinct so that one can't be mistaken for another.
- **Formulas are pure.** They only read nodes.
- **A transient override that's only active for drawing can't change layout.**
  Development builds should report a replacement whose layout part differs.

## Proposals

### Formula steps

Favored, not settled. Today's color programs are a postfix stack machine whose
steps are small (get a channel, push an immediate, add, set a channel). The
DSL expands each operation into several: `lighten` is 4 steps, `lerp_l` is 7
and `strengthen` is 12.

- **There should be one step for each operation that an author writes** (a more
  CISC-like set). The reasons for small steps have gone away: a formula is
  only evaluated on a miss, so the cost of dispatch doesn't matter, while
  formulas are read by people and tools, hashed, compared and written to
  files.
- **The form stays postfix, with a fixed number of operands for each
  operation.** A list of steps can then always be turned back into the
  expression that it came from, so a tool can show `soft(primary).fill |
  lighten(0.1)` with a swatch after each operation.
- **There are no stack operations** (dup, swap and drop), since they're what
  breaks that property. An intermediate value that's used twice gets a name
  and becomes a node.
- **Arithmetic remains available for unusual cases**, on scalar expressions
  (e.g., `set_lightness(lightness(text) * 0.5)`), without moving values
  between two stacks by hand.
- **Operands are expressions**, so `lighten(attention)` works as well as
  `lighten(0.1)`.
- **Contrast is one operation, `contrast(color, ratio)`, against any color.**
  The current code has separate forms for a palette color, white and black. It
  moves the working color away from the other one. If the target can't be
  reached on that side, it stays there if that's still readable (3:1) and
  only crosses over otherwise. Choosing white or near-black content is a
  separate operation (`on(accent)`).
- **Lightness is corrected near black** (Ottosson's `L_r`, which Okhsl also
  uses), in every operation that reads or changes it. OkLCh's lightness is
  nearly flat there, so a step that's visible elsewhere took a raised panel on
  black to `#010101`. Mixing otherwise stays in Oklab.
- **`tint(surface, accent, t)` is an operation of its own.** It moves the
  color faster than the lightness, and it limits the saturation (chroma as a
  fraction of what sRGB allows at that lightness and hue). A plain mix gives
  dark tints the same chroma as light ones, which is far less of what's
  possible there. That's what made dark danger panels look brown.
- **References to nodes are values that a node can hold.** A danger button is
  `set(button_style::accent, danger)`, and `accent` has to hold *which role* it
  is, not its color. Otherwise, a theme's override of `solid(danger)` wouldn't
  reach that button.
- **Verification gets simpler**, since the types and number of operands are
  fixed for each operation (see "Verifying data from outside the binary" in
  [memory_safety.md](memory_safety.md)).
- **The cost is a larger set of operations whose meaning is fixed in the
  core.** Changing what `strengthen` does changes every formula that uses it
  without changing any of their hashes, so a baked sheet has to record the
  version of the operations that it was made with.

### Parameterized nodes

Favored, not settled. A treatment like `soft(accent)` takes a role.

- **It's a family of nodes with one member for each role that it's used with**,
  named accordingly (e.g., `soft(danger).fill`). A theme can override the
  family or one member.
- **Formulas refer to it by name rather than expanding it**, so that tools show
  it as written and overriding it has an effect.
- **The argument has to be a reference to a node**, since the member needs a
  name. To use an arbitrary color, declare a node for it.

### Formulas built at compile time

Inline overrides run on every pass, so building their formulas there would cost
something even when nothing has changed. (`with_button_variant` has this
problem today.) In a prototype, a `consteval` version of `set` built the
formula and its hash in the compiler, with the syntax shown above. This is the
cost of entering a scope with a formula of 6 steps when nothing has changed,
including a stub in place of the core:

| | MSVC Release | MSVC Debug | Clang Release |
| --- | --- | --- | --- |
| no scope | 2 ns | 3 ns | 2 ns |
| built on every pass | 196 ns | 916 ns | 84 ns |
| built by the compiler | 7 ns | 17 ns | 6 ns |

- **The current DSL's functions can be made `constexpr` almost without
  change.** Copies of the headers compiled with both compilers.
- **A run-time number inside a formula doesn't compile.** The way to write it
  is to make the number a node: the formula says `lighten(attention)`, and the
  UI code says `set(attention, x)`. An override that only sets a node to a
  value needs no formula.
- **Inline formulas have a maximum length** (12 steps in the prototype), since
  the steps are carried in the override. Longer ones need a named context.

### The style viewer

A read-only development tool, built into the application like the pass log
overlay. It's part of the first slice (see "Migration"), because it's the test
of whether the system is as understandable as intended.

- **Pick a widget**, and see the contexts that it's in, its fields and their
  values. This is probably the main way in.
- **Trace a value** from a field back to what it's derived from, with a swatch
  for each step and the override that won at each node.
- Later: a sheet for one context at a time (with states that can be expanded),
  the list of what uses a node, links to the source (editors can open a file
  and line from a URL), and light and dark side by side.
- **It only knows about contexts that have run**, like the view of the
  substrate.

What it needs from the core:

- **Names, formulas and source locations in development builds**, for
  declarations and for inline overrides. (See "Sites" and "Modules and names"
  in [inspection.md](inspection.md).)
- **Formulas that can be shown as they were written** (see "Formula steps").
- **Plain data to read**: the declarations, the store and the scope at each
  place in the UI.
- **Evaluation outside of the application's store**, for values that the
  application isn't using (e.g., the other mode). This is only needed for the
  later parts.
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
- **An editor adjusts through `previous` by default**, so that an adjusted
  value keeps following what it's derived from. Replacing a formula with a
  fixed value is an explicit choice.
- **An override whose target no longer exists is reported**, not dropped
  silently.

## Rejected

- **A fixed pipeline** (roles, then treatments, then fields). The data flow
  has no fixed number of steps.
- **Settings as a separate kind of thing that can't be scoped** (today's vars
  and seeds). A round region in a sharp UI is as reasonable as a raised one,
  and recording what was read shows what it affects.
- **Formulas as C++ lambdas.** See "How the system is judged" in
  [styling.md](styling.md).
- **Conditions on contexts inside formulas** (`when(raised, ...)`). Every
  formula would have to know about every context.
- **A palette that's transformed for each region**
  (`alia_palette_elevate`). It leaves an unclear distinction between the
  palette before and after. With formulas, every name has exactly one value in
  a given scope.
- **Expanding every combination of a component's states for every field.**
- **Passing a component's state to its contents as bits**, with each child's
  style resolved for every combination. It needs a slot for each level of
  nesting and a rule for whose state is meant, the results multiply, and a
  fade has to be passed along as well.
- **Passing only a finished content color to the contents** (what
  `alia_button_begin` does now with the text color, and like CSS's
  `currentColor`). It's simple, but nothing else inside can follow.
- **Evaluating a value in another state from within a formula** (e.g.,
  `during(pressed, fill)`, to choose a label that works on the pressed fill).
  Choosing the label first and limiting the fills makes it unnecessary (see
  "Treatments" in [styling.md](styling.md)).
- **Saturation as the main way to describe color** (as in Okhsl). Pale accents
  count as very saturated, so their dark tints came out vivid (Tokyo Night's
  selected row turned royal blue). It works as a limit (see `tint` above).
- **Selectors** for overrides that apply within a context. Nested redefinition
  covers them.
- **Themes that outrank the code.** Changing the code's inline overrides by
  content covers the need without a second order of precedence.

## Migration

1. Make a throwaway mock-up of a style editor as a web page, to test whether
   the default formulas work with palettes that weren't chosen for them. This
   is done, and the results are in "Default formulas" in
   [styling.md](styling.md). It ran formulas written as text in this document's
   syntax. It didn't cover transient overrides, parameters for anything but
   roles, or `card / raised`.
2. Design the C ABI for declarations, overrides and scopes.
3. Build a thin slice beside the current system: nodes, scopes, the store, the
   button and a viewer that can pick a widget and trace a value. It should
   cover a theme switch, `raised`, an inline override, a live value and a
   button whose contents follow it through a transient override (including a
   fade), with their costs measured.
4. Port the other widgets, filling in the viewer along the way, and then
   remove the current system: palette specs and completion,
   `alia_palette_elevate`, vars and seeds, generators and resolvers, style
   slots, override records, the tables in palette scopes and button variants.
5. Add the rest: theme files, the editor, baking and state-dependent layout.

## Open questions

- What does the C ABI look like? It has to be settled before the slice.
- **How far does a new `base` reach?** Should `primary` itself change inside a
  callout, or only what's built from it? (The leaning is the latter. The
  mock-up worked that way. Only its banner, whose `base` is the primary
  itself, had to redefine `primary`.)
- **How do overlapping fades work?** (For example, a button that's fading
  inside of a card that's also fading.) Blending each level properly doubles
  the work for each one.
- **Where do the variants for live values live?** A scope with a live value
  belongs to its place in the UI rather than the store, so a transient override
  that covers one can't use ordinary store entries.
- Does a component push a transient override whenever it's hovered, or only if
  it can tell that its contents would look different?
- When are scopes and resolved styles dropped from the store?
- Is `previous` the right name? (`self` was considered.)
- How is a reference to a node encoded in a step? The compiler has to be able
  to produce it, and its contribution to the hash has to be the node's name
  so that hashes are the same in every build. (The prototype used small
  indices, which aren't.)
- If a theme fixes a role that's normally derived (e.g., `well`), it stops
  following raised panels. Is it enough for tools to store such a color as a
  difference from its formula?
- What's the limit on the expansion of a field, and what does a component do
  when it needs more?
- Can results be shared more widely than with the surrounding scope? (For
  example, two sibling scopes with different `roundness` and the same colors,
  under a parent that never resolved the style.)
- Which native escape hatch, if any, do formulas need? (The earlier proposal in
  [style_programs.md](style_programs.md) has a registered pure function.)
