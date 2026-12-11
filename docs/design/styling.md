# Styling: Goals and Direction

Status: proposal. The goals under "Decisions" are settled. Everything under
"Proposals" is unbuilt, and most of it is direction rather than design.

This covers what the style system is for and the direction that follows from
that: the ladder of knobs, treatments, promoting components and prebaking. The
mechanisms are in [style_environment.md](style_environment.md) (palettes, vars
and seeds), [resolved_styles.md](resolved_styles.md) (resolution and caching)
and [style_programs.md](style_programs.md) (field definitions, states and
rules). Terms are in [glossary.md](glossary.md).

## Decisions

### Goals

- **A developer can build a good-looking UI without a designer**, while
  thinking mainly about the UI's structure and logic. Nested panels are
  visually distinct, buttons have consistent colors, and light and dark modes
  both work, without the developer choosing a color.
- **There are a handful of built-in themes to pick from.**
- **There are obvious knobs for adjusting the result, at several levels of
  granularity** (see "The ladder of knobs").
- **Custom components have obvious places to get colors and obvious ways to
  adjust them**, so that a custom component looks good and sits well with the
  surrounding theme.
- **A custom component can be promoted to the same standing as a built-in
  one**: reusable, themed, overridable and visible to the tooling. (This is "No
  privileged access" in [principles.md](principles.md), applied to styling.)
- **All of this is fast and can be inspected in low-level terms.**
- **A designer isn't required, but the architecture must support one.** A
  designer goes through the same system, building color programs in a tool
  rather than in code. That may take layers on top of the core, but not a
  different core.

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

## Rejected

- **A hand cursor over buttons and other controls.** Controls keep the normal
  arrow (`ALIA_CURSOR_DEFAULT`), as they do in desktop toolkits. The hand
  (`ALIA_CURSOR_HAND`, see "The native layer" in
  [display_lists.md](display_lists.md)) is for links.
- **Making resolved styles the whole normative interface, with color programs
  as one replaceable producer.** With promotion and inspection as goals,
  programs are part of the model. What survives is that the resolver may be
  optional at run time (see "Prebaked styles").

## Proposals

### The ladder of knobs

Not settled. The mechanisms exist (or are proposed) in the other style
documents, but nothing says which one to reach for. From the widest scope to
the narrowest:

| Knob | Scope | Example |
| ---- | ----- | ------- |
| theme and lightness mode | the whole UI | picking a built-in theme |
| seeds and the palette spec | the whole UI's proportions and colors | rounder corners, a different accent hue, a brand's colors |
| vars | how colors are derived everywhere | how much hovering strengthens a color |
| a slot's default (`alia_style_set_default`) | every instance of one kind of component | all buttons are outlined |
| a scoped palette | a region | an elevated panel, an inverse section |
| an override for a slot | one kind of component within a region | danger buttons in a dialog's footer |
| a resolved style passed to a call | one instance | a single button with its own colors |

- **Each knob should be reachable without understanding the ones below it**,
  and the documentation should present them in this order.
- **Inputs** (proposed in [style_programs.md](style_programs.md)) aren't a
  rung of their own. They're how the override and per-call rungs stay cheap.

### Treatments

- **A treatment is a shared field definition with a name** (e.g., an accent
  fill with its states, a quiet outline, the content color on an accent fill).
  [style_programs.md](style_programs.md) already shares definitions between
  variants, so the mechanism is there. What's missing is a standard, named set.
- **Custom components reach for treatments first**, palette roles second and
  immediate colors last. Today, widgets repeat idioms from raw operations
  (the checkbox writes the same disabled fade four times).
- **Treatments are how a tweak stays in keeping with the theme**, since
  adjusting a treatment's inputs keeps its derivation.
- **"Role" means a palette entry** (e.g., PRIMARY or SURFACE), as it does in
  other design systems. These were called roles here before, which collided
  with that meaning. (See "Palette specs" in
  [style_environment.md](style_environment.md) for the stages from a palette
  spec down to a component's style.)

### Promotion

Today, a third-party slot takes `alia_style_slot_add` with a generator
callback, `alia_style_slot_set_resolver` with a resolver callback and
regenerating the defaults, for each UI system, and the returned ID has to be
kept somewhere. A built-in widget hand-writes a style struct, a resolved twin,
a generator, a resolver and three accessors (about 100 lines in
`alia/abi/ui/library.h`).

- **A component declares its style once, as a schema** (an X-macro list, per
  [c_abi.md](c_abi.md)): each field's name, type, default and whether layout
  reads it. The style struct, the resolved twin and a schema table are
  generated from it. The schema also carries the slot's state bits and serves
  the tooling (see "Let the style system describe itself" in
  [roadmap.md](roadmap.md)).
- **There are no generators or resolvers per component.** Color defaults refer
  to treatments and geometry defaults are scalars on seeds, so the defaults are
  data. One generic resolver walks the schema. (A custom resolver could
  remain as an escape hatch.)
- **The same declaration serves three rungs.** A component can use treatments
  inline (no style of its own), then use a local schema that caches its own
  resolution, then register that schema as a slot. Promotion is the last step,
  and it should be one line that brings overrides, inspection and baking with
  it.
- **Slot indices are assigned for the whole process on first registration and
  kept in the schema object**, as block type indices are kept in their
  sites' slots. Tables
  in each UI system are indexed by them. This removes the bookkeeping of IDs
  per UI system and the fixed limit of 64 slots
  (`ALIA_STYLE_SLOT_MAX`), which a complete component set plus third-party
  and promoted components would exceed.
- **The built-ins are declared the same way.**

### Prebaked styles

- **A release build can carry its resolved styles as constants**, and the
  resolver (and the color program system behind it) becomes optional at run
  time. Most applications use a fixed set of themes and variants, so
  everything they resolve is known ahead of time.
- **Baking is the existing cache, filled ahead of time.** The tables for each
  palette scope in [resolved_styles.md](resolved_styles.md) arrive filled and
  const, and the resolver is a hook that's called on a miss. Without the
  hook, a miss is an error. There's one path for consuming styles, so
  development and release builds don't diverge.
- **It's the same pattern as precompiled block types** (see
  [substrate.md](substrate.md)): discover at run time in development, record,
  feed the results back as constants, and fall back (or fail, in a strict
  mode) on a miss.
- **A sheet is a resolved palette plus the resolved styles of every slot**,
  and each derivation (elevating, inverting, a constant variant) is an edge
  from one sheet to another. A nested panel is then just another sheet, and a
  baked palette push is a table lookup.
- **Rule masks remain the encoding of resolved styles.** A miss resolves
  every combination of stage outcomes (see
  [style_programs.md](style_programs.md)), which is what makes a resolved
  style complete and therefore bakeable.
- **A designer's tool is another front end to the same programs**, and baking
  is the last step either way.

What this requires:

- **Keys that are stable across runs.** Environment serial numbers come from
  a counter. Baking needs a key made from the theme, the mode and the chain
  of derivations.
- **Widgets never read raw styles.** [style_programs.md](style_programs.md)
  restricts raw reads to refresh passes. This restricts them to the
  resolver.
- **An override push can't require the raw style.** The proposed push borrows
  a raw style on every refresh pass, and the C++ wrappers rebuild it in
  scratch. A baked build has no use for it, so the push should take the ID
  and only ask for the style on a miss.
- **Continuous inputs need the resolver.** A hue slider, an accent chosen by
  the user or a theme editor can't be baked. A strict build should report
  that clearly.
- **A test that compares baked and live resolution**, which would also catch
  a program that reads something its key doesn't cover.

### Tone vars that don't depend on the mode

- **The system shouldn't need separate light and dark defaults for any var.**
  Five do today (`MATCH_STEP`, `INVERSE_STEP`, `MATCH_CHROMA`,
  `INVERSE_CHROMA` and `DARK_L`). Each var now holds a value for each mode,
  and a palette is resolved with the values for its own mode (see "Style
  vars" in [style_environment.md](style_environment.md)), so a pushed palette
  of the opposite mode gets the right values. But every var with two values
  is two things to tune, and a theme has to set both.
- **The direction is already independent of the mode**, since the steps go
  from the surface toward the text. Only the magnitudes differ.
- **Lightness steps could become contrast targets against the surface.** An
  `ensure_contrast` operation and a `CONTRAST_TARGET` var already exist. This
  would also guarantee legibility, which the goals want.
- **Chroma could be a fraction of the gamut at that lightness and hue** (the
  OKHSL direction).

## Open questions

- What's the standard set of treatments, and how many are there?
- Is the ladder right, and does every rung have a clean C++ form? (Scoped
  palettes and root changes don't have one yet. See
  [style_environment.md](style_environment.md).)
- How does a schema express a default that needs logic (e.g., geometry that
  isn't a single factor on a seed)?
- Where does a local schema (the middle rung) keep its resolution, and is it
  inspectable before it's registered?
- What exactly is a bake key, and how are constant variants named in it?
- How large is a baked build? It's the number of sheets times the slots
  actually resolved in each, so recording (rather than enumerating) should
  keep it small.
- Does a derived palette have to exist at run time in a baked build? Custom
  drawing code that samples palette slots directly needs it, which is why a
  sheet includes its palette.
- Process-wide slot indices are mutable statics, like block type slots. Can
  they be published with an atomic store, as the indices of block types are
  (see "Block types" in [substrate.md](substrate.md))?
