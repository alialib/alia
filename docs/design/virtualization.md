# Virtualization

This document describes how Alia plans to handle UIs that are much larger than
what's visible, such as long lists, big trees and large grids, without
invoking or laying out all of their content every frame. Terms are defined in
[glossary.md](glossary.md).

Status: proposal. Scroll views exist, but there's no virtualization yet. (The
legacy code had a prototype that required all list items to have the same
height.) This is one of the bigger remaining hurdles, because it interacts
with scrolling, layout, focus, event routing and state retention.

This design borrows from systems that are known to handle virtualization
well, including Flutter's slivers, Jetpack Compose's lazy lists, Android's
`RecyclerView`, TanStack Virtual and the browser's `content-visibility`.

## Scope

In practice, "general virtualization" means two things:

- **virtualized sequences** - lists of items with arbitrary (and possibly
  varying) sizes - Trees are virtualized as sequences too, by flattening the
  visible rows according to their expansion state. That's what virtualized
  tree views generally do, and it avoids the need for nested virtualization.
- **2D grids** - grids that are virtualized along both axes (e.g., a
  spreadsheet)

Large text documents are a different problem. They're virtualized by line,
inside the text engine, and they're out of scope here.

## Virtual containers

A **virtual container** (e.g., a virtual list) is a component that owns the
virtualization of its items. It knows how many items there are, can map
between indices and keys, and decides which items to invoke. The rest of the
UI doesn't need to know that the content is virtualized.

The application's data needs to support random access, i.e., a count and a
way to get the key (and content) of the item at a given index. Item content is
still specified by ordinary component code, which is invoked for the items
that the container decides to include.

### Scroll position as an anchor

The scroll position of a virtual container is primarily a **scroll anchor**:
the key of an item and an offset within that item. The pixel offset is derived
from it, and the scrollbar thumb is an estimate. (Scroll anchors are unrelated
to substrate anchors. In this document, "anchor" always means a scroll
anchor.)

This is what keeps lists with variable-size items stable. When items above the
view are measured and turn out to be a different size than estimated, the
anchor item stays where it is on the screen, and only the derived pixel offset
changes. It also makes several other things straightforward:

- **scrolling to an uninvoked item** - The container sets the anchor to the
  item's key with an offset of 0. The next refresh invokes the item, and its
  position is exact.
- **dragging the scrollbar thumb** - The thumb's position maps to an item
  index (as a fraction of the item count) rather than to a pixel offset, which
  avoids the jitter that changing estimates would otherwise cause.
- **content changes** - If items are inserted or removed above the anchor,
  the view stays on the same item.

A virtual container may also remember a few nearby anchors, so that it can
recover if the anchor item itself is removed.

### Measured sizes and estimates

A virtual container keeps a **size cache** that records the last measured size
of each item, by key. (This is the idea behind the browser's
`contain-intrinsic-size: auto`.) An entry is small (a float or two per item),
and it should outlive the item's substrate block, so that items that have been
seen before never have to be estimated again. Estimation errors then only come
from items that have never been laid out.

Since item sizes generally depend on the available width (e.g., because text
wraps), cached heights are only valid for the width at which they were
measured. A change in width invalidates them, and the anchor keeps the view
stable while they're remeasured.

Items that have never been measured are estimated. The default estimate is a
running average of the measured items, and applications can supply their own
estimator (e.g., if they know that some kinds of items are much larger than
others).

Containers whose items all have the same size skip all of this. Their visible
range can be computed exactly, and no estimation is needed.

### Filler

Items that aren't invoked are represented in the layout tree by **filler**:
specially tagged layout nodes whose sizes are the sums of the (measured or
estimated) sizes of the items that they stand in for. Typically, there's one
filler node before the invoked range and one after it. So a scroll view always
sees a complete picture of its content, even though parts of it are estimates.

## Deciding what to invoke

A virtual container needs to know what's visible in order to decide which
items to invoke, but what's visible is only known after layout, which comes
after refresh. This is resolved with layout assumptions (see "Layout
assumptions" in [layout.md](layout.md)):

1. During refresh, the container assumes which part of its content is
   visible, based on its anchor, its size cache and the previous layout. It
   adds some **overscan** (content just outside the assumed visible region) to
   make the assumption conservative.
2. It invokes the items that cover that region and emits filler for the rest,
   along with an assumption node that states that the visible part of its
   content is within the region that it covered.
3. If, after layout, the actual visible region isn't covered (i.e., filler
   would end up on screen), the assumption node records the actual visible
   region, and another refresh is issued. The container then invokes the
   items for that region.

Because measured sizes are cached and failures report the actual visible
region, this almost always converges in one or two iterations, even on the
first frame. It also works for a virtual container that's nested within
larger scrolling content (e.g., a list below a header in a scrolling page),
since the assumption is checked wherever the container ends up.

## Pinned items

Some items must stay invoked even when they're offscreen. These include:

- the item that has focus
- items with an active text edit or IME composition
- items that are animating (e.g., animating out after being removed)

A virtual container invokes pinned items in addition to its visible range.
(They're laid out at their measured or estimated positions, outside the
viewport.) This solves most of the focus problem, since the focused item never
disappears.

## Navigation and targeting

Since a virtual container knows the order of its items, it handles navigation
into items that aren't invoked:

- **keyboard navigation** - When a focus query runs off the end of the
  invoked range, the container answers it on behalf of the next (or previous)
  item. It moves its anchor to bring that item into view, and the focus change
  is resolved by key or path ID once the item has been invoked.
- **scrolling into view** - A command to scroll a key into view is handled by
  setting the anchor to that key.
- **events that target uninvoked items** - Targets that must survive an item
  not being invoked (or having its block collected) are identified by path ID
  or key rather than by instance ID. See "Durable targets" in
  [ids_and_routing.md](ids_and_routing.md).

## Retention

Items that scroll out of view are deactivated rather than destroyed, so their
cached data is released, but their state survives as long as their block
exists.

However, keeping every item that has ever been scrolled past doesn't scale. A
user who scrolls through a million-item list would leave a million inactive
blocks behind. And requiring the application to explicitly delete items that
are removed from its data is a burden that's easy to get wrong. So virtual
containers should use key tables that deactivate unseen items and later
collect them under the memory budget for inactive blocks (see "Key table
policies" in [substrate.md](substrate.md)). Explicit deletion is at most a
hint that an item can be collected right away.

State that must survive collection should be persistent (see
[state.md](state.md)). More often, per-item state in very large collections
(e.g., selection and expansion) belongs in the application's data model.

The size cache is separate from the item blocks, so it survives collection. It
needs its own bound, but it's much smaller.

## Platform considerations

- **the DOM** - With native scrolling, scroll offsets are reported
  asynchronously, so content can scroll into view before Alia has had a chance
  to invoke it. The overscan needs to be larger to avoid blank flashes. Filler
  maps naturally onto spacer elements. (The browser's own scroll anchoring,
  `overflow-anchor`, may need to be disabled so that it doesn't fight Alia's.)
- **accessibility** - Assistive technologies need to know the total number of
  items and each invoked item's position in the set (e.g., `aria-setsize` and
  `aria-posinset`), even though most items aren't invoked.

## Staging

Virtualization should be built in stages:

1. **output culling** - Content is still invoked and laid out, but offscreen
   content isn't drawn. This is a cheap win that doesn't need any of the
   above.
2. **fixed-size virtual lists** - All items have the same size, so the visible
   range can be computed exactly, without estimation or layout assumptions.
   This covers a lot of real use cases.
3. **variable-size virtual lists** - These need anchors, the size cache,
   estimation, filler, layout assumptions, pinning and container-owned
   navigation.
4. **virtual grids** - These are virtualized along both axes.

Stage 3 also depends on several other pieces of work:

- skipping the layout placements of content that isn't invoked (see "Skipping
  and placement structure" in [layout.md](layout.md))
- collecting inactive blocks (see [substrate.md](substrate.md))
- path IDs for durable targets (see [ids_and_routing.md](ids_and_routing.md))

## Rejected: lazy `map`

Earlier notes considered a lazy `map` (lazily computing derived values for
each item). That would have required capturing the mapping function, which
goes against how components are normally written. Derived values can simply be
computed inside each item's component (and cached in its block or memoized).

## Open questions

- How should the size cache be bounded? Should it be keyed by key alone, or by
  key and width?
- How much overscan is appropriate, and should it adapt to scrolling speed?
- How exactly should focus queries be answered on behalf of uninvoked items?
- How do virtual grids handle anchors (one per axis, or a single cell)?
- How should selection ranges that include uninvoked items be represented?
  (Probably in the application's data model, by key or index range.)
