# Roadmap

This document is the single list of planned work for Alia. The policies
behind it are described in [principles.md](principles.md), and the designs
that it refers to are in the other design documents.

## How to use this document

Every work item is a checkbox. An item can have nested checkboxes as subtasks.
Check off an item (`- [x]`) in the same change that completes it, so that Git
history records when it was done. An item with subtasks is done when all of
its subtasks are. If a change uncovers new work, add it in the same change.

Each item ends with tags in square brackets that say why it's on the list:

- **a target** (e.g., `[demo:sandbox]`) - The item is on the critical path to
  that target. Targets are defined under "Projects and targets" below. An
  item can serve several targets (e.g., `[demo:sandbox, art:r1]`).
- **`[cleanup]`** - The item is non-blocking cleanup.
- **`[probe]`** - The item explores new functionality. Probes can be
  open-ended (e.g., "IME"). When working on one, write down what that round of
  work is meant to learn, and record what was learned in the item or in a
  design document.

Subtasks inherit their parent's tags unless they have their own.

Each item also has a triage state:

- **untriaged** - the default (no marker)
- **`{atomic}`** - straightforward and ready to do
- **`{discuss}`** - needs discussion (or a decision) before it can be done -
  Once it's decided, record the decision in the relevant design document.
- **broken down** - The item has subtasks. This needs no marker.

To see progress for each target, run `python scripts/roadmap.py`. Run it with
a target (e.g., `python scripts/roadmap.py art:r1`) to list that target's open
items, or with `--help` for other views.

Design documents also have their own open questions, which aren't repeated
here.

## Current focus

`demo:sandbox`, then `art:r1`

## Projects and targets

Three motivating projects drive the critical path. Each has targets: numbered
releases (`r1`, `r2`, ...) when they're sequential, and names when they're
independent. Within each project, targets are listed in roughly the intended
order.

### `demo` - demonstrations of the architecture

A family of small demos, each deployed to the web with its source shown
alongside it and with enough inspection to make its point. Explaining concepts
like "an abstract machine" or "a cost model" doesn't land on its own, so each
architectural feature is considered done when a demo shows it working. (See
[inspection.md](inspection.md).)

- `demo:sandbox` - one hand-written example that builds from a single source
  and runs natively on the desktop and on the web through the DOM host,
  deployed publicly, with its source shown alongside it and the most basic
  tooling (e.g., a text dump of the code tree) - This is the platform that the
  other demos (and `art`) build on.
- `demo:renderer-switch` - the same UI switched live between DOM and GPU
  rendering, with its state preserved
- `demo:inspector` - the inspector's code tree, with its structure view,
  introduced with a small example (e.g., a settings panel with a collapsible
  section, a few toggles and a short list)
- `demo:abi-calls` - the C ABI calls made by each part of a C++ UI, per node
  and as a log
- `demo:retention` - inactive content that keeps its state, with the retained
  memory visible
- `demo:forms` - a form with text fields
- `demo:layout-assumptions` - a container that rearranges itself based on its
  own width, with the assumption, its verification and any extra refresh
  visible
- `demo:memoization` - routing, dirty tracking and memoization, shown through
  the inspector's activity view (e.g., a click that only reruns a handful of
  blocks)
- `demo:virtualization` - a list with a million entries, where only the
  visible rows exist
- `demo:zero-alloc` - a UI whose memory usage stays flat while it's used,
  backed by a test that verifies that a steady state doesn't allocate

### `art` - interactive shader art

A platform and template for interactive shader art that can be shared with
friends and family over the web. It must be genuinely responsive on phones and
desktops, and it should be easy to expose controls (including palette
switching, which can also affect the art, and the renderer).

- `art:r1` - a shader piece with its controls in a side panel (a bottom sheet
  on narrow screens), including parameters, palette and renderer, shared by a
  link and working well on phones and desktops
- `art:r2` - interaction on the canvas itself (pointer and touch)

### `viz` - visualization of timed spot lists

A basic visualization app for timed spot lists, initially piloted as a simple,
generic version that can be shown publicly. The model is generic: spots with
positions, a fixed dose rate within each spot, slew times between spots and
several kinds of pauses. Lists have thousands of spots. The app shows the data
in smooth, pretty and interesting ways. A version for real use would live in a
separate codebase that uses Alia as a dependency.

- `viz:r1` - the generic model with a synthetic generator, and smooth views of
  a list with thousands of spots (e.g., a spatial view and a timeline), on the
  desktop and on the web
- `viz:r2` - interaction: camera controls (pan and zoom), hovering and
  selecting spots, selection linked across views, and playback over time

## Applications

Work on the applications and examples themselves.

- [ ] Choose the first shared example for `demo:sandbox` (e.g., a cut-down
      widget gallery, or the settings panel planned for `demo:inspector`).
      [demo:sandbox] {discuss}
- [ ] Write the example and make it build for both platforms from one source.
      [demo:sandbox]
- [ ] Remove the examples' dependencies on internal headers (e.g.,
      `alia/impl/context.hpp` and `ui/styling/descriptors_internal.h`), or add
      what's missing to the public API. [demo:sandbox]
- [ ] Write the settings panel example that introduces the inspector.
      [demo:inspector]
- [ ] Write the example for each remaining demo target. Each one gets a
      subtask when its target becomes the focus.
- [ ] Turn `shader_gallery` into a template for art pieces. [art:r1]
  - [ ] Bind shader parameters to signals, so that controls can drive them.
  - [ ] Expose the active palette to shaders.
  - [ ] Make continuous animation (a time input) part of the template.
  - [ ] Make the shader build work on the web without special cases (it
        currently requires the native shader builder from the desktop build).
- [ ] Write the first art piece. [art:r1]
- [ ] Define the generic spot list model. [viz:r1] {discuss}
- [ ] Write a synthetic generator for spot lists with thousands of spots.
      [viz:r1]
- [ ] Design the views (e.g., spatial and timeline). [viz:r1] {discuss}
- [ ] Implement the spatial view. [viz:r1]
- [ ] Implement the timeline view. [viz:r1]
- [ ] Link hovering and selection across views. [viz:r2]
- [ ] Add playback over time. [viz:r2]
- [ ] Consider demos that double as tools: a theme designer (interactive
      previews of hues and lightness/chroma combinations, then fine tuning of
      elevation colors), layout demos (with parameter sliders, debug overlays
      and recalculation timings), a layout and layering inspector (e.g., a
      slice through the UI that separates its layers), a component gallery, a
      switch customizer, a draw command explorer, a viewer for very long
      Markdown documents, and a TODO app with arena-based data structures
      (with an "add a million entries" button). [probe]

## The shell and the web

The design is described in [shell.md](shell.md).

- [ ] Run the shell on the DOM host. [demo:sandbox]
  - [ ] Decide how `alia_shell_app` selects the DOM host on the web (a config
        option, a separate library, or a build setting). {discuss}
  - [ ] Move the host, driver and text engine setup from `alia_dom_demo` into
        the shell app, so that an app can run on the DOM host through
        `alia_app_init`.
  - [ ] Port `alia_dom_demo` to the shell app, or retire it.
- [ ] Give the shell's theme a variant of each stock font for each kind of
      surface, and have widgets pick the one for the current kind. Load the
      asset builder's web fonts for the DOM variants. [demo:sandbox]
- [ ] Add a monospace font to the stock fonts. [demo:sandbox] {atomic}
- [ ] Build and deploy web examples. [demo:sandbox]
  - [ ] Make `scripts/build-emscripten.bat` work for any example target
        without special cases, including the DOM page template
        (`shell_dom.html`).
  - [ ] Remove the requirement to build the native asset tools before the
        Emscripten build, or make the script do it automatically.
  - [ ] Produce a self-contained output directory (HTML, JS, Wasm and assets)
        for each web example.
  - [ ] Choose where the demos are hosted (e.g., GitHub Pages). {discuss}
  - [ ] Deploy the first example and check it in the major browsers.
- [ ] Build the sandbox. [demo:sandbox, art:r1]
  - [ ] Sketch its layout: the example, its source, the controls and (later)
        the inspector. {discuss}
  - [ ] Add the shared controls (theme, light/dark and, once it exists, the
        renderer).
  - [ ] Let it host several examples, with a way to switch between them.
  - [ ] Make it responsive at the shell level: switch between a side panel
        and a bottom sheet based on the viewport width. (This doesn't need
        layout assumptions.)
- [ ] Show each example's source alongside it. [demo:sandbox]
  - [ ] Embed each example's source in the build.
  - [ ] Display source code with line numbers.
  - [ ] Add syntax highlighting for C++ (a small hand-written tokenizer is
        probably enough).
  - [ ] Mark regions of the source (e.g., with comments) so that the sandbox
        can show only the interesting part of an example.
- [ ] Make web pages behave well on phones (viewport settings, no unwanted
      page zooming or scrolling, and safe areas). [art:r1]
- [ ] Add the renderer switch. [demo:renderer-switch, art:r1]
  - [ ] Let the shell wrap the app's content in a GPU surface that fills the
        root (WebGL mode).
  - [ ] Make the mode switchable at runtime.
  - [ ] Verify that widget state survives the switch, and add a test for it.
  - [ ] Make text work in both modes (MSDF inside the GPU surface, DOM text
        outside it).
- [ ] Decide whether the canvas-only web host can be retired, and retire it
      if so. [cleanup] {discuss}
- [ ] Defer to the browser on the web for zoom, scrolling, touch panning and
      text selection (see "Deferring to the browser" in
      [shell.md](shell.md)). [probe] {discuss}
- [ ] Add a "primary" hint for large, long-lived GPU surfaces (see "A primary
      GPU surface" in [shell.md](shell.md)). This may become critical for
      `art` if the per-frame copy is noticeable on phones. [probe]
- [ ] Add icons for the web build and the desktop window. [cleanup] {atomic}

## Assets

- [ ] Write down the asset story: what kinds of assets exist (fonts, icons,
      images), how an app declares them, and when they're processed (build
      time vs. load time). [demo:sandbox, art:r1] {discuss}
- [ ] Let an app declare its assets in a modular way (e.g., one manifest per
      library or feature, merged by the build), replacing the ad hoc
      `alia_add_font_assets` manifest lists. [demo:sandbox]
- [ ] Make builds work offline by caching downloaded fonts. [cleanup]
- [ ] Produce WOFF2 web fonts. [probe]

## Kernel

- [ ] Add substrate identity validation in development and test builds (see
      "Identity validation" in [substrate.md](substrate.md)).
- [ ] Make the memory pool caps configurable through `alia_memory_ops`
      (they're compile-time defaults in `base/memory.h`, and applications may
      need smaller caps on wasm or larger ones for very large UIs). [cleanup]
      {atomic}
- [ ] Make the substrate the only source of instance IDs (see "The substrate
      owns instance ID lifetimes" in [ids_and_routing.md](ids_and_routing.md)).
      [cleanup]
- [ ] Restrict substrate lifecycle decisions to refresh passes (see "Only
      refresh passes make lifecycle decisions" in
      [substrate.md](substrate.md)). `if_block` currently deactivates on every
      pass. [demo:memoization]
- [ ] Deactivate key table entries that a refresh pass doesn't see, and decide
      on the set of key table policies (see "Key table policies" in
      [substrate.md](substrate.md)). [demo:virtualization] {discuss}
- [ ] Report memoization directly within a key scope in development builds.
      [demo:memoization] {atomic}
- [ ] Rename `ALIA_SUBSTRATE_CLEAR_CACHE` to `ALIA_SUBSTRATE_DEACTIVATE`.
      [cleanup] {atomic}
- [ ] Fix discovery (see "Shadow discovery" and "Suspected leak in discovery"
      in [substrate.md](substrate.md)). [cleanup]
  - [ ] Write a test for the suspected leak. {atomic}
  - [ ] Traverse content nested within a discovering block in a shadow mode.
- [ ] Add the remaining substrate features in [substrate.md](substrate.md):
      collecting inactive blocks, offline cleanup, external retention and
      inline blocks. [probe]
- [ ] Precompute block specs for release builds (see "Build-time block specs"
      in [substrate.md](substrate.md)). [probe] {discuss}
- [ ] Update the header comment in `abi/kernel/ids.h` to describe the
      `alia_id_*` family as structured IDs, and name parameters and fields
      that hold structured IDs by their role (see "Naming in code" in
      [ids_and_routing.md](ids_and_routing.md)). [cleanup] {atomic}
- [ ] Rework ID capture to use the normal bump allocator (which should be able
      to operate independently of an arena), and clean up the size
      determination logic. [cleanup]
- [ ] Incorporate services into the system (see "System composition" in
      [glossary.md](glossary.md)). [cleanup] {discuss}
- [ ] Design a bidirectional string signal API. [demo:forms] {discuss}
- [ ] Make sure that outstanding asynchronous requests are handled safely if
      the system is destroyed before they complete. [cleanup]
- [ ] Revisit "deflicker" (holding a signal's previous value while a new one
      is pending), including artificial delays after the original delay
      where necessary to avoid flickering. [cleanup]
- [ ] Add an API for choosing the lifetime of state (transient, instance
      lifetime or persistent). See [state.md](state.md) and
      [validation.md](validation.md). [probe] {discuss}
- [ ] Include asynchronous results in frames, within a deadline (see
      "Asynchronous work within a frame" in
      [passes_and_effects.md](passes_and_effects.md)). [probe]

## Component traversal

The routing design is in [ids_and_routing.md](ids_and_routing.md), and the
plans for memoization are under "What reruns when" in
[passes_and_effects.md](passes_and_effects.md).

- [ ] Implement targeted routing. [demo:memoization]
- [ ] Add dirty tracking through the routing table (see "Dirty tracking" in
      [passes_and_effects.md](passes_and_effects.md)). [demo:memoization]
  - [ ] Add dirty bits to routing table entries, marked by route ID and
        instance ID and propagated through parent links.
  - [ ] Replace the system-wide dirty flag (except for external state
        changes).
  - [ ] Remove the unused `component_container` remnant in
        `kernel/flow/traversal.h`. {atomic}
- [ ] Add memoization. [demo:memoization]
  - [ ] Design the memoization API in C and C++. {discuss}
  - [ ] Implement memoized components as routing nodes.
- [ ] Settle the precise rerun semantics once targeted routing and direct
      invocation exist, and write them up as "what reruns when".
      [demo:memoization] {discuss}
- [ ] Investigate direct invocation of demarcated subcomponents (see "Direct
      invocation" in [passes_and_effects.md](passes_and_effects.md)). [probe]
- [ ] Add culling (skipping subtrees that aren't relevant to the current
      event). [probe]
- [ ] Add virtualization (see "Staging" in
      [virtualization.md](virtualization.md)). [demo:virtualization]
  - [ ] Implement output culling.
  - [ ] Implement fixed-size virtual lists.
  - [ ] Implement variable-size virtual lists (with scroll anchors, a size
        cache and layout assumptions). [probe]
  - [ ] Implement virtual grids. [probe]

## Input and focus

- [ ] Unify pointer events across device types (mouse, touch and pen).
      [art:r1]
- [ ] Reinstate the pointer-related steps of the update loop (hot tracking,
      cursor resolution with capture priority, tooltips, pointer gain and loss
      notifications). See [passes_and_effects.md](passes_and_effects.md).
      [viz:r2]
- [ ] Add camera controls (pan and zoom) for canvases, with mouse and touch
      input. [viz:r2, art:r2]
- [ ] Sort out focus navigation (Tab and Shift+Tab) and how focus is rendered.
      [demo:forms]
- [ ] Refactor the "standard" keyboard shortcuts into a general utility that
      works on normal events. [cleanup]
- [ ] Sort out event dispatch, targeting and IDs, and clean up `events.hpp`.
      [cleanup] {discuss}
- [ ] Rework event classification as described under "Pass types and event
      properties" in [passes_and_effects.md](passes_and_effects.md), after
      layout is separated from refresh. Also decide what `FOCUS_RECOVERY` is
      (or remove it, since it's unused). [cleanup]

## Layout

The layout model and its planned work are described in [layout.md](layout.md).

- [ ] Separate layout emission from the refresh pass, making layout its own
      pipeline stage that can be invalidated independently.
      [demo:memoization]
  - [ ] Make layout emission its own pipeline stage with its own event.
  - [ ] Make layout own (or keep alive) the inputs that it measures, like
        prepared text blocks.
  - [ ] Work out how skipped scopes skip their placements (see "Skipping and
        placement structure" in [layout.md](layout.md)). {discuss}
- [ ] Implement layout assumptions, with hysteresis, cycle detection and an
      iteration cap (see "Layout assumptions" in [layout.md](layout.md)).
      [demo:layout-assumptions]
- [ ] Measure how often layout wrapper nodes occur in realistic UIs and what
      it would cost to fold the common ones into ordinary nodes (see "Wrapper
      frequency" in [layout.md](layout.md)). [probe]
- [ ] Decide whether to offer `scoped_` RAII forms of containers in C++
      alongside the lambda forms (see "Scoping" in [cpp_api.md](cpp_api.md)).
      [cleanup] {discuss}

## Text

The text engines and the goals for their interface are described in
[text.md](text.md).

- [ ] Add hit testing, caret positions and selection bounds to the text engine
      interface. [demo:forms]
  - [ ] Design the additions to the interface. {discuss}
  - [ ] Implement them in the MSDF engine.
  - [ ] Implement them in the DOM text engine (if text controls on DOM
        surfaces aren't native).
- [ ] Add a single-line text control. [demo:forms]
  - [ ] Decide whether text controls on DOM surfaces are native inputs.
        {discuss}
  - [ ] Design the C ABI and C++ API (value signal, editing state and focus).
        {discuss}
  - [ ] Implement caret movement and insertion and deletion of text.
  - [ ] Implement selection with the pointer and the keyboard.
  - [ ] Implement the clipboard (copy, cut and paste).
  - [ ] Add undo and redo within the control.
  - [ ] Style the control (focus, disabled and invalid states).
- [ ] Segment DOM text properly (e.g., with `Intl.Segmenter`). [probe]
- [ ] Revisit emitting a DOM text node per word. [probe] {discuss}
- [ ] Fix baselines on DOM surfaces that are off by a fraction of a pixel
      because of rounded canvas metrics. [cleanup]
- [ ] Complex text: shaping, bidirectional text and IME. [probe]
- [ ] Cache text layout and draw commands. [cleanup]
- [ ] Test text with newlines. [cleanup] {atomic}
- [ ] Improve the C++ API for fonts and text colors (e.g., palette indices).
      [cleanup]
- [ ] Find out why text scales differently from other geometry when moving
      between monitors. (Is the DPI scale applied twice?) [cleanup]

## Display lists, surfaces, renderers and platforms

The design is described in [display_lists.md](display_lists.md).

- [ ] Size the backing stores of web canvases for `devicePixelRatio`. (The web
      DOM host currently renders at 96 DPI.) [demo:sandbox, art:r1]
- [ ] Add custom hit testing within elements, with a stock point set callback
      (see "Custom hit testing within an element" in
      [display_lists.md](display_lists.md)). [viz:r2]
- [ ] Replace the renderer's MSDF hooks with GPU images (see
      [gpu_images.md](gpu_images.md)). This is best done before a WebGPU
      renderer is written. [cleanup]
- [ ] Add a WebGPU renderer, and keep the GL renderer as the WebGL2 fallback.
      [probe]
- [ ] Only redraw surfaces whose content changed. [cleanup]
- [ ] Separate building a display list from presenting it. (Currently, the
      platform is synchronized inside `build_display_list`.) [probe]
- [ ] Hand keyboard focus between embedded GPU surfaces and the platform's tab
      order. [cleanup]
- [ ] Decide whether the DOM renderer should destroy the nodes of
      deactivated blocks before the walk (see "Open questions" in
      [display_lists.md](display_lists.md)). [cleanup] {discuss}
- [ ] Decide how custom materials work on DOM surfaces. [probe] {discuss}
- [ ] Warn in development builds when a renderer skips commands for a material
      it doesn't support. [cleanup] {atomic}
- [ ] Document draw targets as part of the drawing contract rather than as one
      material among many. [cleanup]
- [ ] Accessibility: reserve fields in elements (role, label, state and
      relationships) while the display list format is in flux, decide how GPU
      surfaces expose accessibility, and prototype ARIA attributes on DOM
      surfaces. [probe]

## UI library

- [ ] Draw icons through the active text engine instead of through
      MSDF-specific calls. [demo:sandbox]
  - [ ] Draw the checkbox glyph through the text engine, and look it up once
        rather than every frame.
  - [ ] Draw the remaining UI icons through the text engine.
  - [ ] Use `ALIA_DOM_FONT_DISPLAY_BLOCK` for the icon font on the DOM.
        {atomic}
- [ ] Make panels real containers. [art:r1]
- [ ] List the widgets that the examples need, and add an item for each one
      that's missing. [demo:sandbox] {discuss}
- [ ] Finish the dropdown prototype.
- [ ] Add tabs.
- [ ] Add bordered buttons.
- [ ] Improve scrollbar styling.
- [ ] Review the default light and dark themes in the sandbox, on both
      renderers, and fix what looks off. [demo:sandbox]
- [ ] Add a frame time overlay. [cleanup]
- [ ] Consider a checkbox on a transparent background (essentially an inverted
      icon). [probe]
- [ ] Revisit how the disabled state of a checkbox's empty fill is derived.
      (It's currently forced to `alia_color_op_none` because fading it toward
      the page color would paint a wash.) [cleanup]
- [ ] Clean up the code for palette headers and generation, sliders, radio
      buttons, node expanders, checkboxes, scrolling, scrollbar rendering and
      color selection, the renderer op, the effects API and the shell.
      [cleanup]
- [ ] Add assertions for misuse (e.g., multiple children in a single-child
      wrapper). [cleanup]
- [ ] Investigate why the first-click flare is off (only on one laptop so
      far). [cleanup]

## Styling and visual effects

The theme system derives colors in stages: seed colors, then a palette, then
swatches, then per-widget colors. Much of this exists (style seeds, palette
generation, color programs and the style catalog).

- [ ] Add palette switching to the sandbox's controls. [art:r1]
- [ ] Have palettes store more of their basis (e.g., the OKLCH page color and a
      light/dark flag). [cleanup]
- [ ] Cache the output of color programs. [cleanup]
- [ ] Exercise the color program system more, and build better debugging tools
      for it. (The accent lightness slider in the gallery is worth revisiting
      with those tools.) [probe]
- [ ] Add support for OKHSL hybrid programs. [probe]
- [ ] Prototype gradient effects (linear, radial, conic, repeating and
      angled). [probe]
- [ ] Prototype background effects (glow, color, gradients, graph paper,
      geometric patterns, and blurring the content behind a surface). [probe]
- [ ] Prototype MSDF text effects (thickness bias, outlines, and glows or
      shadows, which may require multiple atlases). [probe]
- [ ] Experiment with SVG rendering. [probe]

## Animation

The design is described in [animation.md](animation.md).

- [ ] Replace the side tables (`std::unordered_map`s) with tables that use the
      memory system. [demo:zero-alloc]
- [ ] Purge entries for components that were destroyed in the middle of an
      animation. [cleanup]
- [ ] Generalize animations: stable animation IDs, generic entries and custom
      animation types. [probe]
- [ ] Animate layout changes (see "Animating layout changes" in
      [animation.md](animation.md)). [probe]

## Tooling

The inspector is described in [inspection.md](inspection.md).

- [ ] Write a text dump of the substrate tree and the display list, as the
      most basic tooling, and use it on the gallery. Anything it can't
      explain cleanly is a sign that the model isn't clean yet. [demo:sandbox]
- [ ] Settle the representation of code sites, shared by the inspector,
      identity validation, build-time block specs and binding debug
      information (see "Sites" in [inspection.md](inspection.md)).
      [demo:inspector] {discuss}
- [ ] Record execution traces for the code tree, and extend the text dump to
      show it. [demo:inspector]
  - [ ] Add site markers for component functions in the C ABI.
  - [ ] Add site markers in the C++ API (e.g., through
        `std::source_location`).
  - [ ] Mark control flow constructs (`ALIA_IF`, loops, etc.) with their
        sites.
  - [ ] Add a traced refresh pass that records the code tree into scratch
        memory, with no cost when tracing is off.
  - [ ] Record substrate usage per node (sizes and byte ranges within blocks).
  - [ ] Record layout, element and draw command ranges per node.
  - [ ] Record instance IDs per node.
- [ ] Build the live structure view. [demo:inspector]
  - [ ] Show the code tree, with expansion, library code collapsed by default
        and totals on collapsed nodes.
  - [ ] Show loops as nodes with iteration counts, with paged iterations.
  - [ ] Show inactive content, dimmed, with its retained bytes.
        [demo:inspector, demo:retention]
  - [ ] Add drilling into a single instance.
  - [ ] Show source code next to the selected node.
  - [ ] Add the inspector to the sandbox.
- [ ] Add memory introspection with labeled and grouped pools (see "Memory" in
      [inspection.md](inspection.md)). [demo:inspector, demo:zero-alloc]
- [ ] Show the ABI calls made by each node (see "ABI calls" in
      [inspection.md](inspection.md)). [demo:abi-calls]
  - [ ] Generate a machine-readable (e.g., JSON) description of the C ABI from
        the headers. This can also drive binding generators, documentation
        and the context given to AI systems.
  - [ ] Generate tracing wrappers from it for development builds.
  - [ ] Show the calls per node.
  - [ ] Add the log form for a single pass or event.
- [ ] Build the activity view. [demo:memoization]
  - [ ] Record the last pass that traversed each block.
  - [ ] Highlight what ran or changed over the structure view.
- [ ] Support clicking on a widget to see its resolved style and how it was
      resolved (style provenance). [probe]
- [ ] Expose an inspection and event injection interface that agents can call
      directly, for headless UI testing. [probe]
- [ ] Build introspection on events sent into the UI (discovery, then
      probing). [probe]
- [ ] Let application code hook into the tooling (e.g., a state signal that
      provides a component for inspecting or editing its value). [probe]
- [ ] Support hot reloading (see [state.md](state.md)) and investigate live
      coding (e.g., Live++ or Cling). [probe]
- [ ] Add a `.natvis` file for debugging in Visual Studio. [cleanup]
- [ ] Try static analysis tools (e.g., clang-tidy). [cleanup]

## Testing and performance

- [ ] Add tests that verify that a UI in a steady state doesn't allocate
      (e.g., by instrumenting the memory system or hooking the global
      allocator). [demo:zero-alloc]
- [ ] Improve test coverage. [cleanup]
- [ ] Flesh out the benchmarks and keep them separate from the tests.
      [cleanup]
- [ ] Consider grouping draw commands into array chunks. [probe]
- [ ] Test with more recent GCC and Clang versions. [cleanup]

## Bindings

- [ ] Audit the ABI against the rules in [c_abi.md](c_abi.md). [cleanup]
  - [ ] Give every `static inline` function that has semantics an exported
        equivalent.
  - [ ] Move `ui/system/os_interface.hpp` and `ui/system/window_interface.hpp`
        out of the ABI tree or give them C equivalents.
- [ ] Check that `bool` is safe across the FFIs we care about, or switch to a
      fixed-width boolean type in the ABI. [cleanup] {discuss}
- [ ] Review the friction encountered by the JS side of the web driver, since
      it's already a de facto binding. [cleanup]
- [ ] Write a first binding in Zig or Odin. [probe]
- [ ] Write a binding for a garbage-collected language (C#, Python or JS) to
      test the handle-in-substrate pattern and the keyed identity mode.
      [probe]
- [ ] Decide how much the identity scheme should vary by language, and
      whether the keyed path is cheap enough to be the default for dynamic
      languages. [probe] {discuss}
- [ ] Define a language-neutral convention for component functions (e.g., a
      function and user data pair, possibly with debug information in
      development builds). [probe] {discuss}
- [ ] Consider the approach to versioning boilerplate described at
      https://thephd.dev/versioning-and-other-boilerplate for versioned
      structs in the ABI. [probe]

## Documentation

- [ ] Rewrite the README's introduction to the library. [demo:sandbox]
  - This replaces the vision section that used to open
    [principles.md](principles.md) (an abstract machine for interactive
    applications, with a cost model and a continuous implementation space
    from declarative code down to memory layouts and cycles). That framing
    is in the Git history if it's useful.
  - Candidate points: the programming model (declarative code that
    re-executes with stable identity, annotated control flow and state
    retained in a substrate that follows the shape of the code), inspection
    as the main argument for the approach, data-oriented design in the core,
    one display list driving multiple renderers, and deferring to the
    platform where it does things better.
- [ ] Write a human-written statement of the project's policies for the
      README, including the split between the core and drivers and
      integrations (see "Maintenance tiers" in
      [principles.md](principles.md)). [demo:sandbox]
- [ ] State the maintenance status of each driver and integration in the
      source tree. [demo:sandbox] {atomic}
- [ ] Document the code organization and how to build. [demo:sandbox]
- [ ] Document the cost model, starting from what the inspector shows.
- [ ] Write the spec for the normative interfaces listed in
      [principles.md](principles.md), independent of the implementation.
- [ ] Pair widget galleries with cost information. [probe]
- [ ] Implement examples of equivalent widgets in C and C++. [probe]
- [ ] Host the documentation with Alia itself, mixing DOM surfaces for prose
      with GPU surfaces for examples and effects. [probe]
- [ ] Extract API documentation from the headers (e.g., with Tree-sitter),
      using natural prose with minimal conventions rather than `@tag` syntax.
      [probe]
- [ ] Plan the user-facing documentation. Ideas so far: [probe] {discuss}
  - introductions from several perspectives (direct, immediate mode, React,
    object-oriented)
  - a tutorial that introduces one concept at a time, with each new function
    introduced to solve a concrete problem in the code
  - a conventions section (e.g., `on_` vs. `handler`, and the rules for
    context parameters)
  - flowcharts for choosing between signal types
  - links from each example to the documentation that explains it
  - efficiency considerations, testing, minimal integration, and real
    contribution guidelines
