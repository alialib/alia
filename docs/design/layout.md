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
  (With right-to-left text, a nested flow could be in several pieces on a line,
  each with its own box and padding. See "Supporting full text engines" in
  [text.md](text.md).)
  Whoever wants a single box around a flow puts it in an inset, which also
  keeps it in one piece.
- **A block flow reports a single box**, however many lines it has. A box is
  the area that a container is given, not an outline of its content, so the
  space that's left at the ends of the lines is part of it (as it is for a flow
  that isn't nested). Only a nested flow needs several boxes, because it shares
  its lines with the content around it. A block flow never does, since an outer
  flow places it as a unit.
- **In a flow, only text and nested flows break across lines.** Everything else
  is placed as a unit. Margins and growth overrides take on their child's
  behavior. Wrapping text in an inset (or giving it a size) keeps it in one
  piece, since that asks for a box. (See "Atomic children of flows" for how
  wide these are.)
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
  - The label is a single line if there's room for it, and it wraps otherwise
    (see "Natural sizes"). The control is just wide enough for its label
    unless it's told to fill its width (`FILL_X`), which makes it respond to
    the pointer over that whole width.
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
  its natural height** as its ascent (and the rest of that height as its
  descent), since that's the height it gets. So a row, a grid row or a z-stack
  that's taller than its group (because of a child that isn't
  baseline-aligned) still lines up with its neighbors, and so does a flow or a
  block flow whose first line is.
- **Minimum sizes can be imposed by wrappers** (`min_size`, `min_axis_size`,
  `clamped`).
- **A wrapper without a child acts as if it held something of zero size.** An
  empty margin still takes up its margins, and an empty growth override still
  grows. Content that's conditional should have its wrappers inside the
  conditional.
  - *Rejected:* leaving out margins and growth overrides that are empty. It
    would only help where the wrapper is directly empty. A margin on a column
    without children would still take up space, so code that looks equivalent
    would behave differently. It would also need a check whenever one ends.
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
- **Nodes have a natural size as well as a minimum**, and containers shrink
  their children from one toward the other when there isn't enough space (see
  "Natural sizes").

### Resolution

- **Layout nodes are emitted into a frame-local buffer and resolved offline**
  in three phases: measure horizontal requirements (sizes and growth),
  assign widths and measure the resulting vertical requirements (which lets
  text wrap), and assign 2D boxes. Later passes consume the placements by
  walking the same structure.
- **Container and wrapper nodes are constructed in place** (with placement
  `new`). For an assignment, MSVC builds the node on the stack and then copies
  it in wider pieces than it wrote, which stalls. Avoiding that made refreshing
  the application screens in the benchmarks 18 to 24% faster with MSVC (on one
  Intel laptop). It made no clear difference with GCC. Leaves are still
  assigned. MSVC already writes the plain leaf directly, and constructing it in
  place was slower.
- **Flows only break lines when they have to.** A flow works out what its
  content looks like on a single line while it adds up its widths, so if the
  content fits, measuring and placing it skip the line breaker. (Flows with a
  line gap, a minimum line height, explicit breaks or children that can
  shrink always use it.) Otherwise, the height from the last measurement is
  reused if the flow gets the width that it was measured at. Since every label
  that can wrap is in a flow, the single line is the common case.
- **The core's layout code is compiled as a single unit in optimized builds**
  (through CMake's unity builds), so that the helpers that nodes share can be
  inlined into them. With MSVC, that made resolving the benchmarks up to 15%
  faster (4 to 6% for the application screens). Debug builds compile each file
  on its own.
  - *Rejected:* compiling the whole core as a single unit. With MSVC, that lost
    the gain in resolving the application screens, and it made refreshing them
    10% slower and their spatial passes 22% slower. It barely changed the
    substrate's benchmarks. Link-time code generation had similar costs (6%
    and 16%), although it made the substrate's keyed scenarios 13% faster.
    Neither has been measured with other compilers.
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
  detached tree. On later passes, the owner measures the size that it would
  like (`alia_layout_detached_measure`), decides how much space to give it and
  assigns it (`alia_layout_detached_assign`), which resolves the tree into its
  own region of the placement arena once per placement generation.
- **A detached tree is measured within a maximum size.** It gets its natural
  size (see "Natural sizes") if that fits. Otherwise, it's as large as the
  maximum allows, but at least its minimum. The measured height only holds for
  the measured width, so the maximum should be the space that's really
  available, not (for example) the whole window.
- **Detached trees nest, and they're resolved after the main layout**, so
  their placement can depend on main layout boxes (e.g., the box of the
  widget that opened them).
- **`alia_popup_place`** (`alia/abi/ui/layout/popup.h`) places a box of a
  preferred size next to an anchor within bounds. It tries four placements
  (below or above, aligned to the anchor's start or end) and picks the one
  covering the most of the preferred size, subject to a minimum size.
  `alia_popup_max_size` gives the most room that any of them has on each axis,
  which is the maximum to measure the content with. The popup then always gets
  the width that its height was measured at (or its minimum size, if that's
  wider).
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
  those written for the other. (Natural sizes are part of the protocol instead.)

## Proposals

### Natural sizes

Agreed, including that growing children start from their minimum, and mostly
implemented. Every node reports its natural size, and containers and popups
use them. What's left is under "Migration", and the questions at the end are
still open.

With only a minimum and a growth factor on each axis, a node can't say "I'd
like 300, but I can make do with 50". That ruled out truncated labels (with an
ellipsis), tabs and breadcrumbs that squeeze, file lists, and table columns
that share space according to their content. It's also why text couldn't wrap by
default. A flow's minimum width is its widest word, so it broke after every
word unless something else gave it more.

#### Requirements

- **Both axes carry a natural size** (`natural_size`) **between the minimum
  and the growth factor.** It's never less than the minimum. (Debug builds
  assert that where nodes are dispatched.) A node that can't shrink
  reports the same value for both.
- **The natural height is the one at the assigned width**, like the minimum
  height. Wrapped text can't shrink vertically, so the two only differ for
  scroll regions and whatever contains them.
- **A node that's aligned by its baseline doesn't shrink vertically** (it
  reports its natural height as its minimum). Its ascent and descent only hold
  for one height, and it doesn't stretch today either.
- It doesn't add passes or measurements. The horizontal requirements are 12
  bytes rather than 8 and the vertical ones 24 rather than 20. Nodes don't
  store them, but rows, columns, grids and block flows keep their children's
  in scratch space. In the layout benchmarks, carrying the sizes and sharing
  by them made resolving the application screens 2 to 4% slower (and up to 13%
  for rows of growing leaves). Reporting the real natural sizes added another
  5 to 7% for the application screens and 8 to 9% for paragraphs, since flows
  add up the widths of their lines an extra time. Since then, flows have
  learned to skip the line breaker (see "Resolution"), so paragraphs and the
  table screen resolve faster than they did before natural sizes, and the
  dashboard screen is about as fast as it was.

#### Sharing space

This applies to rows, columns, grid columns and the lines of block flows.

- **A child starts from its natural size, or from its minimum if it grows.**
  If there's space left over, it's divided by growth factor, as today. If
  there isn't enough, each child gives up the same fraction of the difference
  between its starting size and its minimum.
- **Growing children start from their minimum because their size is meant to
  come from the space, not from their content.** That's what `GROW` does
  today, so it keeps its meaning. Starting from the natural size (as CSS does
  with `flex-grow: 1` alone) lets long text squeeze its neighbors. With a
  sidebar that would like 200 (and can shrink to 60) and a growing article
  whose text is 5000 wide on one line, the sidebar gets 84 of 1000.
- **No child reaches its minimum before the others do**, so this is a single
  step with one ratio. There are no shrink factors.
- **No child gets less than its minimum**, even if the children don't fit.
  They overflow instead.
- The containers all do this through `alia/abi/ui/layout/utilities/sharing.h`,
  both for measuring and for placing.
- **A container that doesn't fill its slot gets its natural size, limited to
  the slot** (but at least its minimum).
- **Block flows put a child on a line if the size that it starts from fits.**
  Children wrap rather than shrinking, so a child only shrinks if it's too wide
  to fit on a line by itself. The lines share the height if there isn't enough
  of it.

#### What nodes report

| Node                                       | Minimum                                                  | Natural                           |
| ------------------------------------------ | -------------------------------------------------------- | --------------------------------- |
| leaf, text outside of a flow               | its size                                                 | the same                          |
| row (width), column (height)               | sum of the minimums                                      | sum of the natural sizes          |
| row (height), column (width), z-stack      | largest minimum                                          | largest natural size              |
| grid column                                | largest minimum                                          | largest natural size              |
| flow, block flow (width)                   | widest unbreakable piece                                 | widest line with only hard breaks |
| flow (height)                              | the lines at the assigned width                          | the same                          |
| block flow (height)                        | the lines, using the children's minimums                 | the lines, using their natural heights |
| scroll region (along an axis that scrolls) | `minimum_length`                                         | the content's natural size        |
| `min_size`, `min_axis_size`                | the larger of the specified size and the child's minimum | the same                          |
| `clamped`                                  | the child's minimum                                      | the child's, limited to the cap   |
| collapsible (height)                       | the visible part of the child's natural height           | the same                          |
| inset, margin, growth override             | the child's (plus offsets)                               | the child's (plus offsets)        |

- **`width(340)` makes both sizes 340** (or the child's minimum, if that's
  larger). That's the size it gives today. If the child's natural size could
  exceed it, every sidebar with a paragraph in it would become as wide as the
  paragraph on one line. An axis without a specified size (here, the height)
  passes on both of the child's sizes.
- **The height that the UI reports to its host** (`alia_ui_content_height`)
  **is its natural height**, so an embedded app asks for enough room to show
  all of its scrolling content.
- **A scroll region's content gets its natural height, but only its minimum
  width** (or the viewport's size, if that's larger). Content should wrap or
  truncate before it scrolls sideways, but there's nothing to gain from
  squeezing it vertically when it can scroll.

#### Atomic children of flows

- **A child that a flow treats as a unit** (e.g., a row) **gets its natural
  width, limited to the width of the flow** (like a CSS inline block). It wraps
  rather than shrinking, so it only shrinks if it doesn't fit on a line by
  itself. It always gets its natural height.
- **The flow measures the heights of these children once it knows its own
  width.** Nothing uses them until it breaks its lines. Children whose minimum
  and natural widths are the same are measured while the flow collects
  fragments, since their widths are already settled.
- Each child is still measured once per axis, so nesting flows and rows in
  each other stays linear in their depth. The alternative is to keep measuring
  early and measure the children that don't fit again, which makes the cost of
  nesting grow with the square of the depth.
- **The way back to the child is a record that it leaves in the scratch
  space** (`alia_flow_flexible_child`: the child's node, its two widths and
  where its scratch space starts). The flow keeps a linked list of them, so
  there's nothing to count in advance, and only children that can shrink have
  one. Rejected: putting it in the fragment, which makes every word of text
  bigger.

#### Rounding

- **A flow that gets exactly its natural width must not wrap.** In 32-bit
  floats, adding the offsets of nested insets to a width and subtracting them
  again can come back slightly too small (3% of the time for three insets in
  a quick model, by up to 0.0003 pixels). Flows, block flows and scroll
  regions allow a small tolerance (1/64 of a pixel) when deciding whether
  something fits.
- **Spaces and line breaks hang over the end of a full line** rather than
  wrapping. They don't count toward the natural width either. If they wrapped,
  a space before a line break would add a blank line whenever the text before
  it just fit.
- When everything fits, children get their natural sizes as they are, not as
  the result of the shrinking formula.

#### What it replaces

- **A separate mode for measuring the preferred sizes of detached trees.** It
  only affected scroll regions, so a popup was as narrow as its text could
  wrap. Now a popup with a paragraph in it is as wide as the paragraph is on
  one line, up to the space beside its anchor, unless its content limits that
  (e.g., with `clamped`).
- **Labels that only wrap on request.** When a label that could wrap was only
  guaranteed the width of its widest word, whatever gave the control its width
  had to ask for wrapping. Now labels of labeled controls always can, and
  `FILL_X` only decides how far the control's box extends.

#### Maximum sizes and aspect ratios

- **An aspect ratio doesn't need a field.** It's a wrapper that reports a
  height for the width it's assigned. It can't derive a width from a height,
  since widths are resolved first.
- **A maximum only needs a field if containers redistribute the space that a
  child can't use** (see "Planned work"). Without that, `clamped` limits the
  natural size that it passes on, and that's enough. With it, the requirements
  need a maximum size too, so that the container knows when a child stops
  growing, and dividing the space can take several rounds.

#### Consequences

Only flows, block flows and scroll regions have different minimum and natural
sizes, so nothing else shrinks by itself. (None of the sandboxes or labs
depended on the difference. Their flows and scroll regions all grow or fill
their slots.)

- A flow that doesn't grow, or a container with one in it, is as wide as its
  text if there's room. That takes space from its growing siblings.
- A scroll region that doesn't grow is as tall as its content if there's room,
  rather than `minimum_length`.
- A flow with long text beside a growing sibling, with neither a width nor
  `GROW`, takes nearly all of the space, so it needs one of them.

#### Rejected

- **Shrink factors** (CSS `flex-shrink`). They make it possible for children
  to reach their minimums at different times, which takes iteration, and the
  minimums already say what can give way.
- **Keeping the mode in the measurement context.** It takes a second
  measurement of the whole subtree to know both sizes, and at every level that
  needs them.

#### Migration

The only step left is to add truncated text, which is a separate feature (the
engine has to draw the ellipsis) that this makes possible.

#### A simpler model for sharing space

A proposal to replace "Sharing space". It hasn't been prototyped or measured.

Today's rule (a child starts from its natural size, or from its minimum if it
grows) does what it should in most cases, but it reads like a special case: a
growth factor also lowers the size that a child starts from. It's easier to
explain as two kinds of children:

- **Content-sized children (the default) get their natural size.** If there
  isn't room, they all give up the same fraction of the difference between
  their natural size and their minimum.
- **Space-sized children (`GROW`) divide what the others leave** according to
  their factors. They keep at least their minimum.

That's mostly a different description of today's behavior, but it exposes two
places where today's behavior doesn't match it:

- **Factors only divide the space above the minimums.** In a row that's 400
  wide, two `GROW` children with minimums of 60 and 20 get 220 and 180. Instead,
  a child's size would be the larger of its minimum and its factor times a
  common unit, which gives both of them 200. A child that's held at its
  minimum leaves less for the others, so finding the unit can take several
  rounds. The largest ratio of a minimum to its factor says when one round is
  enough.
- **A container at its natural size doesn't always give its space-sized
  children theirs.** Today that size is the sum of the natural sizes, which the
  factors then divide differently. Instead, it would be the smallest size that
  gives every child its natural size: the natural sizes of the content-sized
  children, plus the total of the factors times the largest ratio of a natural
  size to its factor. (CSS grid sizes `fr` tracks this way.) This would also
  answer the open question about two growing flows below.

Other parts of the proposal:

- **Shrinking still has no factors.** The difference between a child's natural
  size and its minimum is already its weight.
- **`GROW` could be renamed to `FLEX`** (and `flex(2)`), since it would closely
  match CSS's `flex: 1`. `GROW` suggests `flex-grow`, which starts from the
  natural size.
- *Rejected:* one kind of child, where every child first goes from its minimum
  to its natural size and growth only divides what's left after that. The
  natural width of a paragraph is a single line, so a sidebar that would like
  200 gets 84 of 1000 beside a long article (the example in "Sharing space").
- **It can't express children that start from their natural size and share the
  extra** (e.g., tabs that fill a bar). Neither can today's rule. It would be a
  separate option.

#### Open questions

- Should the widest children shrink first, rather than all of them by the same
  fraction? It would keep short tabs and columns readable for longer, but it
  needs the children sorted or several rounds.
- Should text have an ambient maximum natural width (a comfortable line
  length)? It would give popups, tooltips and unsized sidebars a sensible
  width without a `clamped` around each of them.
- Should the maximum size (see "Maximum sizes and aspect ratios") be added in
  the same change? It's another float per axis, and the planned redistribution
  needs it, but nothing uses it yet.
- Should there be a C++ option for a natural width that can shrink (e.g.,
  "200 if there's room")? `width` can't express it.
- Two growing flows split a row evenly even if one needs less than its half
  and the other wraps. Is that right when the row was given exactly its
  natural width?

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
- Review the legacy layout system for missing capabilities.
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
