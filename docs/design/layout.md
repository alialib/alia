# Layout

This document describes Alia's layout model: the box model, the container
set, the sizing rules and the resolution process. The C protocol for layout
nodes is documented in `alia/abi/ui/layout/protocol.h`, and the C++ layout
options strategy is documented in `alia/ui/layout/options.hpp`. Terms are
defined in [glossary.md](glossary.md).

Status: Most of the model below is implemented, including rows, columns,
z-stacks, flows, block flows, grids, growth, child-centric alignment,
justification for flows, spacing with `FLUSH`/`SPACED`, and three-phase
resolution. The items under "Planned work" are not. Note that layout
emission is currently part of the refresh pass, and the roadmap plans to
separate it.

## Coordinates

All layout is done in 32-bit floats representing logical (device-independent)
pixels:

`physical_size = logical_size * magnification * dpi / 96`

Coordinates are only converted to physical pixels for rendering. Physical
pixel coordinates in incoming events must be converted to logical pixels
before they're delivered to components.

## The box model

Alia uses its own box model rather than the CSS one. It has four kinds of
space:

- **spacing** - An ambient value (`alia_spacing_push` / `alia_spacing_pop`)
  that represents half of the gutter between widgets. It's applied outside a
  node's bounds and isn't clickable (i.e., hit testing falls through it).
  Visible nodes apply it by default, and invisible layout containers (rows,
  columns, flows, etc.) don't. As a result, visible nodes end up uniformly
  separated by twice the spacing. Individual nodes can opt out with `FLUSH` or
  opt in with `SPACED`. Panels apply the spacing outside their borders and
  again between their inner border and their content, which makes inner and
  outer spacing uniform.
- **gap** - Additional space that a container inserts *between* its children
  (not before the first or after the last). It's additive with spacing, so the
  final distance between two children is the sum of their spacing plus the gap.
  Negative gaps are allowed, which can be used to reduce the ambient spacing
  between children.
- **margin** - Extra space outside a component's box (the box it draws in and
  hit-tests against). It's a layout option chosen by the caller (`margin(...)`
  in C++), since it's about where the component sits among its neighbors. It
  adds to the spacing.
- **padding** - Extra space inside a component's box, between its border and
  its content. It's part of the hit-testing area, and backgrounds and borders
  are drawn around it. It's chosen by the component itself, usually from its
  style (e.g., a button's `padding_x` and `padding_y`), since it's part of how
  the component looks.

Both are implemented with the same wrapper, an *inset* node
(`alia_layout_inset_begin`). The only difference is where the component reads
its box back (with `ALIA_REPORT_BOX` or a box reader). Insets outside that box
act as margin, and insets inside it act as padding. A panel, for example, is a
box reader around an inset that holds its padding.

### Padding as a container option (proposal)

Margin can go on anything, since it's just an inset wrapped around the call.
Padding is different: it only means something where the box is visible. On a
plain row or column, which neither draws nor hit-tests its box, space just
inside the box looks exactly like space just outside it, so padding would be a
second way to write a margin. So padding is offered only by **box
containers**: containers that draw or hit-test their box (e.g., panels, cards
and probably scroll regions).

In the C++ API, a box container takes a `padding(...)` option (in the same
style as `gap(...)`) that's **additive** to the padding that its style gives
it. This mirrors margin, which adds to the ambient spacing. The style keeps the
baseline, and the caller adjusts it relative to that, so an adjustment like
"a little roomier" keeps its meaning when the theme changes. Padding can be
negative, which eats into the style's padding. The content box is clamped at
zero size, but content may overlap the container's border if the caller asks
for that. A caller that wants an exact value is overriding the style, which is
a separate request.

The typed option packs enforce where padding is allowed, in the same way that
grids reject packs that carry flags: a box container accepts the padding slot,
and passing padding to a row or column fails to compile.

Box containers already make an inset for their style's padding, so they add
the caller's padding into it. This needs no change to the C ABI and no extra
layout nodes.

Code that reads a container's box back (with `report_box`) is usually
building its own drawn container. Rather than give plain containers padding
for that case, the library offers a minimal box container: it reports its box
and takes padding, but draws nothing. Panels and other box containers are
built on the same primitive, so reading a box back and drawing in it always
goes through something that knows about padding.

## Containers

Containers are simple and geometric. They don't negotiate complex constraints
like CSS `flex-shrink` ratios.

| Container   | Axes  | Behavior                                                    |
| ----------- | ----- | ----------------------------------------------------------- |
| row         | X     | sequential placement with a gap                             |
| column      | Y     | sequential placement with a gap                             |
| z-stack     | Z     | children stacked in depth (painter's algorithm)             |
| flow        | X + Y | inline line breaking, like text, with justification         |
| block flow  | X + Y | wrapping of atomic tiles, with justification                |
| grid        | 2D    | rows of cells with shared column widths                     |
| grid row    | 2D    | a row within a grid (similar to a CSS subgrid)              |
| scroll view | -     | a viewport onto larger content                              |

Proposed variations and additions:

- Grids could be either row-based (no explicit column count, containing grid
  rows) or flow-based (an explicit column count, containing cells). Each axis
  of a grid could independently be variable or uniform, orthogonally to the
  row/flow distinction.
- A **span** would merge several grid cells into one layout slot, with weights
  for distributing its requirements across the cells it covers.
- A vertical flow (rarely needed).
- A **portal** (frame-local teleport) would separate where a component's logic
  is invoked from where its content is placed in the layout tree. A portal
  handle would be created in one place, given content, and placed somewhere
  else.

Content that's positioned independently of the main layout tree (e.g., a
dropdown or a tooltip) uses a detached layout tree rather than a container.
See "Detached layout and popups" below.

## Sizing and alignment

- **Growth** is the primary mechanism for distributing extra space. Children
  with a growth factor greater than 0 share the remaining space along the main
  axis in proportion to their factors. (`GROW` sets the factor to 1.)
- **Springs** (e.g., `alia_layout_flow_spring_emit`) are explicit growing
  nodes that are used for justification, such as pushing items to the right.
- **Alignment is child-centric.** A node specifies its own alignment on each
  axis (start, center, end, fill or baseline), and there's no parent-side
  setting that supplies or overrides it. The only thing that the parent
  contributes is its main axis, which determines what the cross-axis flags
  (`ALIGN_START`, `CENTER_CROSS`, etc.) mean. Alignment flags come in two
  blocks (`alia/abi/ui/layout/flags.h`):
  - **caller alignment** - what the call site specifies
  - **default alignment** (`DEFAULT_*`) - what the component implementation
    specifies for its own node - This fills in any axis that the caller
    left unspecified. (`clamped`, for example, defaults to `CENTER`.)

  Resolution (`alia_resolve_alignment_flags`) gives priority to caller
  absolute flags, then caller cross-axis flags, then default absolute flags,
  and then default cross-axis flags. A node with no alignment at all fills
  its slot if it's a container and is aligned to the top left if it's a
  leaf.
- **Minimum sizes** can be imposed by wrappers (`min_size`, `min_axis_size`,
  `clamped`).
- **Boxes can be reported back** to component code, which needs them to act
  on a region before emitting its content (e.g., to draw a background, to
  clip, or to push a nested surface). Containers do this when given
  `REPORT_BOX` (`report_box` in C++). The box reader wrapper
  (`alia_layout_box_reader_begin`) does it for any content without changing
  its layout, and it always reports exactly one box, even in a flow (where
  other nodes that report their boxes may report one per line).
- **Justification** of leftover space (start, end, center, space between)
  applies to flow and block flow lines. Justification changes where children
  start, but not their sizes.
- Containers can tell children whether they're first or last in the container
  (or, for wrapping containers, in their line).

## Resolution

Layout nodes are emitted into a frame-local buffer and then resolved offline
in three phases:

1. Measure horizontal requirements (minimum size and growth).
2. Assign widths and measure the resulting vertical requirements. (This is
   what allows text to wrap.)
3. Assign 2D boxes.

Placements are then consumed by later passes, which walk the same structure.

Components whose content depends on their own layout results (e.g., a
responsive container that switches layouts based on the width it's assigned,
or a virtual list that only invokes the items that are visible) are handled by
layout assumptions. See below.

## Layout assumptions

Status: proposal.

Component code runs before layout is resolved, so a component can't know its
own layout results during refresh. Rather than interleaving component code
with layout resolution (as Flutter and Jetpack Compose do, by building
children during measurement), Alia lets components **assume, but verify**:

1. During refresh, a component makes an assumption about a layout result that
   its content depends on, usually based on the previous layout. It specifies
   its content accordingly.
2. It encodes that assumption in the layout tree as an **assumption node**,
   which is tied to a slot in the component's substrate data.
3. During resolution, the assumption node checks the assumption against the
   actual result. If it holds, nothing else happens. If it doesn't, the node
   records the value that it actually observed in its substrate slot and flags
   the layout results as invalid.
4. Invalid layout results cause another refresh, in which the component reads
   the observed value, makes a new assumption and specifies its content
   accordingly.

For example, a responsive container might assume that its assigned width is
less than 400 and emit its compact layout. If it ends up wider, its
assumption node records the actual width, and the next refresh emits the wide
layout. A virtual list assumes which part of its content is visible (see
[virtualization.md](virtualization.md)).

This is essentially speculative execution, with layout as the check. It fits
the existing pipeline: component code never runs in the middle of layout,
refresh stays an ordinary pass, and a failed assumption leads to another
refresh much like an incomplete refresh pass does. It also works anywhere in
the tree, since an assumption is checked wherever its node ends up. This
makes nested cases (a virtual list inside larger scrolling content, a
responsive panel inside a grid cell) no different from the simple ones.

### Details

- **Assumptions are intervals over specific layout quantities.** Examples
  are "my assigned width is in [0, 400)" and "the visible part of my content
  is within [y0, y1] in my content coordinates". Intervals are cheap to
  check, easy to display in tooling, and work naturally with hysteresis.
- **Failures report observed values.** A failed assumption doesn't just say
  that it was wrong. It records the actual value (e.g., the assigned width or
  the visible region), so the next refresh starts from real data rather than
  another guess, and each failure is effectively a measurement. This is
  why iteration generally converges quickly.
- **Assumptions are checked at the earliest phase that can check them.** An
  assumption about an assigned width can be checked right after widths are
  assigned (phase 2), so a failure skips phase 3. An assumption about
  visibility needs final boxes.
- **Only the components that assumed wrong are rerun.** A failure should mark
  the assuming component's block as dirty, so that the repeated refresh only
  reruns that component once dirty tracking and memoization exist. Otherwise,
  a resize that crosses one breakpoint would rerun the whole UI.
- **In the steady state, assumptions cost almost nothing.** An assumption
  based on the previous layout holds unless something changed, so the cost
  is a few comparisons during resolution.
- **Writing the observed value doesn't break the mutation-free rule.**
  Resolution isn't a component pass. It's Alia writing into a slot that it
  owns, much like writing placements.
- **Assumptions work with memoization through dirty tracking.** An assumption
  isn't one of a memoized component's declared inputs, since it isn't checked
  where the component is invoked. If the component's layout results change
  (e.g., its assigned width), layout has to be redone, but that can use the
  component's cached layout specification without reinvoking it. If the
  assumption still holds, that's all that happens. If it fails, the
  assumption node marks the component as dirty, and that's what causes it to
  be rerun. (See "Dirty tracking" in
  [passes_and_effects.md](passes_and_effects.md).) The observed value that
  the component reads on its next refresh is part of its own retained state.

### Convergence

Iteration can fail to converge. The classic case is the same cycle that CSS
container queries have: a panel that assumes it's narrow switches to a
compact layout, which makes it smaller, which changes what its parent gives
it. CSS avoids this by requiring a container's size in the queried axis to
not depend on its content. Alia can't enforce that statically, so it relies
on the following:

- **hysteresis** - A breakpoint flips at one value going up and at a slightly
  lower value going down (e.g., 400 and 380). This removes most oscillation
  at boundaries.
- **cycle detection** - If an assumption goes back to an interval that was
  already tried during the same refresh, iteration stops, and a
  deterministic rule decides which result wins (e.g., the last one).
- **an iteration cap with graceful degradation** - After a fixed number of
  iterations, the last results are used anyway (e.g., a stale breakpoint, or
  filler that's visible for a frame). Development builds report which
  assumption node failed to converge. A frame with slightly wrong content is
  much better than a hang.
- **guidance** - Assumptions should be about quantities that the
  component's own content doesn't determine. A list's viewport and a
  container's assigned width usually qualify.

## Detached layout and popups

Status: implemented.

A **detached layout tree** (`alia/abi/ui/layout/detached.h`) is a layout tree
that's separate from the main one. Its persistent state
(`alia_layout_detached`) lives in the substrate, and its content is bracketed
by `alia_layout_detached_begin` and `alia_layout_detached_end`:

- On refresh passes, the content's layout nodes are emitted into the detached
  tree instead of the main one.
- On later passes, the owner measures the tree's preferred size
  (`alia_layout_detached_measure`), decides how much space to give it, and
  assigns it that size (`alia_layout_detached_assign`). Assignment resolves the
  tree into its own region of the placement arena, once per placement
  generation. The content then consumes its placements from that region.
  (The preferred size differs from the minimum size in that shrinkable
  content, such as a scroll view, reports the size of its content.)

Detached trees can be nested. They are resolved after the main layout, so
their placement can depend on boxes from the main layout (e.g., the box of the
widget that opened them).

Popups build on this. `alia_popup_place` (`alia/abi/ui/layout/popup.h`)
places a box of a preferred size next to an anchor box, within some bounds.
It tries four placements (below or above the anchor, aligned to its start or
its end) and picks the one that covers the most of the preferred size,
subject to a minimum size. The C++ `popup` helper
(`alia/ui/library/popup.hpp`) combines a detached tree, `alia_popup_place`,
an overlay (so that the popup escapes enclosing clips and scroll containers)
and a raised Z layer. A dropdown is a `popup` that's anchored to the box of
its trigger (captured with `report_box`) and emitted while the dropdown is
open. See the popup demo in the widgets sandbox.

The plan for letting the platform position overlays (e.g., through CSS anchor
positioning on the DOM) would move most of the placement work out of `popup`.
See the open questions in [display_lists.md](display_lists.md).

## Skipping and placement structure (to design)

Placements are currently a stream that's read in order. Each call to
`alia_layout_consume_box` simply takes the next box from the placement arena.
So any code that skips part of the component tree has to know exactly how much
placement data the skipped code would have consumed, and skip it explicitly.

Several planned features need to skip component code:

- **routing** - A routing node that isn't on an event's route skips its
  content (see "Routing" in [ids_and_routing.md](ids_and_routing.md)).
- **memoized components** - Skipping one during refresh means splicing its
  cached layout back in, and skipping one in later passes means jumping over
  its placements (see "Memoized components" in
  [passes_and_effects.md](passes_and_effects.md)).
- **direct invocation** - Invoking a subcomponent directly means starting at
  its placements without its ancestors having consumed theirs, so the cursor
  must be positioned, not just advanced.
- **culling and virtualization** - Skipping offscreen content during output,
  or only invoking visible items (see [virtualization.md](virtualization.md)).

The general rule is that anything that can skip component code must be able
to skip its layout data at the same granularity. That suggests treating these
as one concept (a "skippable scope") rather than having each feature encode
its own skipping. Routing nodes are the natural candidates.

Ideas to consider:

- **Scope headers in the placement stream** - A skippable scope writes a small
  header that records the size of its placement data, filled in during
  resolution once its children's sizes are known. Skipping means reading the
  header and jumping past the data. This keeps the stream self-describing,
  stores nothing in the substrate, and costs nothing for components that never
  skip.
- **Absolute offsets for direct invocation** - Jumping forward isn't enough
  when there's nothing earlier to jump from. The routing table entry for a
  node could record where that node's placements start in the current layout,
  so that the routing table also serves as an index into the placements.
  Detached layout trees are a precedent for this, since their content
  already consumes placements from a region of its own (see "Detached layout
  and popups" above).

More structure would also improve robustness. Currently, if the structure at
consumption time doesn't match the structure at emission time (e.g., if an
effect changes a collapsible's state between a refresh and the next input pass
without an intervening refresh), every later read is silently wrong. The
refresh before each input pass (see `alia_ui_set_state_tracking` in
[passes_and_effects.md](passes_and_effects.md)) mostly prevents this, but scope
headers would make mismatches detectable. Development builds could check that
each scope consumed exactly what it emitted, much like the planned identity
validation for the substrate.

This is intertwined with separating layout emission from refresh, which also
changes who emits layout and who consumes placements, so it should be worked
out as part of that.

## Scrolling and virtualization

See [virtualization.md](virtualization.md).

## Animating layout changes

Animating layout changes (e.g., animated repositioning, expanding cards) is
not a feature of the layout engine. Layout is frame-local and resolves to the
final layout every time, and the engine doesn't keep previous boxes or know
about time. (An earlier version of this document proposed that the engine
compare old and new boxes during box assignment. That would require
per-node storage of previous boxes and would couple layout to time.)

There are two kinds of layout animation, and both belong to the animation
system and the components that use it:

- **visual-only movement** - Layout places the component (and its
  neighbors) at the final position right away, and only the drawing is
  interpolated. The component keeps its previous box (as retained state or
  in an animation side table), compares it with its assigned box in the
  output pass, and draws with an offset or scale. This is the usual model for
  animations (see "Animation" in [roadmap.md](roadmap.md)), and it maps
  naturally onto CSS transforms on the DOM.
- **layout-affecting movement** - The animated quantity is an input to layout
  (e.g., a height limit or a growth factor that changes over time), so
  neighbors move along with it. This is refresh-level animation: the
  component marks itself to be reinvoked on every frame while it's animating
  (see "When a memoized component reruns" in
  [passes_and_effects.md](passes_and_effects.md)), and the layout engine just
  sees ordinary layout each frame.

The open problems (coordinate frames, moves between containers and exit
animations) are listed under "Animation" in [roadmap.md](roadmap.md).

## Planned work

- Separate gap values for the two axes of grids and flows (`x_gap`, `y_gap`).
- Separate X and Y spacing values. (The current spacing is a single value.)
- Experiment with "equitable" growth, where growth is distributed so that
  children end up with similar sizes rather than similar increments.
- Handle children that reach a maximum size during growth by removing them
  from the growing set and redistributing the remaining space.
- Consider per-side flushness for spacing.
- Consider optional support for shrinking (sizes below the minimum), behind a
  compile-time option.
- Review the layout flag values.
- Streamline the dispatch of layout nodes.
- Review the capabilities of the legacy layout system for anything that's
  missing, and flesh out the layout benchmarks.
- Implement layout assumptions (see "Layout assumptions" above), starting
  with assumptions about assigned widths (for responsive containers) and
  visible regions (for virtualization).
- Scale `inset` values, which currently aren't scaled.

## Wrapper frequency (to investigate)

Layout nodes are designed to capture the common case: flags (including
`GROW`, alignment and spacing), content metrics, and a container's gap.
Less common properties are expressed as wrapper nodes, each with its own
begin/end pair: insets, custom growth factors, alignment overrides, minimum
sizes and clamping. The intent is that these are
exceptional, so their cost (an extra node and dispatch each, and extra
begin/end calls for C callers and language bindings) is rarely paid, while
ordinary nodes stay small and simple.

The alternative would be to fold these properties into every node (e.g., a
layout spec with presence bits and optional trailing fields, passed to every
begin and emit call). That would make each container a single begin/end pair
again, but it would make nodes bigger and more complex. Some wrappers would
stay regardless, since they're genuinely structural (e.g., insets inside a
flow, which wrap with their content and can produce multiple boxes).

Before changing anything, it's worth measuring:

- how often wrappers actually occur in realistic UIs (e.g., the widget
  gallery), and which ones
- what folding the common ones into nodes would cost in node size, emission
  complexity and resolution time

This also affects how easily RAII forms can be offered in C++. See "Layout
options and scope objects" in [cpp_api.md](cpp_api.md).

## Open questions

- Should the alignment model be revisited (e.g., is baseline alignment
  general enough, and should there be aliases like top, bottom, left and
  right)?
- Should aspect ratio preservation be a node property?
