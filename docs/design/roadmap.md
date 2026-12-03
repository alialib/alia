# Roadmap

This document collects plans, TODO items and open questions. The policies
behind them are described in [principles.md](principles.md). Items are
grouped by area, not ordered by priority, except where noted.

## Kernel

- Add substrate identity validation for development and test builds. Each usage
  is tagged with a signature (type tag, size/alignment, call site) and checked
  on reuse. Mismatches produce errors that name both requesters.
- Consider collecting inactive blocks through the substrate's deactivation
  log. Since reactivation retracts entries, the live entries are exactly the
  inactive blocks, ordered by when they went inactive (i.e., an LRU ranking),
  so a collector could simply be another reader of the log. The log's cap
  would then become a memory budget for inactive blocks: when the log is full,
  the oldest blocks are collected rather than their entries being evicted.
  This would need:
  - a reference from each entry to whatever owns the block (its anchor or key
    entry), so that the collector can release it
  - a way to mark entries for blocks that were destroyed outright, since
    display list readers still need those entries but their owner references
    would be dangling
  - trimming that follows the collector's cursor as well as the display list
    cursors
  - for age-based policies (e.g., "inactive for N refreshes"), a timestamp in
    each entry (which would fit in the entry's existing padding)
- Make the memory pool caps configurable. Currently, each pool's cap comes from
  a compile-time default based on its kind (`ALIA_MEMORY_DEFAULT_VM_CAP`,
  `ALIA_MEMORY_DEFAULT_HEAP_CAP` and `ALIA_MEMORY_DEFAULT_GENERAL_CAP` in
  `base/memory.h`: 64 MB, 1 MB and 64 MB). Since the cap determines how much
  address space a pool reserves, applications may need to change it (e.g.,
  smaller on wasm, larger for very large UIs). This has to be known before
  pools are first used, so it's a natural fit for `alia_memory_ops`, which is
  already passed at initialization. (This is currently the only real
  candidate for an initialization option, so it doesn't justify a separate
  options struct for UI system initialization yet.)
- Make the substrate the only source of instance IDs. Remove
  `alia_kernel_instance_ids` from the ABI (keeping the pool as an internal
  building block), add substrate-level allocation and release for IDs that
  are needed outside of any traversal (with release recorded in the
  deactivation log), and update the comment in `abi/kernel/instance_ids.h`
  about allocating outside a pass. See "The substrate owns instance ID
  lifetimes" in [ids_and_routing.md](ids_and_routing.md).
- Add the planned substrate features listed in [substrate.md](substrate.md):
  offline cleanup, external retention of inactive blocks and inline blocks.
- Precompute block specs for release builds by recording them in an
  instrumented run and injecting them into the source as constants, so that
  discovery only happens in development builds and at uncovered sites. The
  main open questions are how to give sites stable names (especially in the
  C++ API) and how to guard against stale constants. See "Build-time block
  specs" in [substrate.md](substrate.md).
- Restrict substrate lifecycle decisions (stamping key table entries,
  sweeping, deactivating anchors) to refresh passes, and stamp with a counter
  that advances on every refresh pass. `if_block` currently deactivates on
  every pass. See "Only refresh passes make lifecycle decisions" in
  [substrate.md](substrate.md).
- Deactivate key table entries that a refresh pass doesn't see (when they
  aren't destroyed), and decide on the set of key table policies (see "Key
  table policies" in [substrate.md](substrate.md)).
- Report memoization directly within a key scope in development builds.
- Rename `ALIA_SUBSTRATE_CLEAR_CACHE` to `ALIA_SUBSTRATE_DEACTIVATE`.
- Traverse content nested within a discovering block in a shadow mode (scratch
  memory, no instance IDs) instead of building it for real and destroying it.
  Before that, write a test for the suspected leak of known-spec blocks under
  anchors that are used during discovery. See "Shadow discovery" and
  "Suspected leak in discovery" in [substrate.md](substrate.md).
- Add tests that verify that a UI in a steady state doesn't allocate (e.g., by
  instrumenting the memory system or hooking the global allocator).
- Update the header comment in `abi/kernel/ids.h` to describe the `alia_id_*`
  family as structured IDs (see "Naming in code" in
  [ids_and_routing.md](ids_and_routing.md)), and name parameters and fields
  that hold structured IDs by their role (e.g., `key`, `value_id`, `path`).
- Clean up IDs. Rework ID capture to use the normal bump allocator (which
  should be able to operate independently of an arena), and clean up the size
  determination logic.
- Incorporate services into the system (see "System composition" in
  [glossary.md](glossary.md)).
- Design a bidirectional string signal API.
- Make sure that outstanding asynchronous requests are handled safely if the
  system is destroyed before they complete.
- Revisit "deflicker" (holding a signal's previous value while a new one is
  pending). It should also introduce artificial delays after the original
  delay where necessary to avoid flickering.
- Add an API for choosing the lifetime of state (transient, instance lifetime
  or persistent). Persistent state (in memory or external) is proposed in
  [state.md](state.md), and validation is an open question in
  [validation.md](validation.md).

## Frames and asynchronous work

Passes often request asynchronous work whose results the frame would ideally
include: web fonts, images, measurements, and computations that are
expected to finish quickly. The policy is to favor a smooth UI where results
arrive gradually over one that stalls to stay consistent:

- Waiting is only ever an optimization. Anything that depends on pending work
  must have a fallback that's correct to show (e.g., a placeholder, stale
  data, or fallback metrics), and the frame must be able to go out without
  the result.
- Waits are bounded by the frame. Each frame has a deadline, and work that
  finishes within a few milliseconds of slack (something like 5 to 10 ms) can
  still make it into the frame. A frame never waits past its deadline for
  results, so the UI never freezes for more than a frame. (Holding the first
  frame for longer might be worth offering as an opt-in.)
- Completion invalidates only the stage that consumes the result, rather than
  always requiring a refresh:
  - refresh, for results that change structure or component state
  - layout, for results that change measurements (e.g., a font's metrics)
  - output, for results that change what's drawn but not where
  - render, for results that a renderer or engine can use directly (e.g., a
    freshly rasterized glyph or a decoded image), provided the display list
    refers to the resource by handle rather than including its contents - A
    renderer uses whatever is ready when it renders and requests another
    render (not a refresh) if something wasn't.

Within a frame, each stage would check whether work that it consumes is still
pending and whether the deadline leaves room to wait for it, and then either
wait briefly or fall back and move on. Pending work would be registered from
passes with a hint about whether it's worth waiting for, and completions
would wake the host the same way that input and timers do. Before this can
work, two things need to change:

- Building and presenting have to be separate steps. Currently, the platform
  is synchronized inside `build_display_list`, so for the DOM, building a
  display list is the same as presenting it.
- Layout has to be a stage that can be invalidated on its own, which is part
  of the plan to separate layout emission from the refresh pass. This means
  that layout has to own (or keep alive) the inputs that it measures, like
  prepared text blocks, which are currently only rebuilt on refresh because
  layout nodes borrow them.

## Component traversal optimizations

- Implement targeted routing.
- Add dirty tracking through the routing table: dirty bits in routing table
  entries, marked by route ID and instance ID and propagated through parent
  links. Replace the system-wide dirty flag (except for external state
  changes) and remove the unused `component_container` remnant in
  `kernel/flow/traversal.h`. (See "Dirty tracking" in
  [passes_and_effects.md](passes_and_effects.md).)
- Add memoization (skipping subtrees whose inputs haven't changed and that
  aren't dirty). Memoized components are always routing nodes.
- Investigate direct invocation of demarcated subcomponents, which would
  allow a nested component to be invoked (for an event or a refresh) without
  invoking its ancestors. (See "Direct invocation" in
  [passes_and_effects.md](passes_and_effects.md).)
- Add culling (skipping subtrees that aren't relevant to the current event).
- Add virtualization for large collections, in stages: output culling,
  fixed-size virtual lists, variable-size virtual lists (with scroll anchors,
  a size cache and layout assumptions) and virtual grids. (See "Staging" in
  [virtualization.md](virtualization.md).)

The routing design is in [ids_and_routing.md](ids_and_routing.md), and the
plans for memoization are under "What reruns when" in
[passes_and_effects.md](passes_and_effects.md).

## Input and focus

- Reinstate the pointer-related steps of the update loop (hot tracking,
  cursor resolution with capture priority, tooltips, pointer gain and loss
  notifications). See [passes_and_effects.md](passes_and_effects.md).
- Sort out focus navigation shortcuts (Tab and Shift+Tab advancing and
  regressing focus) and how focus is rendered.
- Refactor the "standard" keyboard shortcuts into a general utility that works
  on normal events.
- Unify pointer events across device types (mouse, touch, pen).
- Sort out event dispatch, targeting and IDs, and clean up `events.hpp`.
- Rework event classification as described under "Pass types and event
  properties" in [passes_and_effects.md](passes_and_effects.md): replace event
  categories with pass types (a few bits of each event type's code), plus
  per-event-type property bits (e.g., whether an event may post effects), with
  the kernel and the UI layer each defining their own properties. Settle the
  encoding after layout is separated from refresh. Also decide what
  `FOCUS_RECOVERY` is (or remove it, since it's unused).

## Layout

The layout model and its planned work are described in [layout.md](layout.md).

- Separate layout emission from the refresh pass, making layout its own
  pipeline stage (with its own pipeline event) that can be invalidated
  independently. This is also a prerequisite for the frame deadline work
  described under "Frames and asynchronous work". As part of this, work out
  how skipped scopes skip their placements (see "Skipping and placement
  structure" in [layout.md](layout.md)), which routing, memoized components,
  direct invocation and virtualization all depend on.
- Implement layout assumptions, which let components assume layout results
  during refresh and have layout resolution verify them (triggering another
  refresh if they fail). Responsive containers and virtualization depend on
  this. Include hysteresis, cycle detection and an iteration cap. (See "Layout
  assumptions" in [layout.md](layout.md).)
- Measure how often layout wrapper nodes occur in realistic UIs and what it
  would cost to fold the common ones into ordinary nodes. (See "Wrapper
  frequency" in [layout.md](layout.md).)
- Discuss offering `scoped_` RAII forms of containers in C++ alongside the
  lambda forms. (See "Scoping" in [cpp_api.md](cpp_api.md).)

## Styling and visual effects

The theme system derives colors in stages: seed colors, then a palette, then
swatches, then per-widget colors. The application should be able to intervene
at any stage, override individual colors, and feed the result back in. Much of
this exists (style seeds, palette generation, color programs and the style
catalog). Remaining items:

- Cache the output of color programs.
- Exercise the color program system more, and build better debugging tools for
  it. (The accent lightness slider in the gallery is worth revisiting with
  those tools.)
- Add support for OKHSL hybrid programs.
- Have palettes store more of their basis (e.g., the OKLCH page color and a
  light/dark flag).
- Prototype gradient effects (linear, radial, conic, repeating and angled).
- Prototype background effects (glow, color, gradients, graph paper, geometric
  patterns, and blurring the content behind a surface).
- Prototype MSDF text effects (thickness bias, outlines, and glows or shadows,
  which may require multiple atlases).
- Experiment with SVG rendering.

## Animation

The current system (`alia/abi/kernel/animation.h`) already follows most of
the intended design:

- Components opt in explicitly. Each animated component keeps a few bits of
  component-local state (an `alia_bitref`) that record whether it has an
  active animation, so it only queries animation state when one is running.
- Active animation state lives in side tables (one for transitions and one for
  flares) keyed by an animation ID, which is derived from the address of the
  component's bits. An entry is removed when its owner queries it after the
  animation ends.
- Animations are computed wherever they're queried, which is typically the
  output pass, and querying an active animation requests another frame.
- Transitions follow cubic Bezier curves (`alia_animated_transition`), and
  there are interpolators for floats and colors. Flares are short-lived
  events that fire and fade. Smoothers (`alia_float_smoother`) animate
  continuous values without a side table, since their state is stored
  entirely by the component.

Remaining work and possible generalizations, for when they're needed:

- Entries for components that are destroyed in the middle of an animation are
  never removed, since their owners never query them again. (Entries for
  deactivated components linger until the components are reactivated.)
  Tables should be purged (e.g., during idle time, or through the
  deactivation log), and could be compacted as well.
- Animation IDs could be derived from element IDs (or shared IDs supplied by
  the application) rather than from addresses, which would make them stable
  across reallocation and usable across components (see "moves between
  containers" below).
- Table entries could share a generic header (start time, duration,
  expiration), and components could keep a pointer to their own entry.
- Custom animation types could supply their own payload and update function,
  so that the animation system doesn't prescribe interpolation.
- The side tables are `std::unordered_map`s and should be replaced with
  something that uses the memory system.
- Animating layout changes isn't a feature of the layout engine. Movement is
  either visual-only (drawn at an interpolated box in the output pass) or
  layout-affecting (refresh-level animation of an input to layout). See
  "Animating layout changes" in [layout.md](layout.md). Open problems:
  - **coordinate frames** - Boxes are relative to their parents, so if a
    parent and a child both move, comparing the child's local boxes misses
    (or compounds) the parent's motion. Comparing in surface space fixes that,
    but then nested animations would fight each other.
  - **moves between containers** - An item that moves from one container to
    another (or a "shared element" transition) needs its previous box to be
    found under an identity that outlives its source block, which suggests a
    side table keyed by an application-supplied ID.
  - **exit animations** - Content that has been removed has to stay alive and
    drawable while it animates out. See "External retention" in
    [substrate.md](substrate.md).

## UI library

- Finish the dropdown prototype.
- Add tabs and bordered buttons.
- Make panels real containers.
- Improve scrollbar styling.
- Look up the checkbox glyph once rather than every frame.
- Consider a checkbox on a transparent background (which would essentially be
  an inverted icon).
- Revisit how the disabled state of a checkbox's empty fill is derived. (It's
  currently forced to `alia_color_op_none` because fading it toward the page
  color would paint a wash.)
- Clean up the code for palette headers and generation, sliders, radio
  buttons, node expanders, checkboxes, scrolling, scrollbar rendering and
  color selection, the renderer op, the effects API and the shell.
- Add assertions for misuse (e.g., multiple children in a single-child
  wrapper).
- Investigate why the first-click flare is off (only on one laptop so far).
- Add a frame time overlay.
- Add icons for the web build and the desktop window.

## Assets

- Work out the asset story, including alternative loading strategies and a
  modular way for apps and demos to specify the assets they need.

## Display lists, surfaces, renderers and platforms

The design is described in [display_lists.md](display_lists.md). Most of
its migration plan has been implemented: display lists with surfaces,
renderers that do their own batching, the platform interface with per-surface
capabilities and platform hit testing, and GPU surfaces embedded in a DOM
surface on the web (drawn through a shared WebGL2 context). What remains:

- Add a WebGPU renderer, and keep the GL renderer as the WebGL2 fallback.
- Only redraw surfaces whose content changed. Currently, every surface is
  rendered on every frame.
- Hand keyboard focus between embedded GPU surfaces and the platform's tab
  order.
- Size the backing stores of web canvases for `devicePixelRatio`. (The web
  DOM host currently renders at 96 DPI.)
- Improve text on DOM surfaces. The DOM text engine (`alia_dom_text_engine`)
  measures with the browser's canvas text API (through
  `alia_web_text_measurer`) and emits text runs, which the DOM driver turns
  into text nodes and the web DOM host renders as spans. The host gets each
  typeface's font from the engine, so text is always rendered in the font that
  it was measured with. Remaining issues:
  - It only supports left-to-right text, and it only breaks text at spaces
    and newlines. Proper segmentation (e.g., `Intl.Segmenter`) and
    bidirectional text are still needed.
  - Every word becomes its own text node. This is a tradeoff rather than a
    clear flaw. Since a word's draw part doesn't depend on where the text
    wraps, rewrapping (e.g., while resizing) only moves nodes, whereas runs
    for whole lines would change content (and come and go) whenever the
    wrapping changes. On the other hand, separately positioned words probably
    defeat find-in-page for phrases, and screen readers may treat each word
    as a separate item. Those are the reasons to revisit this, either with a
    node per paragraph (with explicit line breaks where Alia wraps) or by
    providing the text to the browser some other way (e.g., through
    accessibility attributes).
  - The canvas reports font bounding box metrics in whole pixels, while CSS
    lays text out with the unrounded metrics, so baselines can be off by a
    fraction of a pixel.
  - Text inside GPU surfaces embedded in a DOM surface needs a separate
    (MSDF) engine and default font for GPU surfaces.
- Add elements with bulk geometry (e.g., a point set with a hit radius, where
  the element's part number is the index of the point that was hit). Element
  parts already let each data point of a chart be its own element, but one box
  per point doesn't scale to thousands of points, and boxes can't express
  "nearest point" semantics. The core would resolve the part itself, so on the
  DOM, a whole plot area would only need a single hit node.
- Consider having the DOM renderer destroy the nodes of deactivated blocks
  before the walk, rather than dropping them when the walk reaches them.
  Since the deactivated ranges in a display list are now exact (entries are
  retracted when a block is reactivated), this is safe, and it would keep the
  walk free of special cases and give slow-path containers fewer stale
  children to reconcile. The cost is an index of nodes ordered by instance ID
  (since one instance can own several nodes), which would have to be
  maintained on every node creation and destruction. The current approach
  costs nothing unless a container's children change.

Related items:

- Warn in development builds when a renderer skips commands for a material it
  doesn't support.
- Document draw targets as part of the drawing contract rather than as one
  material among many, since target ordering already treats them specially.
- Reserve accessibility fields (role, label, state, relationships) in elements
  while the display list format is still in flux.

## The shell on the web

The shell lets apps be written once and behave like web apps everywhere. On
the web, it should run on the DOM host (with a native root surface), and
"WebGL mode" should simply mean that the shell wraps the app's content in a
GPU surface that fills the root. That makes the choice between the two a
shell setting that can even be switched live (and should preserve widget
state if the surface's identity doesn't change). The canvas-only web host can
then be retired. Getting there involves:

- Stock fonts in the shell, e.g., sans regular and bold, maybe monospace, and
  icons. The core only has one active font (which resets to the default when
  content enters a surface of a different kind), so the shell's theme would
  hold a variant of each stock font for each kind of surface, and widgets
  would pick the one for the current kind. The shell would also register the
  standard icons (e.g., `ALIA_STANDARD_ICON_CHECK`) for both kinds. The asset
  builder already writes a web font for each font in the manifests, with the
  same glyphs as the MSDF atlas and its variable axes pinned to the same
  values (since browsers can't apply most axes to canvas text, which is what
  DOM text is measured with). The DOM variants would load those files (through
  `alia_dom_font::src`), so text and icons look the same everywhere. The icon
  font would use `ALIA_DOM_FONT_DISPLAY_BLOCK`.
  - The web fonts are TTF files. WOFF2 would make them smaller still, but it
    requires another library (and Brotli).
- Deferring to the browser. Much of what the shell does on desktop (zoom,
  scrolling, touch panning, text selection) imitates the browser, so on the
  web the browser should just do it. What remains is input within GPU
  surfaces (which Alia already handles) and keeping canvases sharp when the
  device pixel ratio changes (see the `devicePixelRatio` item above).
- (low priority) A "primary" hint for GPU surfaces that are large and
  long-lived, like the root surface in WebGL mode, or a big canvas next to a
  control panel. Currently, every GPU surface is rendered in a single shared
  WebGL context (since browsers cap the number of live contexts) and then
  copied into its own canvas, which costs a full copy per frame for a large
  surface. Rather than giving the primary surface its own context (which
  would require the GL renderer to duplicate its resources per context), the
  host could use the primary surface's canvas as the shared context's canvas:
  it would render the other surfaces there first and copy them out, and then
  render the primary surface in place. Only one surface could be primary at a
  time. The shell would set the hint on its root surface in WebGL mode.

## Accessibility and text

- Prototype accessibility through the web platform. If elements carry
  semantic information, the platform can emit ARIA attributes for DOM
  surfaces, and the browser's screen reader does the rest.
- Prototype complex text (shaping, bidirectional text, IME) through the text
  engine interface, e.g. with a HarfBuzz/ICU engine or a platform engine
  (DirectWrite or CoreText).
- Keep the text engine interface general enough for a wide range of engines:
  very fast fixed-width ASCII engines, MSDF engines, and fully capable
  HarfBuzz/FreeType engines that rely heavily on caching or asynchronous work.
  Engines should be told about text in advance of needing results, and
  notified when a relevant pass begins (so that they can collect results).
  Beyond measurement and drawing, the interface needs splitting text at a
  width, hit testing (position to character index), caret positions and
  selection bounds.
- Cache text layout and draw commands.
- Test text with newlines.
- Improve the C++ API for fonts and text colors (e.g., palette indices).
- Find out why text scales differently from other geometry when moving
  between monitors. (Is the DPI scale applied twice?)

## Tooling

- Build a crude inspector early, even if it's only a text dump of the
  display list and the substrate tree. Anything it can't explain cleanly is a sign that the
  model isn't clean yet.
- Grow that into a live inspector that shows the substrate graph,
  display list scopes, draw batches and per-pass timings alongside the running
  application. This is the flagship demo for the "abstract machine" pitch.
- Support clicking on a widget to see its resolved style and how it was
  resolved (style provenance). User-written widgets should be able to opt in
  to this, likely through the style system.
- Generate a machine-readable (e.g., JSON) description of the C ABI from the
  headers. This can drive binding generators, documentation, the inspector's
  type knowledge, and the context given to AI systems.
- Expose an inspection and event injection interface that agents can call
  directly, for headless UI testing.
- Add memory introspection. Pools will need labels and some form of grouping
  before a dump of them is readable. For example, the display system alone
  registers 17 pools (one per array for each of its two display list buffers,
  plus scratch space). The pools themselves aren't the problem, since each
  array has to grow independently. The likely shape is that a pool registers
  with a short label and an optional parent group (e.g.,
  "display/drawn/scopes"), and introspection walks the groups.
- Aim for a unified developer view. Alia naturally associates the component
  tree, code locations (and call stacks), layout, and the substrate's memory
  layout, so a developer should be able to open any of these views and follow
  a component across them. More specialized tools (state viewers, dataflow
  analysis, performance analysis, event logs and tracers) would integrate
  with those views.
- Build introspection on events sent into the UI, probably in two phases:
  discovery (enumerating what's available, one component at a time) and
  probing (retrieving details).
- Let application code hook into the tooling. For example, a state signal
  could provide a component for inspecting or editing its value, with
  defaults for common types.
- Support hot reloading (see [state.md](state.md)) and investigate live
  coding (e.g., Live++ or Cling).
- Add a `.natvis` file for debugging in Visual Studio.
- Try static analysis tools (e.g., clang-tidy).
- Build demos that double as tools: a theme designer (interactive previews of
  hues and lightness/chroma combinations, then fine tuning of elevation
  colors), layout demos (with parameter sliders, debug overlays and
  recalculation timings), a layout and layering inspector (e.g., a slice
  through the UI that separates its layers), a component gallery, a switch
  customizer, a draw command explorer, a viewer for very long Markdown
  documents, and a TODO app with arena-based data structures (with an "add a
  million entries" button).

## Testing and performance

- Improve test coverage.
- Flesh out the benchmarks and keep them separate from the tests.
- Consider grouping draw commands into array chunks.
- Test with more recent GCC and Clang versions.

## Bindings

- Audit the ABI against the hygiene rules in the principles document.
  Specifically:
  - Give every `static inline` function that has semantics (as opposed to
    trivial geometry helpers) an exported equivalent.
  - Move `ui/system/os_interface.hpp` and `ui/system/window_interface.hpp`
    out of the ABI tree or give them C equivalents.
- Write a first binding in Zig or Odin. Both consume C headers almost
  directly, so this is cheap, and it will reveal exactly where the ABI isn't
  really C.
- Write a binding for a garbage-collected language (C#, Python or JS) to test
  the handle-in-substrate pattern and the keyed identity mode.
- Review the friction encountered by the JS side of the web driver, since
  it's already a de facto binding.
- Define a language-neutral convention for component functions, e.g., a
  function and user data pair (like `alia_ui_controller`), possibly with debug
  information (a name, file and line) in development builds, and possibly a
  list form for containers.
- Check that `bool` is safe across the FFIs we care about, or switch to a
  fixed-width boolean type in the ABI.
- Consider the approach to versioning boilerplate described at
  https://thephd.dev/versioning-and-other-boilerplate for versioned structs in
  the ABI.

## Documentation

- Write the spec for the normative interfaces listed in the principles
  document, independent of the implementation.
- Document the cost model: machine-level costs first, then costs of built-in
  components expressed in machine terms.
- Include a "what reruns when" section in the spec.
- Pair widget galleries with cost information.
- Document the code organization and how to build.
- Implement examples of equivalent widgets in C and C++.
- Host the documentation with Alia itself, mixing DOM surfaces for prose (so
  that it's selectable and searchable) with GPU surfaces for examples and
  effects.
- Extract API documentation from the headers (e.g., with Tree-sitter), using
  natural prose with minimal conventions rather than `@tag` syntax.
- Ideas for the eventual user-facing documentation:
  - introductions from several perspectives (direct, immediate mode, React,
    object-oriented)
  - a tutorial that introduces one concept at a time, with each new function
    introduced to solve a concrete problem in the code
  - a conventions section (e.g., `on_` vs. `handler`, and the rules for context
    parameters)
  - flowcharts for choosing between signal types
  - links from each example to the documentation that explains it
  - efficiency considerations, testing, minimal integration, and real
    contribution guidelines

## Open questions

- How much should the identity scheme vary by language? Is the keyed path
  cheap enough to be the default for dynamic languages?
- What are the precise rerun semantics once targeted routing and direct
  invocation of subcomponents exist?
- How do custom materials work on DOM surfaces?
- Exactly which accessibility fields should elements carry, and how do GPU
  surfaces expose accessibility?
- The remaining display list questions are listed in
  [display_lists.md](display_lists.md).
- Other design documents have their own open questions, notably
  [passes_and_effects.md](passes_and_effects.md) (the true pass structure),
  [ids_and_routing.md](ids_and_routing.md), [validation.md](validation.md)
  and [cpp_api.md](cpp_api.md).
