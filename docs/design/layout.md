# Layout

Status: partially implemented (most of the model). Rows, columns, z-stacks,
flows, block flows, grids, growth, child-centric alignment, justification for
flows, spacing with `FLUSH`/`SPACED`, three-phase resolution and detached
layout trees exist.
Layout emission is part of the refresh pass, and the roadmap plans to separate
it. The items under "Proposals" and "Planned work" don't exist.

This covers the box model, containers, sizing rules and resolution. The C
protocol for layout nodes is in `alia/abi/ui/layout/protocol.h`, and the C++
layout options are in `alia/ui/layout/options.hpp`. Terms are in
[glossary.md](glossary.md).

## Decisions

### Coordinates

- **Sizes are specified in logical (device-independent) pixels and resolved
  in physical pixels**, as 32-bit floats.
  `physical_size = logical_size * magnification * dpi / 96`. Nodes convert
  their sizes when they're emitted (`alia_px`, using the scale in the geometry
  context), so resolution, placements and everything that reads them
  (drawing, elements and scroll state) are in physical pixels. Whether that's
  the right place to convert is open (see "Open questions").

### The box model

Alia has its own box model, not CSS's, with four kinds of space:

- **Spacing** is an ambient value (`alia_spacing_push`/`alia_spacing_pop`),
  half the gutter between widgets. It's applied outside a node's bounds, and
  hit testing falls through it. Visible nodes apply it by default and
  invisible containers (rows, columns, flows, etc.) don't, so visible nodes
  end up separated by twice the spacing. Nodes opt out with `FLUSH` or in with
  `SPACED`. Panels apply it outside their borders and again inside, so inner
  and outer spacing match.
- **Gap** is space a container inserts between its children (not at the
  ends). It adds to spacing, so the distance between two children is the sum
  of their spacing plus the gap. Negative gaps can reduce the ambient spacing.
- **Margin** is space outside a component's box (where it draws and hit-tests).
  It's a layout option chosen by the caller (`margin(...)` in C++), since it's
  about where the component sits among its neighbors. It adds to spacing.
- **Padding** is space inside the box, between the border and the content.
  It's hit-testable, and backgrounds and borders surround it. The component
  chooses it, usually from its style (e.g., a button's `padding_x` and
  `padding_y`), since it's part of how the component looks.
- **Margin and padding are separate wrappers** (`alia_layout_margin_begin` and
  `alia_layout_inset_begin`), since they differ in a flow. Padding belongs to
  a box, so an inset is always one box. A margin is only space around whatever
  its child is (see "Insets, padding and flows").

### Containers

- **Containers are simple and geometric.** They don't negotiate constraints
  like CSS `flex-shrink` ratios.

  | Container   | Axes  | Behavior |
  | ----------- | ----- | -------- |
  | row         | X     | sequential placement with a gap |
  | column      | Y     | sequential placement with a gap |
  | z-stack     | Z     | children stacked in depth (painter's algorithm) |
  | flow        | X + Y | inline line breaking, like text, with justification |
  | block flow  | X + Y | wrapping of atomic tiles, with justification |
  | grid        | 2D    | rows of cells with shared column widths |
  | grid row    | 2D    | a row within a grid (similar to a CSS subgrid) |
  | scroll view | -     | a viewport onto larger content |

- **Content positioned independently of the main tree** (e.g., a dropdown or
  a tooltip) uses a detached layout tree, not a container (see "Detached
  layout and popups").
- **Rows and columns are under the substrate contract**, as is any layout
  container that marks itself as a component. A component's markers follow
  the fields' rules (see "Presenting the substrate" in
  [inspection.md](inspection.md)), so each call has to happen at the same
  place in its block on every pass,
  and plain C or C++ control flow that changes between passes can't choose
  between them (e.g., `if (wide) row else column` needs `ALIA_IF`).
  Development builds check this, and release builds don't, like every other
  substrate rule.

### Insets, padding and flows

- **An inset is always a single box**, inside of a flow or not. It applies its
  own alignment flags and `GROW`, and the box that it reports is the one that
  it ends up in. An inset without flags fills its space and passes on its
  child's growth and baseline.
- **A margin isn't a box, and it never changes how its child behaves.** It has
  no flags and no box to report. In a flow, a child that breaks across lines
  (e.g., text) still does, with all four sides of the margin on each line that
  it's on. A child that doesn't break has the margin around it.
- **A flow with padding is the inline version.** Inside another flow, a flow
  adds its content to the outer flow's lines, so it can start in the middle of
  one line and end in the middle of another. All four sides of its padding
  apply on every line that it's on, so each line's box is complete (as with
  `box-decoration-break: clone` in CSS). Anywhere else, it has its padding
  around all of its lines, like an ordinary block.
- **A flow reports a list of boxes** (`alia_layout_consume_box_array`), one for
  each line that it has content on when it's nested and exactly one otherwise.
  In C++, that's `report_boxes`, and `report_box` on a flow fails to compile.
  Whoever wants a single box around a flow puts it in an inset, which also
  keeps it in one piece.
- **In a flow, only text and nested flows break across lines.** Everything else
  is placed as a unit. Margins and growth overrides take on their child's
  behavior. Wrapping text in an inset (or giving it a size) keeps it in one
  piece, at its minimum width, since that asks for a box.
- **Options cost nothing unless they're used.** A nested flow adds a pair of
  markers to the outer flow's content if it has padding or reports its boxes,
  and another pair if it has a line gap or a minimum line height.
- **Only insets, flows and the components that draw a box take padding.** In
  C++, the typed option packs enforce it, so padding on a row or column fails
  to compile. Margin can go on anything, since it's a wrapper around the call.
- **The padding option of a component that draws a box adds to its own**,
  mirroring how margin adds to spacing. The component's style keeps the
  baseline, so an adjustment like "a little roomier" keeps its meaning across
  themes. Negative padding eats into the style's, and content may overlap the
  border if the caller asks, but the box never gets a negative size. Wanting
  an exact value is overriding the style, which is a separate request.
- **To draw a box around content, put an inset that reports its box around the
  container that lays the content out.** An inset only takes one child, and
  keeping the two separate lets the content be a row, a column or anything
  else.

Rejected:

- **An inset that becomes part of the lines in a flow.** The same call then
  means different things depending on where it is, components that expect one
  box get several, and the top and bottom of it are lost.
- **Using an inset for margins.** Text with a margin would stop wrapping.
- **One box around all of a nested flow's lines.** It covers parts of the lines
  that belong to the content around the flow, so drawing it is rarely right.
- **A dedicated inline inset.** It would need the same markers as a nested flow
  with padding, so it wouldn't be any cheaper.
- **A column with padding built in.** It saves a node, but every other container
  would want the same.

### Sizing and alignment

- **Growth is the primary way to distribute extra space.** Children with a
  growth factor above 0 share the remaining main-axis space in proportion
  (`GROW` sets it to 1). Springs (e.g., `alia_layout_flow_spring_emit`) are
  explicit growing nodes for justification (e.g., pushing items right).
- **Alignment is child-centric.** A node specifies its own alignment on each
  axis (start, center, end, fill or baseline), and the parent can't supply or
  override it. The parent only contributes its main axis, which gives the
  cross-axis flags (`ALIGN_START`, `CENTER_CROSS`, etc.) their meaning.
- **Alignment flags come in two blocks** (`alia/abi/ui/layout/flags.h`): caller
  alignment (from the call site) and default alignment (`DEFAULT_*`, from the
  component for its own node, filling axes the caller left unspecified, e.g.,
  `clamped` defaults to `CENTER`). `alia_resolve_alignment_flags` prefers
  caller absolute flags, then caller cross-axis flags, then default absolute,
  then default cross-axis. With no alignment at all, a container fills its
  slot and a leaf goes to the top left.
- **Text and inline controls default to baseline alignment** (they set
  `DEFAULT_BASELINE_Y`), so a row of them lines up on the baselines of their
  text, as earlier generations of Alia did.
- **Controls without text report where a line of text would sit beside them**
  (checkboxes, radio buttons, toggle switches, node expanders and horizontal
  sliders, through `alia_layout_control_leaf_emit`). Their baseline is half of
  the active font's cap height below their middle, so the middle of the
  control lines up with the middle of the text's capital letters. A labeled
  control therefore lines up with the first line of its label. Vertical
  sliders have no baseline.
  - Rejected: centering the control and the label in their row. It looks the
    same for a single line, but the control ends up beside the middle of a
    longer label.
  - Rejected: a fixed baseline for each control, as earlier generations of
    Alia had. It's only right for one size of font.
- **A node reports where its baseline is separately from whether it's aligned
  by it** (its baseline role: none, available or aligned). Its own alignment
  flags decide the second part.
  - A container (e.g., a row, a z-stack or a line of a flow) only lines up the
    children that are aligned. The baselines of the others don't affect
    anything's position or the container's height.
  - A container's own baseline is that of its aligned children. If it has none,
    it's that of the first child that has one. So a button whose label is
    centered still lines up with its neighbors. (A column always uses its
    first child's.)
  - Leaves only have a baseline if their content does. Spacing doesn't give
    them one.
  - Margins, and insets without vertical alignment flags, pass on their
    child's baseline and its role.
  - Rejected: a single ascent and descent that are zero for children that
    aren't aligned. It hides the baseline of any content that's centered, so
    components that wrap it can't line up with their neighbors. Reporting them
    regardless of alignment is no better, since a large child at the top of a
    row then pushes the aligned ones down.
- **A z-stack's layers share a baseline, as a row's children do.** A z-stack
  is at least as tall as its layers' largest ascent plus their largest
  descent, so that the layers that sit on the baseline fit together.
- **A scroll region reports no baseline**, since its content scrolls, but
  its content gets one of its own, as a row's children do.
- **A leaf's ascent and descent are measured from the edges of its spaced
  box**, so the spacing is added to both. They only add up to the leaf's
  height if the content's ascent and descent add up to its size. Placement
  measures from the same edges, so measuring without the spacing would put
  the label of a button a spacing's width below its neighbors in a row.
- **Baseline-aligned children are centered as a group when their row (or
  z-stack) is taller than they are** (unless it has a
  `BASELINE_GROUP_ALIGN_*` flag). That suits rows that are meant to be
  taller than their content (e.g., a toolbar of fixed height). A row at the
  top level of an app would get the whole window and put its text in the
  middle, which the shell's root column prevents (see "Resolution"), so it
  doesn't call for a different default.
- **A baseline-aligned container reports where its group's baseline lands in
  its minimum height** as its ascent (and the rest of that height as its
  descent), since that's the height it gets. So a row, a grid row or a z-stack
  that's taller than its group (because of a child that isn't
  baseline-aligned) still lines up with its neighbors, and so does a flow or a
  block flow whose first line is.
- **Minimum sizes can be imposed by wrappers** (`min_size`, `min_axis_size`,
  `clamped`).
- **Boxes can be reported back** to component code that must act on a region
  before emitting its content (e.g., drawing a background, clipping, pushing a
  nested surface). Containers do it given `REPORT_BOX` (`report_box` in C++).
  They report exactly one box, except for flows (see "Insets, padding and
  flows"). An inset with zero offsets does it for any content without changing
  its layout.
- **Justification** (start, end, center, space between) applies to flow and
  block flow lines. It moves where children start, not their sizes.
- **A flow's last line only counts if something is on it.** A trailing line
  break doesn't add a line, and neither does a trailing space that wraps, so
  text that ends with a newline is as tall as text that doesn't. Blank lines
  before the end do count.
- Containers can tell children whether they're first or last in the container
  (or in their line, for wrapping containers).

### Resolution

- **Layout nodes are emitted into a frame-local buffer and resolved offline**
  in three phases: measure horizontal requirements (minimum size and growth),
  assign widths and measure the resulting vertical requirements (which lets
  text wrap), and assign 2D boxes. Later passes consume the placements by
  walking the same structure.
- **Content that depends on its own layout results** (e.g., responsive
  containers, virtual lists) would be handled by layout assumptions, which are
  a proposal (see "Layout assumptions").
- **A layout tree has a single root node, which gets all of the available
  space.** That's true of the main tree and of detached trees. The core adds
  no container of its own, so content decides what happens at the top level.
  Several top-level nodes are a mistake (only the first would be placed), and
  Debug builds assert on it. By default, the shell wraps an app's content in
  a column (see [platform.md](platform.md)), so its top-level nodes stack and
  each one gets its natural height unless it grows.

### Detached layout and popups

Implemented.

- **A detached layout tree** (`alia/abi/ui/layout/detached.h`) is separate
  from the main one. Its persistent state (`alia_layout_detached`) lives in
  the substrate, and its content is bracketed by `alia_layout_detached_begin`
  and `alia_layout_detached_end`. On refresh, the content emits into the
  detached tree. On later passes, the owner measures its preferred size
  (`alia_layout_detached_measure`), decides how much space to give it and
  assigns it (`alia_layout_detached_assign`), which resolves the tree into its
  own region of the placement arena once per placement generation. The
  preferred size differs from the minimum in that shrinkable content (e.g., a
  scroll view) reports its content's size.
- **Detached trees nest, and they're resolved after the main layout**, so
  their placement can depend on main layout boxes (e.g., the box of the
  widget that opened them).
- **`alia_popup_place`** (`alia/abi/ui/layout/popup.h`) places a box of a
  preferred size next to an anchor within bounds. It tries four placements
  (below or above, aligned to the anchor's start or end) and picks the one
  covering the most of the preferred size, subject to a minimum size.
- **The C++ `popup` helper** (`alia/ui/library/popup.hpp`) combines a detached
  tree, `alia_popup_place`, an overlay (escaping enclosing clips and scroll
  containers) and a raised Z layer. A dropdown is a `popup` anchored to its
  trigger's box (from `report_box`) and emitted while open. See the popup demo
  in the widgets sandbox.
- Letting the platform position overlays (e.g., CSS anchor positioning on the
  DOM) would move most placement work out of `popup` (see the open questions
  in [display_lists.md](display_lists.md)).

### Animating layout changes

- **Layout animation isn't a feature of the layout engine.** Layout is
  frame-local and always resolves to the final layout. The engine keeps no
  previous boxes and doesn't know about time. Both kinds of layout animation
  belong to the animation system and its users.
- **Visual-only movement:** layout places everything at the final position at
  once, and only the drawing is interpolated. The component keeps its previous
  box (persistent state or an animation side table), compares it with its
  assigned box in the output pass and draws with an offset or scale. This is
  the usual model (see [animation.md](animation.md)), and it maps onto CSS
  transforms on the DOM.
- **Layout-affecting movement:** the animated quantity is a layout input
  (e.g., a height limit or growth factor), so neighbors move with it. This is
  refresh-level animation: the component would mark itself to be reinvoked
  every frame while animating (see the proposed "Dirty tracking" in
  [passes_and_effects.md](passes_and_effects.md)), and the engine just sees
  ordinary layout.
- Open problems (coordinate frames, moves between containers, exit
  animations) are in [animation.md](animation.md).

## Rejected

- **Interleaving component code with layout resolution** (as Flutter and
  Jetpack Compose do, building children during measurement). Layout
  assumptions keep component code out of resolution.
- **Comparing old and new boxes in the layout engine during box assignment**
  (to animate layout changes). It would need per-node storage of previous
  boxes and would couple layout to time.
- **Padding on plain rows and columns.** They neither draw nor hit-test their
  box, so space just inside it looks exactly like space just outside, and
  padding would be a second way to write a margin.
- **Shrinking behind a compile-time option.** Layout nodes are written by
  third parties against the node protocol, so an option that changes what the
  protocol means would split widgets into those written for one setting and
  those written for the other. (See "Natural sizes" for the alternative.)

## Proposals

### Natural sizes

Direction agreed. To design.

- **A node's requirements on an axis are a minimum and a growth factor**, so
  a node can't say "I'd like 300, but I can make do with 50". That rules out
  truncated labels (with an ellipsis), tabs and breadcrumbs that squeeze,
  file lists, and table columns that share space according to their content.
- **Requirements would carry a natural size along with the minimum.**
  Containers give children their natural sizes when there's room and shrink
  them toward their minimums when there isn't. The cost is a float per node
  per axis.
- **The concept is already present as a mode.** Detached trees measure a
  preferred size by setting `measure_preferred_size` in the measurement
  context and measuring again. A natural size in the requirements would
  replace that mode and its second measurement.
- **This should be settled before the node protocol has outside users**,
  since every node's vtable implements it (`alia/abi/ui/layout/protocol.h`).
  Maximum sizes and aspect ratios (see "Open questions") should be considered
  at the same time, since they change the same structures.

### Container additions

- Grids could be row-based (no explicit column count, containing grid rows) or
  flow-based (an explicit column count, containing cells). Each axis could
  independently be variable or uniform, orthogonally to that distinction.
- A **span** would merge grid cells into one slot, with weights for
  distributing its requirements across the cells it covers.
- A vertical flow (rarely needed).
- A **portal** (frame-local teleport) would separate where a component's logic
  is invoked from where its content is placed. A portal handle would be
  created in one place, given content, and placed somewhere else.

### Layout assumptions

Component code runs before layout is resolved, so it can't know its own
layout results during refresh. Components **assume, but verify**:

1. During refresh, a component assumes something about a layout result its
   content depends on (usually from the previous layout) and specifies its
   content accordingly.
2. It encodes the assumption in the layout tree as an **assumption node**,
   tied to a slot in its substrate data.
3. During resolution, the node checks the assumption. If it fails, the node
   records the value actually observed in its slot and flags the layout
   results as invalid.
4. Invalid results cause another refresh, where the component reads the
   observed value and assumes again.

For example, a responsive container might assume its width is under 400 and
emit its compact layout. If it's wider, the node records the width, and the
next refresh emits the wide layout. A virtual list assumes which part of its
content is visible (see [virtualization.md](virtualization.md)).

- **It's speculative execution with layout as the check.** Component code never
  runs mid-layout, refresh stays an ordinary pass, and a failure leads to
  another refresh much like an incomplete refresh pass. It works anywhere in the
  tree, since an assumption is checked wherever its node ends up, so nested
  cases (a virtual list in scrolling content, a responsive panel in a grid cell)
  are no different from simple ones.
- **Assumptions are intervals over specific layout quantities** (e.g., "my
  width is in [0, 400)", "my visible region is within [y0, y1] in content
  coordinates"). Intervals are cheap to check, easy to show in tooling and
  work with hysteresis.
- **Failures report observed values**, so the next refresh starts from real
  data and each failure is effectively a measurement. That's why iteration
  generally converges quickly.
- **Assumptions are checked at the earliest phase that can check them.** A
  width assumption is checked after widths are assigned (phase 2), so a
  failure skips phase 3. Visibility needs final boxes.
- **Only the components that assumed wrong should rerun.** A failure should
  mark the component's block dirty, so the repeated refresh only reruns it
  once dirty tracking and memoization exist. Otherwise, a resize crossing one
  breakpoint would rerun the whole UI.
- **In the steady state, assumptions cost a few comparisons**, since an
  assumption based on the previous layout holds unless something changed.
- **Writing the observed value doesn't break the mutation-free rule.**
  Resolution isn't a component pass, and Alia is writing into a slot it owns,
  like writing placements.
- **Assumptions work with memoization through dirty tracking.** An assumption
  isn't a declared input of a memoized component, since it isn't checked at the
  call site. If the component's layout results change, layout has to be redone,
  but that can use its cached specification without reinvoking it. If the
  assumption then fails, the node marks the component dirty, which reruns it
  (see "Dirty tracking" in [passes_and_effects.md](passes_and_effects.md)). The
  observed value is part of the component's own persistent state.

Iteration can fail to converge. The classic case is the container query
cycle: a panel that assumes it's narrow switches to a compact layout, which
shrinks it, which changes what its parent gives it. CSS forbids a container's
queried size from depending on its content, and Alia can't enforce that
statically, so it relies on:

- **hysteresis** - A breakpoint flips at one value going up and a slightly
  lower one going down (e.g., 400 and 380), removing most oscillation.
- **cycle detection** - If an assumption returns to an interval already tried
  in the same refresh, iteration stops, and a deterministic rule picks the
  result (e.g., the last one).
- **an iteration cap with graceful degradation** - After a fixed number of
  iterations, the last results are used anyway (e.g., a stale breakpoint or
  filler visible for a frame), and development builds report which node
  didn't converge. A slightly wrong frame beats a hang.
- **guidance** - Assumptions should be about quantities that the component's
  own content doesn't determine. A list's viewport and a container's assigned
  width usually qualify.

### Skipping and placement structure

To design. Placements are a stream read in order (`alia_layout_consume_box`
takes the next box), so code that skips part of the component tree must know
exactly how much placement data it skipped. Several planned features skip
component code:

- routing nodes off an event's route (see "Routing" in
  [ids_and_routing.md](ids_and_routing.md))
- memoized components, which splice cached layout back in during refresh and
  jump over their placements in later passes (see "Memoized components" in
  [passes_and_effects.md](passes_and_effects.md))
- direct invocation, which starts at a subcomponent's placements without its
  ancestors having consumed theirs, so the cursor must be positioned, not just
  advanced
- culling and virtualization, which skip offscreen content during output or
  only invoke visible items (see [virtualization.md](virtualization.md))

The general rule is that **anything that can skip component code must be able
to skip its layout data at the same granularity.** That suggests one concept
(a "skippable scope") rather than per-feature skipping, and routing nodes are
the natural candidates.

**The same scope should cover output.** A scope that's skipped during an
output pass needs its draw commands and elements from somewhere, so the scope
should also be the unit that keeps them (see "Retained fragments" in
[display_lists.md](display_lists.md)). The scope should be designed once,
covering refresh, placements and output, before routing, memoization, culling
and virtualization each grow their own form of skipping.

Ideas:

- **Scope headers in the placement stream** record the size of the scope's
  placement data, filled in during resolution. Skipping reads the header and
  jumps. The stream stays self-describing, nothing goes in the substrate, and
  components that never skip pay nothing.
- **Absolute offsets for direct invocation**, since jumping forward needs
  something earlier to jump from. A routing table entry could record where its
  node's placements start, making the routing table an index into the
  placements. Detached trees are a precedent, since their content consumes
  placements from its own region.
- **Headers would make structural mismatches detectable.** Today, if the
  structure at consumption doesn't match emission (e.g., an effect changes a
  collapsible's state between a refresh and the next input pass with no
  refresh in between), every later read is silently wrong. The refresh before
  each input pass (see `alia_ui_set_state_tracking` in
  [passes_and_effects.md](passes_and_effects.md)) mostly prevents this.
  Development builds could check that each scope consumed exactly what it
  emitted, like the planned identity validation for the substrate.
- This should be worked out together with separating layout from refresh,
  which also changes who emits layout and who consumes placements.

### Separating layout from refresh

To design. The roadmap plans this separation. The motivation is a move toward
retained processing:

- **targeted refresh** - rerunning only the parts that need it (see "Dirty
  tracking" in [passes_and_effects.md](passes_and_effects.md))
- **cached layout** - reusing the layout specification of an explicitly
  marked subtree when it isn't refreshed
- **layout-only invalidation** - changes that affect measurements but not
  structure (a font finishing loading, a magnification change, a freshly
  rasterized glyph) shouldn't need a refresh

Points so far:

- **The separation is sound because layout doesn't decide what's in the UI.**
  Emitting layout describes the UI's shape, but only refresh makes different
  control-flow choices (observing state, taking branches, making substrate
  lifecycle decisions). Every other pass, including any future layout stage,
  follows the structure the last refresh left. So layout emission must not
  observe state that refresh didn't, or it could produce a structure that
  differs from the one later passes follow.
- **Two realizations:** a layout pass (a pipeline stage that reruns component
  code with its own event, following refresh's structure) or retained layout
  specifications (nodes emitted during refresh, with a marked scope's nodes
  retained so skipped scopes can splice them in, and layout owning or keeping
  alive the inputs it measures, so layout-only invalidation re-resolves
  without running component code).
- **Retained specifications seem to cover all the motivations.** A layout pass
  is only needed if a specification depends on something component code reads
  that can change without a refresh, and no such case is known. Style changes
  don't qualify, since every style environment change is followed by a refresh
  before any other pass (see [style_environment.md](style_environment.md)).
- Either way, "layout is frame-local" (see "Animating layout changes") would
  become "frame-local by default, retained at marked boundaries".
- **Nothing downstream may consume an incomplete refresh, either way.** Today
  the UI system records whether its last refresh completed, and development
  builds panic if layout is resolved or a display list is built when it
  didn't (see "Discovery" in [substrate.md](substrate.md)), since the layout
  tree can borrow fields that discovery discarded. A layout pass wouldn't
  emit anything during refresh and never discovers, so the check would move
  to the start of the layout stage. Retained specifications outlive their
  pass, so they'd also have to be committed only by a complete refresh. Once
  layout owns the inputs it measures, a node from an incomplete refresh
  can't refer to freed fields, so the check would guard correctness (a tree
  that's missing nodes or has the wrong shape) rather than memory safety.
  This bears on whether the refresh lifetime survives the separation (see
  "Open questions" in [memory_safety.md](memory_safety.md)).
- **A retained specification conflicts with converting units at emission.**
  A magnification change is listed above as layout-only invalidation, but
  nodes hold physical sizes that were converted when they were emitted (see
  "Coordinates"), so they can't be resolved again at a new scale. The scale
  can also be pushed within a pass, so one tree can mix scales. Either a
  retained node keeps logical sizes along with its scale, or a magnification
  change is a refresh-level change.

## Planned work

- Separate gap values for the two axes of grids and flows (`x_gap`, `y_gap`).
- Separate X and Y spacing values (spacing is one value now).
- Experiment with "equitable" growth, which gives children similar sizes
  rather than similar increments.
- Remove children that reach a maximum size during growth from the growing
  set and redistribute the remaining space.
- Consider per-side flushness for spacing.
- Review the layout flag values.
- Streamline the dispatch of layout nodes.
- Review the legacy layout system for missing capabilities, and flesh out the
  layout benchmarks.
- Implement layout assumptions, starting with assigned widths (responsive
  containers) and visible regions (virtualization).
- Scale `inset` values, which currently aren't scaled.

## Wrapper frequency

To investigate. Layout nodes capture the common case (flags, including
`GROW`, alignment and spacing, content metrics and a container's gap). Less
common properties are wrapper nodes with their own begin/end pairs (insets,
margins, custom growth factors, minimum sizes, clamping). The
intent is that they're exceptional, so their cost (an extra node and
dispatch, and extra calls for C callers and bindings) is rarely paid and
ordinary nodes stay small.

The alternative is folding them into every node (e.g., a layout spec with
presence bits and optional trailing fields, passed to every begin and emit
call). Each container would be one begin/end pair again, but nodes would be
bigger and more complex.

Before changing anything, measure how often wrappers occur in realistic UIs
(e.g., the widget gallery) and which ones, and what folding the common ones in
would cost in node size, emission complexity and resolution time. This also
affects how easily C++ offers RAII forms (see "Layout options and scope
objects" in [cpp_api.md](cpp_api.md)).

## Open questions

- Should the alignment model be revisited (e.g., is baseline alignment general
  enough, and should there be aliases like top, bottom, left and right)?
- Should aspect ratio preservation be a node property?
- **Which units should layout resolve in?** Sizes are converted to physical
  pixels at emission today (see "Coordinates"). Resolving in logical pixels
  and converting for rendering would make a magnification change a
  layout-only (or render-only) change, but pixel snapping would then happen
  after layout. This should be settled before layout specifications are
  retained (see "Separating layout from refresh").
