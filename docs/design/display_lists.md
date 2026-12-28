# Display Lists, Surfaces, Renderers and the Native Layer

Status: partially implemented. Display lists, surfaces, renderers, the
native interface, native hit testing with the confirm step, and GPU
surfaces inside a DOM surface on the web exist. The WebGPU renderer, custom
hit testing, per-surface redraw, the focus hand-off and everything else under
"Proposals" (including minimal redraw) don't.

This covers how UI output is built, rendered and handed to the native layer.
The policies behind it are in [principles.md](principles.md), and the remaining
work is tracked in [roadmap.md](roadmap.md).

Goals:

- Produce a pass's output once, as plain data that any renderer and native
  layer can consume.
- Let the native layer take over what it does better: native scrolling, hit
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
- **native layer** - the driver that integrates the UI system with the OS or
  the browser, which delivers input, composites surfaces and provides native
  capabilities (scrolling, hit testing, focus, text input) that a surface opts
  into - Note that "platform" on its own means the layer described in
  [platform.md](platform.md).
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
- **A native scroll container's scope says whether the native layer shows its
  own scrollbars** and, if so, their colors (resolved from the scrollbar style,
  as drawn ones would be). Otherwise, native scrollbars are hidden and the app
  draws its own.
- **Widget content may depend on the surface's capabilities** (e.g., a scroll
  view on a native-scrolling surface emits no scrollbars, and a text input on a
  surface with native text input emits a placeholder the native layer
  realizes). The frame rule keeps this from leaking further.

### Lifetime

- **The UI system keeps two display lists**: the latest drawn one and the
  latest elements-only one (built before each input event). Building an
  elements-only list doesn't invalidate the last drawn one. In the code and the
  names of memory pools, they're called `render` and `hit_test`, after what
  they're for.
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
  describe a scroll container to the native layer. Apps that want their own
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
  - a stable identity (an `alia_instance_id`), so the native layer can keep its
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
  the native layer stacks surfaces in tree order.
- **Each surface should be redrawn only when its content changes**, since
  rendering several surfaces every frame is wasteful. Not implemented, and
  every surface is rendered every frame. (See "Minimal redraw" under
  "Proposals" for how the core would know.)
- **Capabilities belong to a surface**, not the native layer: native scrolling
  (`ALIA_SURFACE_CAP_NATIVE_SCROLL`), native hit testing
  (`ALIA_SURFACE_CAP_NATIVE_HIT_TEST`), and later native focus and native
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

### The native layer

- **The native interface (`alia_native_ops`)** replaced
  `alia_presentation_ops` and `alia_host_window_ops`. (It was called
  `alia_platform_ops` until "platform" came to mean the layer described in
  [platform.md](platform.md).) It covers:
  - the root surface's kind and the capabilities of native surfaces
  - `sync(user, display_list)`, which brings the native layer up to date with a
    freshly built list so its hit testing reflects it - The native layer
    declares what a list must include for it to sync (`sync_flags`). One that
    only needs elements can sync with elements-only lists, letting the core
    confirm the element under the pointer without drawing. The DOM realizes
    elements and paint in one tree, so it only syncs with drawn lists, and it
    applies its nodes immediately so the browser's hit testing reflects them.
  - `hit_test(user, point, out)`, which reports an element (on a surface the
    native layer hit-tests), a surface for the core to hit-test (with the point
    in that surface's coordinates), or nothing
  - scroll offsets for native scroll containers (get and set, keyed by element
    ID) and the native scrollbar gutter
  - the cursor - The standard cursors (`ALIA_CURSORS` in
    `alia/abi/ui/input/constants.h`) are named for what they look like,
    so the pointing hand is `ALIA_CURSOR_HAND` rather than CSS's `pointer`,
    which could be read as the arrow or the pointing device.
  - window actions such as fullscreen
- **Pointer positions reach the core in root surface coordinates**, the space
  the geometry context uses in every pass. Only the native layer can map a
  point into an embedded surface, so it does that during hit testing.
- **Hit testing has two levels.** The native layer picks the surface, and the
  surface's owner picks the element. The native layer finds the surface (in the
  browser, `document.elementFromPoint` returns a DOM hit node or a
  `<canvas>`). If the surface uses native hit testing, that's the element.
  Otherwise, the core's hit tester resolves the point within the surface's
  subtree in surface-local coordinates, skipping any scope whose resolved
  clip misses the point. That's safe because a scope's clip contains its
  descendants' clips, which relies on overlays not being descendants of the
  scopes they're opened in. Without `hit_test`, the core does both levels
  itself from the resolved placements.

### The update loop

- **Producing elements and draw commands in one pass is a scheduling
  decision, and it's the same on every platform** (`finalize_update`):
  1. Build the display list, assuming the element under the pointer hasn't
     changed.
  2. Sync the native layer (if the list includes what its `sync_flags` ask
     for).
  3. Hit-test at the last known pointer position.
  4. If the element under the pointer changed, update it and build again.
- **On the DOM, the confirm step is needed for correctness.** JavaScript runs
  to completion, so what's under the pointer can't change mid-frame, but the
  browser doesn't recompute hover synchronously after DOM mutations. When
  content moves under a still pointer, it reports the change asynchronously
  (Chrome, Firefox) or not until the pointer moves (some Safari versions), so
  hover would be wrong for at least a frame. `elementFromPoint` is synchronous: it
  forces layout (which would happen before the next paint anyway) and
  hit-tests the way the browser really would, so a correct
  guess costs almost nothing, and a wrong one costs a second output pass and
  a small diff.
- **Before each input event, the core builds an elements-only list**, so hit
  testing reflects what earlier events changed.

### Pointer capture and focus

- A drag starting in a GPU surface captures the pointer on its native object
  (`setPointerCapture` in the browser). Leaving a surface without capture
  clears the element under the pointer within it.
- A GPU surface should be a single tab stop. The core manages focus within
  it, and tabbing past the last focusable widget should return focus to the
  native tab order. The hand-off isn't implemented, and the web host keeps
  keyboard focus on the mount root.
- On GPU surfaces, text input, IME and accessibility are emulated by the core
  and more limited. That's acceptable for visualization displays, but it
  should be documented.

### The web backend

- **One driver implements both the native layer and the DOM renderer.** Paint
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
- **Z order works as it does on a GPU surface, except that a scroll container
  is stacked as a unit.**
  - A clip container isn't a CSS stacking context, so clipped content is
    stacked among the nodes outside it. (That's why the host positions clip
    containers with `left` and `top` rather than a transform.)
  - A scroll container has to be a stacking context, since the browser draws
    its scrollbars at the container's own place in the order. It goes on the
    CONTENT plane of the layer that it was opened in, so it's above the boxes
    that its ancestors draw and below their accents. Its contents can't go
    under or over anything outside it on their own.
  - Within a layer, hit regions, scroll containers and GPU surfaces go above
    everything on the planes below ACCENT that's only drawn. This keeps hit
    regions above selectable text.
- **GPU surfaces become `<canvas>` elements in the DOM tree.** The browser
  positions, clips, scrolls and composites them, so scrolling a list with
  canvases doesn't redraw them. The native layer manages canvases as it likes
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
  browser, which are now the renderer and the native layer.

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

### Transform and opacity scopes

Direction agreed. To design.

- **Scopes can only clip and translate**, and a resolved scope is an origin
  and a clip box. There's no scale or rotation and no way to fade a subtree
  as a whole.
- **A `TRANSFORM` scope would apply an affine transform to its descendants**,
  and a resolved scope would hold a transform rather than an origin. It's
  needed for panning and zooming a canvas that has widgets in it, for moving
  or scaling a subtree while its layout animates (see "Animating layout
  changes" in [layout.md](layout.md), where each component has to draw itself
  offset today), and it maps onto CSS transforms on the DOM.
- **An opacity scope would fade its content as a group**, for exit and
  entrance animations. On a GPU surface, that generally means drawing the
  group into a draw target first.
- **Hit testing maps the point back through the transform.** The contract
  that a scope's clip contains its descendants' clips has to be restated,
  since a clip under a rotation isn't a box in the surface's coordinates.
- **This is worth settling early**, since the format is normative and has
  three consumers (GPU renderers, the DOM driver and the hit tester) that
  assume translations.

### Retained fragments

Direction agreed. To design.

- **A skipped scope's draw commands and elements would be kept and spliced
  into the next display list**, so an output pass could skip component code
  the way refresh will (see "Skipping and placement structure" in
  [layout.md](layout.md)). Today, every update builds a full list, so
  memoization doesn't reduce the cost of output (see "Memoized components" in
  [passes_and_effects.md](passes_and_effects.md)).
- **The tree is defined only by the items**, so a kept run can already sit
  anywhere in the arrays. What's needed is storage that outlives one list and
  a way to know that a scope's output is still valid (its paint ID, dirty and
  animating bits, and whatever interaction state it read).
- **A kept fragment is also what an exit animation can draw.** A removed
  item's component can't run once its data is gone, but its last fragment can
  be drawn under a transform or opacity scope (see
  [animation.md](animation.md)).

### Minimal redraw

Direction agreed. To design.

A frame in which little changes (a spinner, a caret, a transition on one
button) costs a whole frame today. Querying an active animation marks the
whole UI dirty, so the host runs a refresh, layout resolution and an output
pass, and then every surface is rendered and presented. The work that could be
skipped is in layers, and each layer has its own mechanism:

| Work skipped | Mechanism | Status |
| ------------ | --------- | ------ |
| everything, while nothing changes | the state tracking mode and `alia_ui_needs_tick` | exists |
| refresh and layout, when only drawing changes | output-level animations ask for output, not a refresh (see [animation.md](animation.md)) | proposed |
| component code outside what changed | dirty tracking and retained fragments | proposed |
| all component code, when only the time changed | values that vary with time (below) | proposed |
| rendering surfaces that didn't change | per-surface redraw (see "Surfaces") | decided, not implemented |
| rendering the unchanged part of a surface | damage (below) | proposed |
| rasterizing unchanged content under content that changes | kept draw targets (below) | proposed |
| presenting unchanged pixels | left to the renderer and the host | - |

- **The upper rows come first.** For an ordinary UI, running the passes
  probably costs more than drawing the pixels. (That hasn't been measured.)
  The lower rows matter for large surfaces on integrated GPUs and phones.
- **On DOM surfaces, the browser already covers the lower rows.** The driver
  gives it minimal mutations, and it tracks its own damage and layers. Damage
  and kept draw targets are for GPU surfaces.
- **A discrete change isn't an animation.** A blinking caret changes twice a
  second, so a timer should drive it. With the upper rows in place, each blink
  costs one component's output.

#### Bounds on draw commands

- **A draw command's header would carry a box** (in its scope's frame) that
  contains everything the command paints, including what falls outside its
  layout box (shadows, glows and focus rings). The header has no geometry
  today, and only a command's material knows what its payload covers, so
  nothing else can cull a command or compute damage from it.
- **Whoever emits the command supplies the box.** A command that can't bound
  itself says so, and it counts as covering its scope's clip.
- **A development mode of a renderer could clip each command to its box**, so
  that an understated box shows up as drawing that's cut off.
- **A retained fragment's bounds would be the union of its commands' boxes.**
  This is the per-command counterpart of "Declared bounds for culling" under
  "Deferred", where a scope declares a box for its whole subtree.
- **It costs 16 bytes per command**, and it's best added along with the other
  changes to the format (see "Transform and opacity scopes").

#### Values that vary with time

- **A display list would be able to say how a value changes over time**, not
  only what it is now: a transition (from, to, curve, start and duration), a
  flare or a periodic value (for spinners and for a shader's time input). The
  renderer evaluates it for the time that it renders at. A frame in which only
  the time changed then needs no pass and no new display list.
- **On DOM surfaces, these would become CSS transitions and animations**
  wherever a property has one (colors, opacity and transforms). The browser
  then runs them without calling into Alia at all, which is the policy of
  deferring to the native layer, applied to time.
- **The display list says until when it varies** (a time, or indefinitely),
  and the system reports a needed render separately from a needed update (see
  "Frames that only render" in
  [passes_and_effects.md](passes_and_effects.md)).
- **Only values that affect painting can vary this way.** Layout can't, and
  neither can which commands exist. Geometry within a command can (e.g., the
  thumb of a switch).
- **Values that feed further computation are still queried**, as are
  smoothers (whose targets change from outside). Those cost an output pass
  per frame, as they do now. See "Animations evaluated at render time" in
  [animation.md](animation.md) for the component's side of this.
- **A display list becomes a function of time**, so a test can sample one at
  any time without running passes.

#### Damage

- **For each GPU surface, the core would report which part of it may differ
  from the last list that was rendered**, as a short list of boxes in the
  surface's coordinates. The boxes are merged beyond a small cap, and the
  report is "everything" when the core can't tell. An empty report means that
  the surface needn't be rendered at all, which is per-surface redraw.
- **It would come from retained fragments.** Each scope whose output was
  rebuilt contributes its old and new bounds, and a command with a value that
  varies with time contributes its box for as long as it varies. Nothing is
  compared.
- **Damage is advice, and using it is rendering policy** (like batching). A
  renderer may ignore it. One that uses it clips to the damage, skips the
  commands whose boxes miss it and, where the host allows, presents only that
  part. That requires the target to still hold the previous frame, which swap
  chains and canvases don't guarantee, so a renderer may have to draw into a
  texture that it keeps.
- **A material that samples its surroundings widens the damage** (e.g., a
  backdrop blur reads beyond its own box), so it has to declare how far it
  reaches.

#### Kept draw targets

- **A `TARGET` scope whose content didn't change needn't be drawn again**, if
  the renderer keeps its texture. Draw targets are already persistent
  (`alia_draw_target_use`). With retained fragments, the core knows when
  nothing under the scope was rebuilt and nothing in it varies with time, and
  it would report that for each target, as it reports damage.
- **This is the opt-in for content that's expensive to rasterize and sits
  under something that changes every frame**, e.g., a plot of thousands of
  spots under a playback cursor (`viz:r2`). The component chooses it by
  drawing the content into a target. Nothing is cached automatically.
- **A separate GPU surface isn't a substitute.** Only native surfaces can
  host GPU surfaces, and Z order doesn't cross surfaces, so nothing in the
  same GPU surface could be drawn over it.
- **Opacity scopes draw their groups into targets too**, so the two should
  share their machinery.

### Surfaces outside their parent's frame

To design. This generalizes "Should overlays be able to escape their
surface?" under "Open questions".

- **There's one root surface, and pointer positions reach the core in its
  coordinates.** So a menu or tooltip can't extend past its window, a panel
  can't be torn off into its own window, and a second window can't share
  state and identity with the first. (A second UI system gets a second
  window, but nothing is shared.)
- **Input would name a surface and a point within it**, and the native layer
  would be allowed to place a surface outside its parent's frame (e.g., as
  its own window). An overlay that escapes its surface is the same thing.

### Semantics for elements

To design.

- **An element is an ID, a box, a Z index and flags.** Nothing says what it
  is (a button, a checkbox), what it's called or what state it's in.
- **Elements would refer to a semantics record in a side array** (as scroll
  scopes refer to their details), holding a role, a label, state bits, a
  value and relationships. Elements without one pay for an index.
- **Accessibility is only one of its users.** The same record is needed to
  realize native widgets and ARIA attributes on DOM surfaces, to find things
  in headless tests ("the button labeled Save"), by agents that check their
  own work (see "Applications" in [roadmap.md](roadmap.md)) and by the
  inspector.
- **Every widget has to supply it**, including third-party ones, so it's
  expensive to add late. That's the reason to do it before the widget set
  grows, even though accessibility itself is deferred.

## Deferred

Expected to matter eventually:

- **DOM overlays inside GPU surfaces** - If native widgets (e.g., a native
  text input) are needed within a canvas, they should be DOM overlays nested
  in the GPU surface and positioned by the native layer over the canvas. This
  lifts the one-way nesting rule.
- **Accessibility** - how GPU surfaces expose accessibility at all (What
  elements carry is under "Semantics for elements".)
- **Virtualization** - how the native layer's surface management (e.g., only
  creating canvases for visible surfaces) interacts with Alia's
  virtualization
- **Declared bounds for culling** - Only clip and scroll scopes let the hit
  tester skip a subtree today. A component (e.g., a panel) could open a scope
  declaring a box with no effect on clipping or painting, promising that its
  whole subtree (except overlays, which aren't in it) is inside. Hit testing
  and GPU renderers could then skip the subtree when the box misses the point
  or the visible area. The box needn't be tight, since spacing usually covers
  things like focus rings. Culling during traversal (on the roadmap) needs the
  same promise, so one declaration could serve both. ("Bounds on draw
  commands" under "Minimal redraw" proposes a box for each command.)

## Migration

Steps 1 through 7 (display list lifetime, renaming, unified scroll scopes,
batching in renderers, the native interface, `hit_test` with the confirm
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
- the confirm step finding the element under the pointer within one update
- minimal DOM reconciliation ops for common changes (insertions, removals,
  reordering)

Display lists are plain data, so most of these run headlessly. So can
application tests: a test (or an AI agent writing one) can build a display
list, query its elements, inject events and assert on the results,
deterministically and without a browser or GPU.

## Open questions

- **How should a command mark a value as varying with time?** (See "Values
  that vary with time" under "Minimal redraw".)
  - Each material could define animated forms of its own payload. Every
    material, including custom ones, then has to implement evaluation.
  - The list could carry a side array of patches (a command, an offset into
    its payload, a value type and a trajectory), with a helper in the core
    that writes the current values into the payloads before a renderer reads
    them. Materials wouldn't change, and the helper would be optional, as the
    batching helper is. This is favored. It needs payloads that can be
    written after the list is built (or a patched copy), and the DOM driver
    has to recognize which patched fields map onto CSS properties.
- **Should hit testing follow values that vary with time?** Once the
  parameters of a transform scope can vary, elements under it move without a
  new elements-only list, so the hit tester would have to evaluate the list
  at the time of the hit. The alternative is to treat such a scope as
  changing structure, which costs an output pass per frame.
- **Where does damage come from before retained fragments exist?** A helper
  could compare commands by draw ID across lists, as the DOM driver's
  reconciliation does, at a cost that grows with the size of the list. It may
  not be worth building if fragments come first.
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
  a dedicated top-level overlay canvas) than clipped by the canvas. (See
  "Surfaces outside their parent's frame" under "Proposals".)
- **How should overlays follow anchors inside native scroll containers?** An
  overlay's position is fixed when the list is built, and the DOM driver puts
  it in the surface's root container, so during native scrolling the anchor
  moves at once and the overlay catches up on the next update, visibly
  lagging in fast scrolling. (GPU surfaces emulate scrolling, so they stay in
  sync.) And since an overlay escapes its anchor's clip, a popup whose anchor
  scrolls out of view stays on screen, pinned to the surface edge by
  placement.
  - The likely direction is letting the native layer position overlays when it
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
    coordinates (required on the DOM anyway, since the native layer decides
    where the container goes). The API would become something like
    `alia_geometry_push_overlay(ctx, anchor, size, policy)`, with `anchor` in
    enclosing local coordinates, and `popup` would mostly measure its content
    and make that call.
  - The costs: placement implemented twice (and the two can disagree, e.g.,
    about flipping), the top layer taking Z order out of Alia's hands, and
    recent browser support. Simpler widget-level policies, such as dismissing
    on scroll or hiding a popup once its anchor is clipped. It's worth seeing
    how noticeable the lag is before choosing.
