# Virtualization

Status: proposal. Scroll views exist, but nothing is virtualized. (The legacy
code had a prototype that required all items to have the same height.) This is
one of the bigger remaining hurdles, since it interacts with scrolling,
layout, focus, event routing and state retention.

This covers UIs much larger than what's visible (long lists, big trees, large
grids), without invoking or laying out all their content every frame. It
borrows from Flutter's slivers, Jetpack Compose's lazy lists, Android's
`RecyclerView`, TanStack Virtual and the browser's `content-visibility`.
Terms are in [glossary.md](glossary.md).

## Decisions

### Scope

- **"General virtualization" means virtualized sequences and 2D grids.**
  Sequences are lists of items with arbitrary (possibly varying) sizes. Trees
  are virtualized as sequences too, by flattening the visible rows according
  to their expansion state, as
  virtualized tree views generally do, which avoids nested virtualization.
  2D grids are virtualized along both axes (e.g., a spreadsheet).
- **Large text documents are out of scope.** They're virtualized by line,
  inside the text engine.

### Virtual containers

- **A virtual container (e.g., a virtual list) owns the virtualization of its
  items.** It knows the item count, maps between indices and keys and decides
  which items to invoke. The rest of the UI doesn't need to know that the
  content is virtualized.
- **The application's data needs random access**: a count and a way to get the
  key (and content) at an index. Item content is still ordinary component code,
  invoked for the items the container includes.

### Scroll position as an anchor

- **A virtual container's scroll position is primarily a scroll anchor**: an
  item's key and an offset within it. The pixel offset is derived, and the
  scrollbar thumb is an estimate. (Scroll anchors are unrelated to substrate
  anchors. Here, "anchor" always means a scroll anchor.)
- **Anchoring keeps variable-size lists stable.** When items above the view
  measure differently than estimated, the anchor item stays put on screen and
  only the derived pixel offset changes. It also makes these straightforward:
  - **scrolling to an uninvoked item** - The container sets the anchor to its
    key with offset 0. The next refresh invokes it, and its position is exact.
  - **dragging the thumb** - The thumb maps to an item index (as a fraction of
    the count), not a pixel offset, avoiding jitter from changing estimates.
  - **content changes** - Insertions or removals above the anchor leave the
    view on the same item.
- A container may also remember a few nearby anchors, to recover if the anchor
  item itself is removed.

### Measured sizes and estimates

- **A virtual container keeps a size cache**: each item's last measured size,
  by key (the idea behind `contain-intrinsic-size: auto`). An entry is a float
  or two, and it should outlive the item's block, so items seen before are
  never estimated again and errors only come from items never laid out.
- **Cached heights are only valid at the width they were measured at**, since
  sizes generally depend on width (e.g., wrapping text). A width change
  invalidates them, and the anchor keeps the view stable while they're
  remeasured.
- **Unmeasured items are estimated**, by default with a running average of
  measured items. Applications can supply an estimator (e.g., knowing some kinds
  of items are much larger).
- **Containers whose items all have the same size skip all this.** Their
  visible range is computed exactly.

### Filler

- **Uninvoked items are represented in the layout tree by filler**: specially
  tagged nodes sized as the sum of the (measured or estimated) sizes they
  stand in for, typically one before the invoked range and one after. So a
  scroll view always sees a complete picture of its content, partly
  estimated.

### Deciding what to invoke

What's visible is only known after layout, which follows refresh, so this uses
layout assumptions (see "Layout assumptions" in [layout.md](layout.md)):

1. During refresh, the container assumes which part of its content is visible
   (from its anchor, size cache and the previous layout), adding **overscan**
   (content just outside that region) to make the assumption conservative.
2. It invokes the items covering that region and emits filler for the rest,
   plus an assumption node stating that the visible part of its content is
   within the covered region.
3. If, after layout, the visible region isn't covered (filler would be on
   screen), the node records the actual visible region and another refresh is
   issued. The container then invokes the items for that region.

- **This almost always converges in one or two iterations, even on the first
  frame**, since measured sizes are cached and failures report the actual
  region.
- **It works for containers nested in larger scrolling content** (e.g., a
  list below a header in a scrolling page), since the assumption is checked
  wherever the container ends up.

### Pinned items

- **Some items must stay invoked offscreen.** The container invokes these pinned
  items in addition to its visible range, laid out at their measured or
  estimated positions outside the viewport. They include the focused item, items
  with an active text edit or IME composition, and animating items (e.g.,
  animating out after removal). This solves most of the focus problem, since the
  focused item never disappears.

### Navigation and targeting

- **The container handles navigation into uninvoked items**, since it knows
  their order:
  - **keyboard navigation** - When a focus query runs off the end of the
    invoked range, the container answers for the next (or previous) item,
    moves its anchor to bring it into view, and the focus change is resolved
    by key or path ID once the item is invoked.
  - **scrolling into view** - A command to scroll a key into view sets the
    anchor to that key.
  - **events targeting uninvoked items** - Targets that must survive an item
    not being invoked (or its block being destroyed) use path IDs or keys, not
    instance IDs (see "Routing" in [ids_and_routing.md](ids_and_routing.md)).

### Retention

- **Items that scroll out of view are retained only if their state was
  modified.** Virtual containers use key scopes under `RETAIN_MODIFIED` (see
  "Retention policies" and "Modified state" under "Proposals" in
  [substrate.md](substrate.md)). An item that holds nothing but its initial
  state is destroyed, since recreating it restores the same thing, and an
  item that the user changed is deactivated and retained. So what's retained
  grows with what the user changed, not with what they scrolled past (a
  million-item list doesn't leave a million inactive blocks).
- **An item that's removed from the data needs `alia_substrate_delete_key`**
  if it might have been modified. A missed deletion retains one modified item,
  which tools show under its owner.
- **Per-item state in very large collections** (e.g., selection, expansion)
  often belongs in the application's data model anyway. State that must
  survive its item's destruction should be external state (see "External
  state" in [state.md](state.md)).
- **The size cache is separate from item blocks**, so it survives their
  destruction. It needs its own bound, but it's much smaller.

### Platform considerations

- **On the DOM**, native scroll offsets are reported asynchronously, so content
  can scroll into view before Alia invokes it, and overscan needs to be larger
  to avoid blank flashes. Filler maps naturally onto spacer elements. The
  browser's own scroll anchoring (`overflow-anchor`) may need to be disabled
  so it doesn't fight Alia's.
- **For accessibility**, assistive technologies need the total item count and
  each invoked item's position (e.g., `aria-setsize`, `aria-posinset`), though
  most items aren't invoked.

## Rejected

- **A lazy `map`** (lazily computing derived values per item) would require
  capturing the mapping function, which goes against how components are
  normally written. Derived values can be computed in each item's component
  (and cached in its block or memoized).

## Staging

Virtualization should be built in stages:

1. **output culling** - Content is still invoked and laid out, but offscreen
   content isn't drawn. It's a cheap win that needs none of the above.
2. **fixed-size virtual lists** - All items have the same size, so the visible
   range is computed exactly,
   without estimation or layout assumptions. This covers many real uses.
3. **variable-size virtual lists** - These need anchors, the size cache,
   estimation, filler, layout assumptions, pinning and container-owned
   navigation.
4. **virtual grids** - virtualized along both axes

Stage 3 also depends on skipping the placements of content that isn't invoked
(see "Skipping and placement structure" in [layout.md](layout.md)),
retention policies (see [substrate.md](substrate.md)) and path IDs for
durable targets (see [ids_and_routing.md](ids_and_routing.md)).

## Open questions

- How should the size cache be bounded? Should it be keyed by key alone, or by
  key and width?
- How much overscan is appropriate, and should it adapt to scrolling speed?
- How exactly should focus queries be answered on behalf of uninvoked items?
- How do virtual grids handle anchors (one per axis, or a single cell)?
- How should selection ranges that include uninvoked items be represented?
  (Probably in the application's data model, by key or index range.)
