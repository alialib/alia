# Display Lists, Surfaces, Renderers and Platforms

This document describes how Alia's UI output is built, rendered and handed
to the platform. It replaces the "scene" and "presenter" model that was
introduced alongside the first DOM backend. The policies behind it are in
[principles.md](principles.md), and the remaining work items are tracked in
[roadmap.md](roadmap.md).

Steps 1 through 7 of the migration at the end of this document have been
implemented, so names in code font refer to real APIs unless they're marked as
future work.

## Goals

- Produce the output of a UI pass once, as a plain data structure that any
  renderer and
  any platform can consume.
- Let a platform take over the things it does better than Alia: native
  scrolling, hit testing, focus, text input and (eventually) accessibility.
- Allow a single UI to mix DOM content and GPU content. For example, a
  DOM-native page might have a native side panel and a WebGL or WebGPU canvas
  for its main display, with ordinary Alia panels drawn inside the canvas.
- Keep rendering policy (batching, target ordering, material dispatch) out of
  the core. The core builds display lists. Renderers render them.
- Make the non-DOM web case and the desktop case fall out of the same model
  rather than being separate code paths.

## Terminology

**Display list** - the output of one UI pass: a scope array, draw
command headers with their payloads, and an element array.

**Surface** - a subtree of the display list that is owned by exactly one
renderer and has a single owner for hit testing. A surface has its own
coordinate frame.

**Renderer** - something that turns the draw commands of a surface into
pixels or nodes. The GL, D3D11, WebGPU, WebGL2 and DOM backends are all
renderers.

**Platform** - the host environment. It delivers input, composites surfaces,
and provides any native capabilities (scrolling, hit testing, focus, text
input) that a surface opts into.

**Element** - an interaction region in the display list. Elements
are consumed by hit testing, not by renderers.

The word "scene" is deliberately avoided. Alia is meant to be used for
visualization, and "scene" belongs to the content that applications build,
not to the UI system's internal output. "Presenter" and "presentation" are
also retired. The old presenter combined two unrelated jobs (rendering DOM
nodes and delegating interaction to the browser), and those jobs are now the
renderer and the platform.

## The display list

A display list has four parts:

- **Scopes** - an array of structural nodes, stored in the order that they
  were opened during the pass, so a scope always comes after its parent. Each
  scope records its parent, its kind, and the first of its items.
- **Scope items** - the ordered contents of each scope, as a linked list per
  scope. An item is either a child scope or a run of commands and elements
  that belong directly to the scope. When a scope's own content is
  interrupted by a child scope, the content before and after the child forms
  two runs.
- **Draw commands** - fixed-size headers (material, Z, scope, draw ID,
  payload offset and size) that refer into a shared payload arena.
- **Elements** - interaction regions (element ID, box, Z, flags, scope).

Commands and elements are stored in the order that they were emitted, but the
tree is defined only by the items, so a scope's content isn't necessarily
contiguous in those arrays. This is what lets an overlay belong to its
surface's scope even though its content was emitted in the middle of some
other scope. Consumers walk the items of a scope rather than relying on
ranges. A depth-first walk of the items is the paint order, which breaks
ties between draw commands and between elements with the same Z index.

Draw commands and elements are separate arrays that share the scope and
scope item arrays. Renderers read scopes, scope items, headers and payloads.
Hit testing reads scopes, scope items and elements. Neither needs the other's
array. (Since a run in a display list with only elements has no commands, the
scope items of that display list can differ from those of the corresponding
drawn one. The child scopes are the same.)

### Scope kinds

- `SURFACE` - opens a new surface. See below.
- `TARGET` - the root of an offscreen draw target within a GPU surface.
- `CLIP` - intersects the inherited clip with a box.
- `TRANSLATE` - shifts the origin for descendants.
- `SCROLL` - a scroll container. It always opens a new, unscrolled content
  frame whose origin is the top-left corner of the content. The viewport is
  expressed in the parent frame. The scroll offset is stored with the scope.
- `OVERLAY` - rejoins the frame of the enclosing surface, escaping every
  enclosing clip and scroll container. Popups use this (see below). An
  overlay scope is a child of its surface's scope, no matter where it was
  opened, so it's never a descendant of a clip or scroll container.

### Frame rule

The structure of the display list never depends on who consumes it. Scope
kinds, coordinate frames and clips are the same whether a surface is rendered
by a GPU or by the DOM, and whether a scroll container scrolls natively or is
emulated. A GPU renderer resolves scroll offsets itself, in one pass over the
scopes. A DOM renderer maps each `SCROLL` scope to a native scroller. A native
container's scope also says whether the platform should show its own
scrollbars and, if so, what colors to give them (resolved from the scrollbar
style, as drawn scrollbars would be). Otherwise, the platform's scrollbars are
hidden, and the app draws its own.

Widget content is allowed to depend on the capabilities of the surface it's
emitted into. For example, a scroll view on a surface with native scrolling
does not emit scrollbars, and a text input on a surface with native text
input emits a placeholder that the platform realizes. The frame rule is
what keeps this from leaking into anything else.

A consequence is that an output pass that produces only elements and one
that produces elements and draw commands must produce identical
scopes and elements. This is tested directly.

### Resolved placements

Frame-relative values are what a DOM renderer needs, but GPU renderers and the
core's hit tester need each scope's placement in surface coordinates. Rather
than have each of them redo the work, the display list carries a `resolved`
array, parallel to the scopes, with each scope's origin and effective clip in
the coordinates of its surface (or of its draw target, inside a `TARGET`),
using the scroll offsets that were current when the display list was built.
It's computed in a single pass when the output pass finishes.

### Layout and lifetime

- Scroll-specific fields (viewport, content size, offset, scrollable axes)
  and surface-specific fields live in side arrays indexed from the scope,
  rather than on every scope.
- Scope indices are 32 bits wide. Every clip and translation creates a scope,
  so 16 bits wasn't enough.
- The UI system keeps two display lists: the latest one built with draw
  commands, and the latest one built with only elements (which happens
  before each input event is processed). Building one with only elements
  doesn't
  invalidate the display list that was last drawn.
- A display list stays valid until the next display list of the same kind is
  built. The
  pools that back display lists are never released by
  `alia_memory_release_idle`.

### Deactivated content

Retained consumers like the DOM renderer key their nodes by instance IDs, and
most content disappears because the substrate block that emitted it was
deactivated (an `if` branch that went false, a keyed item that was removed,
etc.). Rather than inferring that from the shape of the list, the substrate
logs the ID range of each block as it goes from active to inactive (or is
destroyed while active). Since a deactivated block's nested blocks are
deactivated along with it, the log covers whole subtrees. If a block is
reactivated while its entry is still in the log, the entry is retracted, so
the entries that readers see refer to blocks that are still gone.

The log is a sequence that readers consume with cursors, so it doesn't belong
to any one consumer. The display system keeps a cursor for each kind of
display list, and each display list carries the ranges that were logged
since the previous list of the same kind (`alia_display_list::deactivated`).
The log is trimmed to whichever cursor is further behind.

The DOM renderer uses this to drop children whose blocks went away without
leaving its incremental path, no matter how many there are or where they
are. It isn't a complete record of what's gone, though:

- Content can also disappear without its block being deactivated (e.g., a
  widget that stops drawing one of its primitives), so consumers still need
  a general reconciliation path.
- The log is bounded. When it's full, the oldest entries are evicted, so a
  kind of display list that isn't built for a long time can miss entries.
  Entries are also missed by a consumer that skips a display list.

### Output passes

A display list is built by an output pass, with flags that select what it
produces:
`ALIA_OUTPUT_ELEMENTS` and `ALIA_OUTPUT_DRAW` (which implies elements). It's
delivered as a single `ALIA_EVENT_OUTPUT` event (in `ALIA_CATEGORY_OUTPUT`, as
the counterpart of `ALIA_CATEGORY_INPUT`), rather than as separate draw and
region events. The event carries no payload. It only says that an output pass
is running. The state of the pass (its flags, the cursor request, and the
builder) lives in the context, as `alia_output_context`, in the same way that
layout state lives in the context during refresh passes. Widgets ask the
context whether the current pass outputs draw commands (`alia_is_draw_pass`),
since producing them takes real work.

Elements are different. `alia_element_box_region` is declarative: component
code can call it during any pass without asking which pass it is. It only has
an effect during output passes, which is when elements are added to the
display list. (Library widgets still keep it with the rest of their output
code, but that's about not running code on the wrong pass, not a
requirement.) The geometry API works the same way (see below).

The builder itself (`alia_display_list_builder`, with its arenas and cursors)
is private to the core. Unlike the public functions above, it doesn't take a
context and doesn't tolerate being used outside of output passes. Its
functions take the builder directly and assert their preconditions. The
public functions that feed it (the geometry and element functions) check for
an output pass once and only then call it.

Scopes are pushed through the geometry API: `alia_geometry_push_clip_box`,
`alia_geometry_push_translation`, `alia_geometry_push_overlay` and
`alia_geometry_push_surface`. These keep the geometry context (which input
handling uses in every pass) and the display list consistent. They can be
called during any pass, and they only open scopes during output passes.

Scroll scopes are the exception. Only the scroll region opens them (since
their job is to describe a scroll container to the platform), and apps that
want their own scroll containers use the scroll region instead. The scroll
region keeps the geometry context consistent itself: it pushes the SCROLL
scope through the builder and updates the geometry clip directly (through
`alia::set_clip_box`), rather than going through the public clip and
translation scopes, since the SCROLL scope does both.

## Surfaces

A surface is an explicit `SURFACE` scope. It carries:

- a stable identity, so that the platform can keep the native object (for
  example, a `<canvas>`) that backs it across frames - This is an
  `alia_instance_id`, the same kind of ID that element IDs are built from.
  Surfaces are explicit in component code, so each one has a presence in the
  substrate that the ID comes from.
- its kind (`ALIA_SURFACE_KIND_GPU` or `ALIA_SURFACE_KIND_NATIVE`), which
  selects the renderer that draws it
- its capabilities
- its bounds, expressed in the frame of its parent scope (and, for
  convenience, in root surface coordinates)
- a Z index, which places it among the content of its parent surface

Inside the surface, the frame starts again at `(0, 0)`. Local coordinates
(i.e., layout boxes) are unchanged, so the surface scope's origin compensates.

Components open a nested surface with `alia_geometry_push_surface`. If the
current surface can't host the requested kind, the content is emitted inline
instead (clipped to the bounds), so the same component code works on every
platform. Currently, only native surfaces can host GPU surfaces.

Every display list has a root surface. On the desktop and in the non-DOM web
case, the root surface is a GPU surface, and nothing is delegated. In a
DOM-native page, the root surface is a DOM surface, and GPU surfaces appear
inside it.

### Rules

- **Content stays inside its surface.** Nothing paints or hit-tests outside
  of its surface's bounds.
- **Overlays are explicit.** A popup or tooltip is emitted into an
  `OVERLAY` scope (`alia_geometry_push_overlay`), which rejoins the frame of
  the current surface. It's never clipped by the containers that it was
  opened from. This replaces the old heuristic that reparented clips covering
  the whole window. (Overlays can't currently escape their surface. See the
  open questions.)
- **Nesting is one-way, for now.** A DOM surface may contain GPU surfaces.
  Initially, a GPU surface may not contain DOM surfaces. Offscreen rendering
  within a GPU surface uses draw targets, not nested surfaces. Later, DOM
  overlays nested inside GPU surfaces are the intended way to embed native
  widgets (see below).
- **Z order doesn't cross surfaces.** Z indices order content within a
  surface. The platform stacks surfaces in tree order.
- **Each surface should be redrawn only when its content changes.** With
  several surfaces on a page, rendering all of them every frame is wasteful.
  (This isn't implemented yet. Currently, every surface is rendered on every
  frame.)

### Capabilities

Capabilities belong to a surface, not to the platform as a whole:

- native scrolling (`ALIA_SURFACE_CAP_NATIVE_SCROLL`)
- platform hit testing (`ALIA_SURFACE_CAP_PLATFORM_HIT_TEST`)
- native focus management (future)
- native text input (future)

Widgets query the capabilities of the surface they're emitting into with
`alia_geometry_get_surface_caps`. The same scroll view is native inside a DOM
surface and emulated inside a canvas.

## Renderers

A renderer owns a device and draws surfaces into targets. One renderer is
installed per surface kind (`alia_ui_system_set_renderer`). Its interface
(`alia_renderer_ops`) is:

- `render(user, display_list, surface)` - Draw one surface's subtree.
- resource hooks - shader registration, the MSDF atlas, and offscreen draw
  targets (which only make sense for the GPU renderer)

`alia_ui_render` renders the latest drawn display list by calling the
appropriate renderer for each surface. The core does not batch commands,
order draw targets, or drive per-target begin/bind/clear/end calls. All of
that is the renderer's business. For GPU renderers that want them, the core
exports a helper (`alia_draw_batch_surface`, in
`alia/abi/ui/drawing/batching.h`) that:

- sorts a surface's commands into batches by target, Z, clip and material,
  keeping paint order within each batch, and using scratch memory from a bump
  allocator that the caller provides (so the helper itself never allocates)
- orders draw targets so that each target is painted before any target that
  composites it
- issues the batches through a pair of callbacks (begin a target, draw a
  batch)

The GL and D3D11 renderers each keep their own table of material callbacks
and dispatch batches through it.

Material IDs are allocated by the core (`alia_material_alloc_ids`), because
the display list stores them and widgets need them during output passes. What
a
material does is defined by each renderer. A renderer that encounters a
material it doesn't support skips it. (Development builds should also warn
when that happens, but they don't yet.)

The DOM renderer supports the primitive material directly, and it turns text
run commands (text that the core has laid out but that the renderer renders
itself) into text nodes for the browser to render. Custom materials on DOM surfaces are an open question (see below). The
usual answer for a custom material is to put it on a GPU surface.

## Platforms

The platform interface (`alia_platform_ops`) replaces both
`alia_presentation_ops` and `alia_host_window_ops` from the first DOM backend.
It covers:

- the kind of the root surface and the capabilities of native surfaces
- `sync(user, display_list)` - Bring the platform up to date with a display
  list that was just built, so that the platform's hit testing reflects it.
  The platform declares what a display list must include for it to sync
  (`sync_flags`). A platform whose hit testing only needs elements can sync
  with elements-only display lists, which lets the core confirm the hot
  element without drawing. The DOM realizes elements and paint in the same
  tree, so it only syncs with display lists that include draw commands, and
  it applies its nodes immediately so that the browser's hit testing reflects
  them.
- `hit_test(user, point, out)` - Say what's under `point`: an element (on a
  surface that the platform hit-tests), a surface that the core should
  hit-test (with the point converted into that surface's coordinates), or
  nothing
- scroll offsets for native scroll containers (get and set, keyed by the
  scroll container's element ID) and the native scrollbar gutter
- the cursor
- window actions such as fullscreen

Pointer positions are delivered to the core in root surface coordinates, which
is also the space that the geometry context uses in every pass. Only the
platform knows how to map a point into an embedded surface, so it does that as
part of hit testing.

### Hit testing

Hit testing has two levels. The platform picks the surface, and the owner of
that surface picks the element:

1. The platform determines which surface is under the pointer. In the
   browser, `document.elementFromPoint` returns either a DOM hit node or a
   `<canvas>`.
2. If the surface uses platform hit testing, the platform's answer is the
   element.
3. Otherwise, the core's hit tester resolves the point within that surface's
   subtree, in surface-local coordinates. It walks the surface's scopes and
   skips any scope whose resolved clip doesn't contain the point. That's safe
   because a scope's clip contains the clips of all its descendants, which in
   turn relies on overlays not being descendants of the scopes that they're
   opened in.

When the platform doesn't provide `hit_test`, the core does both levels
itself, using the resolved placements in the display list.

#### Custom hit testing within an element (proposal)

Element parts already let each data point of a chart be its own element, but
one box per point doesn't scale to thousands of points, and boxes can't
express "nearest point" semantics. Custom hit testing would fix this by
letting an element refine the answer within its box.

An element would carry an optional hit test callback (a function pointer and
a `void*` for its data). The element's box acts as a coarse bound. When the
point is inside the box, the core calls the callback, which either returns a
part number or reports a miss. The motivating example is a point set with a
hit radius, where the part number is the index of the nearest point within
the radius.

- **Misses fall through.** Currently, containment in an element's box is the
  whole answer. With custom hit testing, a miss means that the hit tester
  continues to whatever is beneath the element (e.g., the panel behind a
  plot). This is the main change to the hit tester itself.
- **The core resolves the part on every platform.** On the DOM, the whole
  element only needs a single hit node. `elementFromPoint` returns that node,
  and the core resolves the part from there, just as it does for surfaces
  that it hit-tests itself. Since the callback is always invoked within the
  core's process, it never has to cross a platform boundary.
- **The data lives in application memory.** A chart's data typically lives
  with the application anyway, and copying thousands of points into the
  display list on every pass would defeat the purpose. Hit testing runs in
  `finalize_update`, after the pass that emitted the element, so the data
  must remain valid until the next display list replaces this one.
- **Callbacks carry a debug name.** An optional name (e.g., "nearest point")
  lets the inspector show what an element's hit test does rather than an
  opaque function pointer (see [inspection.md](inspection.md)).

Common cases like point sets and polylines would be stock callbacks built on
this mechanism, not separate kinds of elements.

### The update loop

Producing elements and draw commands in the same pass is a scheduling
decision. It's the same on every platform:

1. Build the display list (elements and draw commands), assuming that the
   hot element
   hasn't changed.
2. Synchronize the platform with the new display list (if it includes what
   the platform's `sync_flags` ask for).
3. Hit-test at the last known pointer position.
4. If the hot element changed, update it and build again.

This is what `finalize_update` does on every platform.

For DOM surfaces, it's needed for correctness. JavaScript runs to
completion, so the browser can't change the hot element partway through a
frame. However, the browser also doesn't recompute hover synchronously after
DOM mutations. If content moves under a stationary pointer, the browser
reports the change asynchronously (Chrome and Firefox), or not until the
pointer moves (some Safari versions). Without the confirm step, hover would
be wrong for at least a frame.

`elementFromPoint` is synchronous. It forces layout and then hit-tests the
way the browser really would. Since that layout would happen before the next
paint anyway, a correct guess costs almost nothing. A wrong guess costs a
second output pass and a small diff.

### Pointer capture and focus

- A drag that starts inside a GPU surface captures the pointer on that
  surface's native object (`setPointerCapture` in the browser). Leaving a
  surface without capture clears the hot element within it.
- A GPU surface should be a single tab stop. Within it, the core manages
  focus, and tabbing past the last focusable widget should return focus to
  the platform's tab order. (This hand-off isn't implemented yet. Currently,
  the web host keeps keyboard focus on the mount root.)
- On GPU surfaces, text input, IME and accessibility are emulated by the core
  and are more limited. That's acceptable for visualization displays, but it
  should be documented.

## Caching and the draw pass

- Every update ends by building a full display list in `finalize_update`.
- `alia_ui_render` renders the latest drawn display list. It brings the
  display list up to date first only if the surface size, display metrics or
  paint inputs have changed since it was built.
- Before each input event, the core builds an elements-only display list,
  so that hit testing reflects whatever earlier events changed.
- There are no caching flags for widgets to maintain. If skipping the
  elements-only output pass turns out to be worthwhile, it should be decided by
  a revision check in the core, not by individual widgets.

## The web backend

On the web, a single driver implements both the platform and the DOM
renderer. Paint nodes, hit nodes and scroll containers all hang off the same
mapping from scopes to DOM containers, so splitting them into separate
modules would mean either sharing private state across them or building the
mapping twice. Syncing and rendering may arrive in either order, so the
driver applies a display list from whichever call first sees it.

This is split into two pieces:

- `alia_dom_driver` (`drivers/platforms/dom`) is platform-neutral. It
  reconciles a retained node tree against the native root surface and emits
  a stream of mutation ops. It can be tested natively against a fake DOM.
- The web DOM host (`drivers/platforms/web`) applies those ops to the real
  DOM, hit-tests with `elementFromPoint`, forwards input, and draws GPU
  surfaces into their canvases.

GPU surfaces become `<canvas>` elements in the DOM surface's tree. The browser
positions, clips, scrolls and composites them, so scrolling a list that
contains canvases doesn't require redrawing them. The platform is free to
manage canvases as it sees fit. For example, it could create them only for
visible surfaces. Wheel input over a canvas is forwarded to the core (since
the browser can't scroll a canvas's contents), and everywhere else the
browser scrolls natively.

### GPU APIs

- **WebGPU** is the primary web GPU renderer. A single `GPUDevice` can render
  to any number of canvas contexts, sharing pipelines, atlases and material
  resources. That's the natural fit for "renderer owns a device, surfaces are
  targets". The same renderer can also run natively through Dawn or wgpu
  using the `webgpu.h` C API. Shaders fit the existing tagged-blob shader
  registration, with WGSL as one more format.
- **WebGL2** is an optional fallback, used when `navigator.gpu` is missing or
  no adapter is available, or when an application wants WebGL specifically.
  This is what's implemented today: the web DOM host creates one shared
  WebGL2 context on a hidden canvas, renders each GPU surface there with the
  GL renderer, and copies the result into the surface's own canvas. That
  avoids the browser's cap on live contexts and shares GPU resources, at the
  cost of one copy per surface per frame.
- **Pure DOM** pages need neither. A page that only uses DOM surfaces works
  without a GPU.

As of late 2026, WebGPU ships in Chromium (Windows, macOS, ChromeOS and
recent Android devices), in Safari 26, and in Firefox on Windows and
Apple-silicon macOS. Linux support in stable Chromium and Firefox builds was
still pending. That gap is the main reason to keep WebGL2.

## Migration

The order below was chosen so that each step is useful on its own. Steps 1
through 7 are done.

1. **Fix display list lifetime.** Stop releasing the pools that back a live
   display list.
2. **Rename.** The scene became the display list, and presenters went away as
   a concept. The draw and regions events became a single output event, whose
   state (including its flags) lives in the context, and the display list
   builder became private.
3. **Unify scroll scopes.** Every `SCROLL` scope opens a content frame, and
   the scroll view has a single code path.
4. **Move batching into renderers.** Renderers have a `render` entry point and
   use the batching helper.
5. **Introduce the platform interface** with per-surface capabilities.
6. **Add `hit_test` and the confirm step** for platform hit testing.
7. **Support multiple surfaces**, starting with GPU surfaces inside a DOM
   surface on the web.
8. **Add a WebGPU renderer.** (Not started.)

## Testing

These are covered by `tests/core/impl/ui/display/test_display_list.cpp` and
`tests/drivers/platforms/dom/test_driver.cpp`:

- Element-only and full output passes produce identical scopes and elements.
- Elements nested under translations and clips inside scroll containers
  hit-test correctly, both with and without native scrolling.
- Nested scroll containers restore their state correctly.
- A display list remains readable after idle memory release.
- Surface-local coordinates round-trip through input and hit testing.
- Overlays escape clips and scroll containers, and they belong to their
  surface's scope.
- Content that's interrupted by a child scope forms separate runs.
- The confirm step finds the hot element within a single update.
- The DOM renderer's reconciliation produces minimal operations for common
  changes (insertions, removals, reordering).

Display lists are plain data, so most of these tests can run headlessly.
The same is true of application tests. A test (or an AI agent writing one) can
build a display list, query its element arrays, inject events and assert on
the results, all deterministically and without a browser or a GPU.

## Deferred

These are expected to matter eventually but aren't needed for the work
above:

- **DOM overlays inside GPU surfaces.** If native widgets (such as a native
  text input) are ever needed within a canvas, they should be embedded as DOM
  overlays nested inside the GPU surface, positioned by the platform over the
  canvas. This lifts the one-way nesting rule.
- **Accessibility.** Which fields elements should carry, and how GPU surfaces
  expose accessibility at all.
- **Virtualization.** How the platform's surface management (such as only
  creating canvases for visible surfaces) interacts with Alia's own
  virtualization.
- **Declared bounds for culling.** Only clip and scroll scopes currently let
  the hit tester skip a subtree. A component (such as a panel) could opt in
  by opening a scope that declares a box with no effect on clipping or
  painting. That would be a promise that everything in its subtree, except
  overlays (which aren't in it anyway), is inside the box. Hit testing and
  GPU renderers could then skip the subtree when the box misses the point or
  the visible area. The box wouldn't need to be tight, since the spacing
  around widgets usually covers things like focus rings. The same promise is
  what culling during traversal (on the roadmap) needs to skip running a
  subtree for an event that can't concern it, so one declaration could serve
  both.

## Open questions

These need an answer during implementation, but there's no strong preference
yet:

- Should the DOM renderer destroy the nodes of deactivated blocks before the
  walk, rather than dropping them when the walk reaches them? Since the
  deactivated ranges in a display list are now exact (entries are retracted
  when a block is reactivated), this is safe, and it would keep the walk free
  of special cases and give slow-path containers fewer stale children to
  reconcile. The cost is an index of nodes ordered by instance ID (since one
  instance can own several nodes), which would have to be maintained on every
  node creation and destruction. The current approach costs nothing unless a
  container's children change.

- How should custom materials work on DOM surfaces? Options include a
  DOM-specific material hook (used by the built-in primitive material as
  well), lowering a material to primitives, or rendering it into a small
  canvas.
- Should overlays be able to escape their surface? For example, a popup
  opened from a panel inside a canvas might be better placed in the
  surrounding DOM surface (or in a dedicated top-level overlay canvas) than
  clipped by the canvas.
- How should overlays follow anchors inside native scroll containers? An
  overlay's position is fixed when the display list is built, and the DOM
  driver puts it in the surface's root container. So when the platform
  scrolls a container natively, the anchor moves immediately, but the overlay
  only catches up on the next update, which can make it visibly lag during
  fast scrolling. (On GPU surfaces, scrolling is emulated, so the two stay in
  sync.) Also, since an overlay escapes its anchor's clip, a popup whose
  anchor scrolls out of view stays on screen, pinned to the surface edge by
  placement. The likely direction is to let the platform position overlays
  when it can. The OVERLAY scope would carry a detail record with the anchor
  box, the overlay's size and a placement policy (the inputs that
  `alia_popup_place` takes now). The DOM driver would put an invisible anchor
  node at the anchor box inside the scroll container and position the
  overlay's container with CSS anchor positioning, which also offers a way to
  hide the overlay when its anchor isn't visible. GPU surfaces, and browsers
  without anchor positioning, would keep the current behavior. This would
  also make the overlay a box rather than a mode, so its content should start
  at `(0, 0)` within it, instead of keeping the enclosing local coordinates
  as overlays do now. (That's required on the DOM anyway, since the platform
  decides where the overlay's container ends up.) The API would become
  something like `alia_geometry_push_overlay(ctx, anchor, size, policy)`, with
  `anchor` in the enclosing local coordinates, and `popup` would mostly reduce
  to measuring its content and making that call. The costs are
  that placement is implemented twice (and the two can disagree about things
  like flipping), that the top layer takes Z order out of Alia's hands, and
  that browser support is recent. Simpler policies, such as dismissing on
  scroll or hiding the popup once its anchor is clipped, are widget-level
  alternatives. It's worth seeing how noticeable the lag is in practice
  before choosing.
