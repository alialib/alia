# Style Programs

Status: superseded by [style_model.md](style_model.md), and never built. That
model keeps the idea of resolving every outcome of a field's state rules ahead
of drawing. It replaces definition handles, inputs, stages and overrides for
each slot with named nodes and scopes. This is kept for its details on
encoding and storage until the new model is built.

Today, a style owns its color program steps, so customizing a style (e.g., "a
danger button") means emitting new steps. A button recipe emits up to 152
steps, and the C++ DSL copies a 780-byte buffer through every `|`. States are
the other problem: responsive programs have fixed hovered, active and
disabled continuations, focus isn't one of them, and component states
(checked, selected, error) need custom logic or combinatorial sub-styles. The
proposal separates composing a style (cheap) from building programs (built
once and shared), and it makes every state a bit in a mask.

## Decisions

### Definitions and handles

- **Programs live inside field definitions, in a pool in the UI system.** A
  field definition describes one style field for every state it depends on.
  The pool holds only this one kind of thing. Programs are opaque byte spans
  inside their definition, so there are no program handles (and identical
  programs in different definitions aren't shared).
- **A field handle is 32 bits: an index plus a generation.** A stale handle
  never equals a live one, and debug builds assert on stale lookups. Plain
  indices would silently alias.
- **Holders reference-count definitions, and frees are deferred to the end of
  the pass**, so scratch copies of styles stay valid for the whole pass.
- **Deduplication by content is optional.** Without it, identical definitions
  can have different handles, which only costs an extra resolution. Hashes
  are only for lookup, never identity.
- **A definition is one header-less block.** Each rule is two 32-bit words:
  the state mask (29 bits), the stage (2) and a last-rule bit (1), then a
  program span (16+16) or a scalar value (32). The slot's schema knows each
  field's type.

### Styles and inputs

- **A style is a small struct of handles, inputs and scalars, with no steps.**
  A button style is about 100 bytes. Its resolved twin has the same fields in
  the same order.
- **`alia_style_channel_ref` becomes `alia_style_color` and
  `alia_style_scalar`.** Colors are a palette slot or an OkLCh immediate
  (about 20 bytes, since programs work in OkLCh and wide-gamut immediates
  should survive). Scalars are an immediate, or a factor on a var, a seed, a
  palette channel or a rules definition.
- **Inputs are fields of the style, read by an `INPUT i` op.** They aren't
  global registers, because a global "accent" would leak into every slot in
  the scope (a danger checkbox inside a danger button scope). Scope-wide
  changes go through palettes and vars, per-slot changes go through style
  fields, and definitions are shared structure.
- **Variants mostly differ in inputs**, so they share definitions. A hue
  slider driving `accent` creates no definitions.

### States

- **A widget's states are a mask of at most 29 bits.** The low bits are
  universal (hovered, pressed, focused, focus visible, dragged and disabled).
  The high bits are registered by the slot, with names (e.g., checked,
  selected, error or a third-party drop target).
- **There are two focus bits**, mirroring CSS `:focus` and `:focus-visible`.
  A focus ring becomes a rule on a border field.
- **A field definition is up to four stages of rules.** A rule is
  `(required mask) -> value` and matches when all the required bits are set.
  Within a stage, the first match wins. Stage 1 starts fresh and ends with a
  default. Later stages are continuations on the previous output, and they
  pass it through when nothing matches. This covers Material's component
  states (stage 1) and state layers (stage 2) with one mechanism. Today's
  responsive programs are the two-stage special case.
- **Data-driven values aren't states.** They go through inputs and overrides,
  or through a resolved style passed directly.

### Resolution and storage

- **A miss resolves every combination of stage outcomes**, so a state change
  is always a pick and never a miss. That's at most a few dozen values per
  field.
- **Resolved values go in an append-only arena for each environment**, which
  is reset when the environment serial number changes. A resolved style stays
  a fixed struct, with a pointer for each field that has rules and plain
  values for the rest. Override records allocate exactly what they need.
- **Drawing picks.** It follows the pointer, tests a few masks and indexes.
  It never touches the definitions. Transitions animate between picks.
- **Customizations are deltas pushed through the existing override
  mechanism**: a struct copy plus a few field writes, with nothing emitted.
  The caller supplies the value ID: a constant for a constant delta, the
  signal's value ID in C++, or a stored copy compared by value (in a helper,
  not in every record).
- **The override push only borrows the raw style.** It must stay valid until
  the pop, be supplied on refresh passes (NULL is allowed elsewhere) and match
  its ID. Where it lives is the caller's choice. The C++ wrappers rebuild it in
  scratch each refresh.
- **Geometry fields are `alia_style_scalar`s that refer to seeds and vars**,
  resolved to logical pixels on a miss. Changing a seed then re-resolves
  instead of regenerating the defaults. A var change can now change layout,
  which is acceptable.
- **Branching beyond states**, from lightest to heaviest: a branchless select
  op, more capable (CISC) ops, then a native op (a registered pure function
  that may only read what the serial number and the style ID cover). The
  per-slot resolver and passing a resolved style directly remain.

## Contracts

- **Raw styles are read only on refresh passes.** The environment only changes
  through refresh passes, scopes first appear on them, inactive blocks are
  only reactivated by them, and a miss resolves all states. To enforce it,
  `alia_style_active` and resolved lookups that miss assert outside refresh
  passes, and `alia_style_override_push` takes NULL there. (This tightens
  [resolved_styles.md](resolved_styles.md), where resolution can happen on any
  pass.)
- **State-dependent layout is detected but not yet acted on.** The slot schema
  marks which fields layout reads, and resolution computes a
  `layout_state_mask` (almost always zero). A widget with a nonzero mask
  registers it with its element ID on refresh, and interaction changes check
  that registry (usually empty). Until relayout plumbing exists, a nonzero
  mask asserts in debug builds.
- A native op must be pure with respect to the environment serial number and
  the style ID.

## Rejected

- **Regenerating variants on every pass**, which is what happens now, is
  expensive in the C++ DSL.
- **Caching steps per call site** costs about 1.3 KB of substrate per site.
- **Deduplicating applied recipes** adds a ref-counted table specific to
  recipes and still doesn't separate composition from program building.
- **Plain pool indices** make correctness depend on every holder.
- **A definition header** would be fixed overhead on mostly tiny definitions.
- **Global input registers** would leak across slots.
- **Packing `alia_style_color` into 8 bytes** with an sRGBA immediate would
  lose wide gamut. It's worth reconsidering only if size matters.

## Migration

Each phase leaves the tree working.

1. Make the C++ DSL build expressions in place. This is independent of the
   rest.
2. Add the definition pool and field handles, with today's states as fixed
   definitions and programs as opaque spans. Most of the risk is here.
3. Add `alia_style_color` and `alia_style_scalar`, with geometry that refers
   to seeds and vars.
4. Add inputs and the `INPUT` op, and turn recipes into deltas.
5. Add state masks, slot bits, rules, stages and the resolved arena. Port the
   checkbox first. Add the layout state mask and its assertion.
6. Audit the readers of `alia_X_style_active` outside refresh passes, then add
   the pass policy assertions.

Deduplication can come any time after phase 2. Okhsl ops and a CISC
instruction set are independent of all of this.

## Open questions

- Is there a C++ pattern for adding a constant definition once per UI system?
- How many inputs does a style have, and how do named fields map to `INPUT`
  indices?
- How exactly do defaults, caches and records hold references, and when do
  frees happen?
- Does anything beyond interaction, focus and disabled (e.g., time-driven
  states) belong among the universal bits?
- What's the relayout plumbing for interaction-dependent layout? It belongs
  with the pipeline's other backward dependencies.
- Should the C++ wrappers keep raw styles in their records instead of
  scratch? Measure once profiling works.
- Possible optimizations: hold two-stage fields inline in the resolved struct,
  and share one resolution when two slots in a scope use the same definition.
- **Prebaking changes two things here** (see "Baking" in
  [style_model.md](style_model.md)). The override push shouldn't require the
  raw style on every refresh pass, only on a miss, so the C++ wrappers shouldn't
  rebuild it in scratch. And raw styles would only be read by the resolver,
  which is stricter than "only on refresh passes".
- Should the style struct, its resolved twin and the slot's schema be
  generated from one declaration (see "Components" in
  [style_model.md](style_model.md))? The schema here already knows each
  field's type and which fields layout reads.
