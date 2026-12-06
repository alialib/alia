# Display Lists, Surfaces, Renderers and Platforms

Status: partially implemented. Display lists, surfaces, renderers, the
platform interface, platform hit testing with the confirm step, and GPU
surfaces inside a DOM surface on the web exist. The WebGPU renderer, custom
hit testing, per-surface redraw and the focus hand-off don't.

This covers how UI output is built, rendered and handed to the platform. The
policies behind it are in [principles.md](principles.md), and the remaining
work is tracked in [roadmap.md](roadmap.md).

Goals:

- Produce a pass's output once, as plain data that any renderer and platform
  can consume.
- Let a platform take over what it does better: native scrolling, hit
  testing, focus, text input and (eventually) accessibility.
- Let one UI mix DOM and GPU content (e.g., a DOM page with a native side
  panel and a WebGL or WebGPU canvas for its main display, with ordinary Alia
  panels drawn inside the canvas).
- Keep rendering policy (batching, target ordering, material dispatch) out of
  the core. The core builds display lists, and renderers render them.
- Make the non-DOM web case and the desktop case fall out of the same model.

## Terms

- **display list** - the output of one output pass: scopes, scope items, draw
  command headers with payloads, and elements
- **surface** - a subtree of the display list owned by exactly one renderer,
  with a single owner for hit testing and its own coordinate frame
- **renderer** - something that turns a surface's draw commands into pixels
  or nodes (the GL, D3D11, WebGPU, WebGL2 and DOM backends)
- **platform** - the host environment, which delivers input, composites
  surfaces and provides native capabilities (scrolling, hit testing, focus,
  text input) that a surface opts into
- **element** - an interaction region, consumed by hit testing, not renderers

## Decisions

### The display list

- **A display list has four parts.** Scopes are structural nodes in the order
  they were opened (so a scope follows its parent), each recording its
  parent, kind and first item. Scope items are each scope's ordered contents,
  as a linked list per scope: a child scope or a run of commands and elements
  belonging directly to the scope (content interrupted by a child scope forms
  two runs). Draw commands are fixed-size headers (material, Z, scope, draw
  ID, payload offset and size) into a shared payload arena. Elements are
  interaction regions (element ID, box, Z, flags, scope).
- **The tree is defined only by the items**, so a scope's content needn't be
  contiguous in the command and element arrays (which are in emission order).
  That's what lets an overlay belong to its surface's scope though its
  content was emitted in the middle of another scope. Consumers walk items,
  not ranges. A depth-first walk of the items is the paint order, which breaks
  Z ties.
- **Commands and elements are separate arrays sharing the scope and item
  arrays.** Renderers read scopes, items, headers and payloads. Hit testing
  reads scopes, items and elements. (An elements-only list's items can differ
  from the drawn one's, since its runs have no commands, but its child scopes
  are the same.)
- **Scope kinds:**
  - `SURFACE` opens a new surface.
  - `TARGET` is the root of an offscreen draw target within a GPU surface.
  - `CLIP` intersects the inherited clip with a box.
  - `TRANSLATE` shifts the origin for descendants.
  - `SCROLL` is a scroll container. It always opens a new, unscrolled content
    frame with its origin at the content's top left. The viewport is in the
    parent frame, and the scroll offset is stored with the scope.
  - `OVERLAY` rejoins the enclosing surface's frame, escaping every enclosing
    clip and scroll container. It's a child of its surface's scope wherever it
    was opened, so it's never a descendant of a clip or scroll container.
    Popups use it.
- **The display list carries resolved placements** (`resolved`, parallel to
  the scopes): each scope's origin and effective clip in its surface's
  coordinates (or its draw target's, inside a `TARGET`), using the scroll
  offsets current at build time. DOM renderers need frame-relative values, but
  GPU renderers and the core's hit tester need surface coordinates, so this
  is computed once, in a single pass when the output pass finishes.
- **Scroll-specific fields** (viewport, content size, offset, scrollable axes)
  **and surface-specific fields live in side arrays** indexed from the scope.
- **Scope indices are 32 bits**, since every clip and translation creates a
  scope and 16 bits wasn't enough.

### The frame rule

- **The display list's structure never depends on its consumer.** Scope
  kinds, coordinate frames and clips are the same whether a surface is drawn
  by a GPU or the DOM, and whether scrolling is native or emulated. A GPU
  renderer resolves scroll offsets itself in one pass over the scopes, and a
  DOM renderer maps each `SCROLL` scope to a native scroller.
- **A native scroll container's scope says whether the platform shows its own
  scrollbars** and, if so, their colors (resolved from the scrollbar style, as
  drawn ones would be). Otherwise, platform scrollbars are hidden and the app
  draws its own.
- **Widget content may depend on the surface's capabilities** (e.g., a scroll
  view on a native-scrolling surface emits no scrollbars, and a text input on
  a surface with native text input emits a placeholder the platform realizes).
  The frame rule keeps this from leaking further.

### Lifetime

- **The UI system keeps two display lists**: the latest drawn one and the
  latest elements-only one (built before each input event). Building an
  elements-only list doesn't invalidate the last drawn one.
- **A display list stays valid until the next one of the same kind is
  built.** Its pools are never released by `alia_memory_release_idle`.

### Deactivated content

- **The substrate logs the instance ID range of each block that goes from
  active to inactive** (or is destroyed while active), e.g., an `if` branch
  that went false or a removed keyed item, so retained consumers
  keyed by instance ID (like the DOM renderer) needn't infer removals from the
  list's shape. Nested blocks deactivate with their parent, so the log covers
  whole subtrees. Reactivating a block while its entry is still logged
  retracts the entry, so entries readers see refer to blocks that are still
  gone.
- **Readers consume the log with cursors**, so it belongs to no one consumer.
  The display system keeps a cursor per kind of display list, each list
  carries the ranges logged since the previous list of its kind
  (`alia_display_list::deactivated`), and the log is trimmed to the cursor
  furthest behind.
- **The DOM renderer uses it to drop children whose blocks went away**
  without leaving its incremental path, however many there are and wherever
  they are.

### Output passes

- **One output pass builds a display list**, with flags selecting what it
  produces (`ALIA_OUTPUT_ELEMENTS`, and `ALIA_OUTPUT_DRAW`, which implies
  elements). It's a single `ALIA_EVENT_OUTPUT` event (in
  `ALIA_CATEGORY_OUTPUT`, the counterpart of `ALIA_CATEGORY_INPUT`) with no
  payload, not separate draw and region events.
- **The pass's state lives in the context** (`alia_output_context`: flags,
  cursor request and builder), as layout state does during refresh. Widgets
  ask whether the pass draws (`alia_is_draw_pass`), since drawing takes real
  work.
- **Elements are declarative.** `alia_element_box_region` can be called during
  any pass without asking which pass it is, and it only has an effect during
  output passes. (Library widgets keep it with their output code anyway, to
  avoid running code on the wrong pass, but that isn't a requirement.)
- **The builder (`alia_display_list_builder`, with its arenas and cursors) is
  private to the core.** Its functions take the builder, not a context, don't
  tolerate use outside output passes and assert their preconditions.
  The public geometry and element functions check for an output pass once and
  then call it.
- **Scopes are pushed through the geometry API**
  (`alia_geometry_push_clip_box`, `alia_geometry_push_translation`,
  `alia_geometry_push_overlay`, `alia_geometry_push_surface`), which keeps the
  geometry context (used by input handling in every pass) and the display
  list consistent. They can be called during any pass, update the geometry
  context in every pass and only open scopes during output passes.
- **Only the scroll region opens `SCROLL` scopes**, since their job is to
  describe a scroll container to the platform. Apps that want their own
  scroll containers use the scroll region. It pushes the scope through the
  builder and updates the geometry clip directly (`alia::set_clip_box`),
  since a `SCROLL` scope both clips and translates.
- **There are no caching flags for widgets.** Every update ends by building a
  full display list in `finalize_update`. `alia_ui_render` renders the latest
  drawn list, rebuilding it first only if the surface size, display metrics
  or paint inputs changed. If skipping the elements-only pass turns out to be
  worthwhile, a revision check in the core should decide it, not widgets.

### Surfaces

- **A surface is an explicit `SURFACE` scope** carrying:
  - a stable identity (an `alia_instance_id`), so the platform can keep its
    native object (e.g., a `<canvas>`) across frames - Surfaces are explicit
    in component code, so each has a substrate presence to take the ID from.
  - its kind (`ALIA_SURFACE_KIND_GPU` or `ALIA_SURFACE_KIND_NATIVE`), which
    selects its renderer
  - its capabilities
  - its bounds in its parent scope's frame (and in root surface coordinates)
  - a Z index among its parent surface's content
- **Inside a surface, the frame restarts at `(0, 0)`.** Layout boxes are
  unchanged, so the scope's origin compensates.
- **`alia_geometry_push_surface` falls back to inline content** (clipped to
  the bounds) if the current surface can't host the requested kind, so the
  same component code works everywhere. Only native surfaces can host GPU
  surfaces for now.
- **Every display list has a root surface.** On the desktop and in the
  non-DOM web case, it's a GPU surface and nothing is delegated. In a DOM
  page, it's a DOM surface with GPU surfaces inside.
- **Content stays inside its surface**, for painting and hit testing.
- **Overlays are explicit.** Popups and tooltips go in an `OVERLAY` scope
  (`alia_geometry_push_overlay`), which is never clipped by the containers it
  was opened from. This replaced a heuristic that reparented clips covering
  the whole window. Overlays can't currently escape their surface (see "Open
  questions").
- **Nesting is one-way for now.** A DOM surface may contain GPU surfaces, but
  initially not the reverse. Offscreen rendering within a GPU surface uses draw
  targets, not nested surfaces. Later, DOM overlays nested in GPU surfaces are
  the intended way to embed native widgets (see "Deferred").
- **Z order doesn't cross surfaces.** Z orders content within a surface, and
  the platform stacks surfaces in tree order.
- **Each surface should be redrawn only when its content changes**, since
  rendering several surfaces every frame is wasteful. Not implemented, and
  every surface is rendered every frame.
- **Capabilities belong to a surface**, not the platform: native scrolling
  (`ALIA_SURFACE_CAP_NATIVE_SCROLL`), platform hit testing
  (`ALIA_SURFACE_CAP_PLATFORM_HIT_TEST`), and later native focus and native
  text input. Widgets query them with `alia_geometry_get_surface_caps`, so the
  same scroll view is native in a DOM surface and emulated in a canvas.

### Renderers

- **A renderer owns a device and draws surfaces into targets.** One is
  installed per surface kind (`alia_ui_system_set_renderer`). Its interface
  (`alia_renderer_ops`) is `render(user, display_list, surface)` plus resource
  hooks (shader registration, the MSDF atlas, offscreen draw targets, which
  only make sense for GPU renderers).
- **The core doesn't batch, order draw targets or drive per-target
  begin/bind/clear/end.** `alia_ui_render` calls each surface's renderer. For
  GPU renderers that want it, `alia_draw_batch_surface`
  (`alia/abi/ui/drawing/batching.h`) sorts a surface's commands into batches
  by target, Z, clip and material (keeping paint order within a batch, using
  caller-provided bump-allocator scratch, never allocating itself), orders
  targets so each is painted before anything compositing it, and issues
  batches through two callbacks (begin a target, draw a batch). The GL and
  D3D11 renderers dispatch batches through their own material callback
  tables.
- **The core allocates material IDs** (`alia_material_alloc_ids`), since the
  display list stores them and widgets need them during output. Renderers
  define what a material does and skip ones they don't support. Development
  builds should warn about that (they don't yet).
- **The DOM renderer supports the primitive material** and turns text run
  commands (text the core laid out but the renderer renders) into text nodes.
  The usual answer for a custom material is a GPU surface (see "Open
  questions").

### Platforms

- **The platform interface (`alia_platform_ops`)** replaced
  `alia_presentation_ops` and `alia_host_window_ops`. It covers:
  - the root surface's kind and the capabilities of native surfaces
  - `sync(user, display_list)`, which brings the platform up to date with a
    freshly built list so its hit testing reflects it - The platform declares
    what a list must include for it to sync (`sync_flags`). One that only
    needs elements can sync with elements-only lists, letting the core confirm
    the hot element without drawing. The DOM realizes elements and paint in
    one tree, so it only syncs with drawn lists, and it applies its nodes
    immediately so the browser's hit testing reflects them.
  - `hit_test(user, point, out)`, which reports an element (on a surface the
    platform hit-tests), a surface for the core to hit-test (with the point in
    that surface's coordinates), or nothing
  - scroll offsets for native scroll containers (get and set, keyed by element
    ID) and the native scrollbar gutter
  - the cursor
  - window actions such as fullscreen
- **Pointer positions reach the core in root surface coordinates**, the space
  the geometry context uses in every pass. Only the platform can map a point
  into an embedded surface, so it does that during hit testing.
- **Hit testing has two levels.** The platform picks the surface, and the
  surface's owner picks the element. The platform finds the surface (in the
  browser, `document.elementFromPoint` returns a DOM hit node or a
  `<canvas>`). If the surface uses platform hit testing, that's the element.
  Otherwise, the core's hit tester resolves the point within the surface's
  subtree in surface-local coordinates, skipping any scope whose resolved
  clip misses the point. That's safe because a scope's clip contains its
  descendants' clips, which relies on overlays not being descendants of the
  scopes they're opened in. Without `hit_test`, the core does both levels
  itself from the resolved placements.

### The update loop

- **Producing elements and draw commands in one pass is a scheduling
  decision, and it's the same on every platform** (`finalize_update`):
  1. Build the display list, assuming the hot element hasn't changed.
  2. Sync the platform (if the list includes what its `sync_flags` ask for).
  3. Hit-test at the last known pointer position.
  4. If the hot element changed, update it and build again.
- **On the DOM, the confirm step is needed for correctness.** JavaScript runs
  to completion, so the hot element can't change mid-frame, but the browser
  doesn't recompute hover synchronously after DOM mutations. When content
  moves under a still pointer, it reports the change asynchronously (Chrome,
  Firefox) or not until the pointer moves (some Safari versions), so hover
  would be wrong for at least a frame. `elementFromPoint` is synchronous: it
  forces layout (which would happen before the next paint anyway) and
  hit-tests the way the browser really would, so a correct
  guess costs almost nothing, and a wrong one costs a second output pass and
  a small diff.
- **Before each input event, the core builds an elements-only list**, so hit
  testing reflects what earlier events changed.

### Pointer capture and focus

- A drag starting in a GPU surface captures the pointer on its native object
  (`setPointerCapture` in the browser). Leaving a surface without capture
  clears the hot element within it.
- A GPU surface should be a single tab stop. The core manages focus within
  it, and tabbing past the last focusable widget should return focus to the
  platform's tab order. The hand-off isn't implemented, and the web host keeps
  keyboard focus on the mount root.
- On GPU surfaces, text input, IME and accessibility are emulated by the core
  and more limited. That's acceptable for visualization displays, but it
  should be documented.

### The web backend

- **One driver implements both the platform and the DOM renderer.** Paint
  nodes, hit nodes and scroll containers hang off the same mapping from scopes
  to DOM containers, so separate modules would share private state or build
  the mapping twice. Syncing and rendering may come in either order, so the
  driver applies a list from whichever call sees it first.
- **It's split in two.** `alia_dom_driver` (`drivers/platforms/dom`) is
  platform-neutral: it reconciles a retained node tree against the native
  root surface, emits mutation ops and can be tested natively against a fake
  DOM. The web DOM host (`drivers/platforms/web`) applies the ops to the real
  DOM, hit-tests with `elementFromPoint`, forwards input and draws GPU
  surfaces into their canvases.
- **GPU surfaces become `<canvas>` elements in the DOM tree.** The browser
  positions, clips, scrolls and composites them, so scrolling a list with
  canvases doesn't redraw them. The platform manages canvases as it likes
  (e.g., only for visible surfaces). Wheel input over a canvas goes to the
  core, and elsewhere the browser scrolls natively.
- **WebGPU is to be the primary web GPU renderer** (not started, see
  "Migration"). One `GPUDevice` renders to any
  number of canvas contexts, sharing pipelines, atlases and material
  resources, which fits "the renderer owns a device, surfaces are targets".
  It could also run natively through Dawn or wgpu (`webgpu.h`), and WGSL would
  be one more format for the tagged-blob shader registration.
- **WebGL2 is an optional fallback** (no `navigator.gpu` or adapter, or the
  application wants WebGL). It's what exists today: the web DOM host renders
  each GPU surface with the GL renderer on one shared hidden WebGL2 canvas and
  copies the result into the surface's canvas. That avoids the browser's cap on
  live contexts and shares resources, at the cost of one copy per surface per
  frame. As of late 2026, WebGPU ships in Chromium (Windows, macOS, ChromeOS,
  recent Android), Safari 26, and Firefox on Windows and Apple-silicon macOS,
  but not yet in stable Linux Chromium or Firefox builds. That gap is the main
  reason to keep WebGL2.
- **Pure DOM pages need no GPU.**

## Contracts

- Elements-only and full output passes produce identical scopes and elements,
  as a consequence of the frame rule (tested directly).
- A scope's clip contains the clips of all its descendants.
- Overlays are never descendants of clip or scroll scopes.
- The deactivation log isn't a complete record of what's gone. Content can
  disappear without its block being deactivated (e.g., a widget stops drawing
  one of its primitives), so consumers still need a general reconciliation
  path. The log is bounded and evicts its oldest entries when full, so a kind
  of display list that isn't built for a long time can miss entries, as can a
  consumer that skips a display list.

## Rejected

- **"Scene"** as a name for the UI's output. Alia is meant for visualization,
  and "scene" belongs to the content applications build.
- **Presenters and "presentation"** (from the first DOM backend). A presenter
  combined two
  unrelated jobs, rendering DOM nodes and delegating interaction to the
  browser, which are now the renderer and the platform.

## Proposals

### Custom hit testing within an element

- **An element would carry an optional hit test callback** (a function
  pointer and a `void*`). Its box is a coarse bound, and inside it the core
  calls the callback, which returns a part number or a miss. Element parts
  already let each chart point be its own element, but one box per point doesn't
  scale to thousands of points or express "nearest point" semantics. The
  motivating case is a point set with a hit radius, where the part is the
  nearest point's index.
- **Misses fall through** to whatever is beneath the element (e.g., the panel
  behind a plot). Today, box containment is the whole answer, so this is the
  main change to the hit tester.
- **The core resolves the part on every platform.** On the DOM, the element
  needs one hit node, `elementFromPoint` returns it, and the core resolves the
  part, as for surfaces it hit-tests itself. The callback is always invoked
  in the core's process, so it never crosses a platform boundary.
- **The data lives in application memory**, where a chart's data usually is
  anyway, since copying thousands of points into the display list each pass
  would defeat the purpose. Hit testing runs in `finalize_update`, after the
  emitting pass, so the data must stay valid until the next list replaces
  this one.
- **Callbacks carry an optional debug name** (e.g., "nearest point"), so the
  inspector can show what an element's hit test does (see
  [inspection.md](inspection.md)).
- Common cases like point sets and polylines would be stock callbacks, not
  kinds of elements.

## Deferred

Expected to matter eventually:

- **DOM overlays inside GPU surfaces** - If native widgets (e.g., a native
  text input) are needed within a canvas, they should be DOM overlays nested
  in the GPU surface and positioned by the platform over the canvas. This
  lifts the one-way nesting rule.
- **Accessibility** - which fields elements should carry, and how GPU
  surfaces expose accessibility at all
- **Virtualization** - how the platform's surface management (e.g., only
  creating canvases for visible surfaces) interacts with Alia's
  virtualization
- **Declared bounds for culling** - Only clip and scroll scopes let the hit
  tester skip a subtree today. A component (e.g., a panel) could open a scope
  declaring a box with no effect on clipping or painting, promising that its
  whole subtree (except overlays, which aren't in it) is inside. Hit testing
  and GPU renderers could then skip the subtree when the box misses the point
  or the visible area. The box needn't be tight, since spacing usually covers
  things like focus rings. Culling during traversal (on the roadmap) needs the
  same promise, so one declaration could serve both.

## Migration

Steps 1 through 7 (display list lifetime, renaming, unified scroll scopes,
batching in renderers, the platform interface, `hit_test` with the confirm
step, and multiple surfaces) are done.

8. **Add a WebGPU renderer.** Not started.

## Testing

`tests/core/impl/ui/display/test_display_list.cpp` and
`tests/drivers/platforms/dom/test_driver.cpp` cover:

- identical scopes and elements from elements-only and full output passes
- hit testing of elements under translations and clips in scroll containers,
  with and without native scrolling
- nested scroll containers restoring their state
- readability of a display list after idle memory release
- surface-local coordinates round-tripping through input and hit testing
- overlays escaping clips and scroll containers and belonging to their
  surface's scope
- content interrupted by a child scope forming separate runs
- the confirm step finding the hot element within one update
- minimal DOM reconciliation ops for common changes (insertions, removals,
  reordering)

Display lists are plain data, so most of these run headlessly. So can
application tests: a test (or an AI agent writing one) can build a display
list, query its elements, inject events and assert on the results,
deterministically and without a browser or GPU.

## Open questions

- **Should the DOM renderer destroy deactivated blocks' nodes before the
  walk**, rather than when the walk reaches them? The deactivated ranges are
  exact now (entries are retracted on reactivation), so it's safe, and it
  would keep the walk free of special cases and give slow-path containers
  fewer stale children. It costs an index of nodes ordered by instance ID (one
  instance can own several nodes), maintained on every node creation and
  destruction. The current approach costs nothing unless a container's
  children change.
- **How should custom materials work on DOM surfaces?** Options: a
  DOM-specific material hook (also used by the built-in primitive material),
  lowering a material to primitives, or rendering it into a small canvas.
- **Should overlays be able to escape their surface?** A popup opened from a
  panel in a canvas might be better placed in the surrounding DOM surface (or
  a dedicated top-level overlay canvas) than clipped by the canvas.
- **How should overlays follow anchors inside native scroll containers?** An
  overlay's position is fixed when the list is built, and the DOM driver puts
  it in the surface's root container, so during native scrolling the anchor
  moves at once and the overlay catches up on the next update, visibly
  lagging in fast scrolling. (GPU surfaces emulate scrolling, so they stay in
  sync.) And since an overlay escapes its anchor's clip, a popup whose anchor
  scrolls out of view stays on screen, pinned to the surface edge by
  placement.
  - The likely direction is letting the platform position overlays when it
    can. The `OVERLAY` scope would carry the anchor box, the overlay's size and
    a placement policy (what `alia_popup_place` takes now) in a detail
    record. The DOM driver
    would put an invisible anchor node at the anchor box inside the scroll
    container and position the overlay's container with CSS anchor
    positioning, which can also hide it when the anchor isn't visible. GPU
    surfaces and browsers without anchor positioning would keep the current
    behavior.
  - The overlay would then be a box rather than a mode, so its content should
    start at `(0, 0)` within it instead of keeping the enclosing local
    coordinates (required on the DOM anyway, since the platform decides where
    the container goes). The API would become something like
    `alia_geometry_push_overlay(ctx, anchor, size, policy)`, with `anchor` in
    enclosing local coordinates, and `popup` would mostly measure its content
    and make that call.
  - The costs: placement implemented twice (and the two can disagree, e.g.,
    about flipping), the top layer taking Z order out of Alia's hands, and
    recent browser support. Simpler widget-level policies, such as dismissing
    on scroll or hiding a popup once its anchor is clipped. It's worth seeing
    how noticeable the lag is before choosing.
