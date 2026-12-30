# Roadmap

This document is the single list of planned work for Alia. It only looks
forward. It isn't a record of progress (Git history is). The policies behind
it are described in [principles.md](principles.md), and the designs that it
refers to are in the other design documents.

## How to use this document

The sections after "Projects and targets" are areas of work. Every bullet in
an area is a work item, and a bullet nested under an item is a subtask.
Nothing else in an area is a bullet. Whatever needs saying about an item
(context, ideas or constraints) goes in the item's own text.

Items are never marked as done. Delete an item in the same change that
completes it. An item with subtasks is done when all of its subtasks are, so
delete it along with its last subtask. If completing an item settled a
decision that isn't obvious from the code, record it in the relevant design
document, not here. If a change uncovers new work, add it in the same change.

Each item ends with tags in square brackets that say why it's on the list:

- **a target** (e.g., `[demo:sandbox]`) - The item is on the critical path to
  that target. Targets are defined under "Projects and targets" below. An
  item can serve several targets (e.g., `[demo:sandbox, art:r1]`).
- **`[cleanup]`** - The item is non-blocking cleanup.
- **`[probe]`** - The item explores new functionality. Probes can be
  open-ended (e.g., "IME"). When working on one, write down what that round of
  work is meant to learn, and record what was learned in a design document.

Subtasks inherit their parent's tags unless they have their own.

Each item also has a triage state:

- **untriaged** - the default (no marker)
- **`{atomic}`** - straightforward and ready to do
- **`{discuss}`** - needs discussion (or a decision) before it can be done -
  Once it's decided, record the decision in the relevant design document.
- **broken down** - The item has subtasks. This needs no marker.

To count the open items for each target, run `python scripts/roadmap.py`. Run
it with a target (e.g., `python scripts/roadmap.py art:r1`) to list that
target's open items, or with `--help` for other views.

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
  other demos (and `art`) build on. The example is the widget gallery.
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

- Fix the sliders inside the surfaces lab's embedded GPU surface, which are
  much narrower than their rows (on the web, where the surface is embedded in
  the DOM). [demo:sandbox]
- Take the widgets sandbox apart into samples, one section at a time as each
  is needed (e.g., for the widget gallery or a blog post). Clean each section
  up to human quality as a sample, and delete it from the sandbox, so that the
  sandbox shrinks the way `legacy/` does. Its light/dark toggle goes away with
  the sample shell's shared controls, and its theme sliders stay as an
  experiment until there's a theme designer. [demo:sandbox]
  - Remove the samples' dependencies on internal headers (e.g.,
    `alia/impl/context.hpp` and `ui/old_styling/descriptors_internal.h`), or add
    what's missing to the public API.
  - Remove the samples' dependence on `demo_text`, which mostly works around
    missing shell defaults.
  - Decide whether `panel.h` (shared with the layout and shaders sandboxes) is
    a missing library container or a sandbox helper. {discuss}
- Rewrite the GLFW embedding lab as an example (e.g., `examples/embedding`).
  [cleanup]
- Add an example that's a starting point for new projects (e.g.,
  `examples/starter_project`): the smallest separate project that uses Alia,
  with the stock fonts. It shouldn't need anything installed. [cleanup]
- Write a lab that renders the same UI to DOM surfaces and to a GPU surface
  side by side, along with the elements and draw commands that each received.
  This prototypes the work for the renderer switch. [probe]
- Write a lab in which agents build UIs on Alia and verify their own work
  through its tooling. The question is whether Alia can be a native UI layer
  that agents choose over web stacks (which they default to now), given that
  they have seen almost no current Alia code. [probe]
  - Give agents a compact reference, generated where possible (e.g., from the
    machine-readable description of the C ABI under "Tooling").
  - Let agents check results without a human, using a text rendering of the
    substrate (under "Tooling"), the inspection and event injection interface
    (also under "Tooling") and headless screenshots.
  - Define a small set of tasks (e.g., the settings panel, a TODO app and
    restyling an existing UI) and compare the results with the same tasks done
    in a web stack.
  - Record where agents stumble. Friction in the core API or its diagnostics
    belongs to the core, so file it as items in the relevant areas.
- Write the settings panel example that introduces the inspector.
  [demo:inspector]
- Write the example for each remaining demo target. Each one gets a subtask
  when its target becomes the focus.
- Turn the shaders sandbox into a template for art pieces. [art:r1]
  - Bind shader parameters to signals, so that controls can drive them.
  - Expose the active palette to shaders.
  - Make continuous animation (a time input) part of the template. (See the
    item about values that vary with time under "Display lists, surfaces,
    renderers and platforms" for what each frame of it costs.)
- Write the first art piece. [art:r1]
- Define the generic spot list model. [viz:r1] {discuss}
- Write a synthetic generator for spot lists with thousands of spots. [viz:r1]
- Design the views (e.g., spatial and timeline). [viz:r1] {discuss}
- Implement the spatial view. [viz:r1]
- Implement the timeline view. [viz:r1]
- Link hovering and selection across views. [viz:r2]
- Add playback over time. [viz:r2]
- Consider demos that double as tools: a theme designer (interactive previews
  of hues and lightness/chroma combinations, then fine tuning of elevation
  colors), layout demos (with parameter sliders, debug overlays and
  recalculation timings), a layout and layering inspector (e.g., a slice
  through the UI that separates its layers), a component gallery, a switch
  customizer, a draw command explorer and a viewer for very long Markdown
  documents. [probe]
- Write the TODO apps (see "The TODO apps" in [docs_app.md](docs_app.md)).
  They depend on text editing.
  - Port the legacy TodoMVC example as the basic version. [cleanup]
  - Write the arena version, with an "add a million entries" button.
    [demo:zero-alloc, demo:virtualization]
  - Write the immutable version, using persistent data structures (e.g.,
    immer), with undo and redo. [demo:memoization] {discuss}
  - Compare their measured costs side by side. [probe]
- Build the docs app (see [docs_app.md](docs_app.md)).
  - Define how samples are written and registered (a component function plus
    its name, what it belongs to and its source location), and generate the
    registry at build time. [demo:sandbox] {discuss}
  - Write the first samples, starting with hello world. [demo:sandbox]
  - Build the widget gallery as an overview page of the widget samples.
  - Build widget pages with states side by side, the editable style structure,
    the color program's outputs and inline costs.
  - Decide whether pages become Markdown with embedded samples. [probe]
    {discuss}
- Rename the `demo:sandbox` target, now that "sandbox" names a kind of program
  (e.g., `demo:samples`). [cleanup] {discuss}

## The platform and the web

The design is described in [platform.md](platform.md).

- Deploy web examples. [demo:sandbox]
  - Choose where the demos are hosted (e.g., GitHub Pages), and choose a
    visitor counter for the blog (e.g., GoatCounter) along with it. GitHub
    Pages gives no traffic figures, and a cross-origin isolated page limits
    which third-party scripts it can load. A demo embedded in a post is only
    isolated if the post is, so isolation would apply to the blog's pages
    too. {discuss}
  - Deploy the first example and check it in the major browsers.
  - Make the deployed pages cross-origin isolated (e.g., with
    coi-serviceworker, since GitHub Pages can't set response headers), so that
    timings in the pass log overlay are precise (see "The pass log" in
    [inspection.md](inspection.md)). [probe]
- Deploy the labs that are worth showing, once the first example is online.
  They'd go on the `alia-labs` repo's own GitHub Pages (e.g., at
  `labs.alia.dev`), with an index page and a directory for each lab. Like the
  blog's demos, they're frozen builds that are added by hand, so a lab stays up
  after its source stops compiling. The builds go in a branch with no history.
  Each page says that it's an experiment, what it was testing and what was
  learned. [probe]
- Build the sample shell (see "The sample shell" in
  [docs_app.md](docs_app.md)). [demo:sandbox, art:r1]
  - Sketch its layout: the example, its source, the controls and (later) the
    inspector. {discuss}
  - Add the shared controls (theme, light/dark and, once it exists, the
    renderer).
  - Let the light/dark control tell `alia_app` that it's taking over the
    color scheme. `alia_app` follows the host's preference only while the
    palette is the one that it last set itself, so it can't tell a control
    that picks that same palette from no choice at all, and it would override
    the control when the host's preference changes (see "Colors" in
    [platform.md](platform.md)). {discuss}
  - Let it host several samples, with a way to switch between them.
  - Make it responsive at the shell level: switch between a side panel and a
    bottom sheet based on the viewport width. (This doesn't need layout
    assumptions.)
- Show each sample's source alongside it. [demo:sandbox]
  - Embed each sample's source in the build.
  - Display source code with line numbers.
  - Add syntax highlighting for C++ (a small hand-written tokenizer is
    probably enough).
  - Mark regions of the source (e.g., with comments) so that the sample shell
    can show only the interesting part of a sample.
- Make web pages behave well on phones (viewport settings, no unwanted page
  zooming or scrolling, and safe areas). [art:r1]
- Add the renderer switch. [demo:renderer-switch, art:r1]
  - Make the mode switchable at runtime.
  - Verify that widget state survives the switch, and add a test for it.
- Defer to the browser on the web for zoom, scrolling, touch panning and text
  selection (see "Deferring to the browser" in [platform.md](platform.md)).
  For zoom, the DOM host has to stop consuming the zoom shortcuts (its key
  callback consumes every key that it recognizes), and `alia_app` has to
  resolve `ALIA_SHELL_ZOOM_DEFAULT` to off on the web. [probe] {discuss}
- Decide which keys the DOM host leaves to the browser. It consumes every key
  that it recognizes, so the browser's own shortcuts (e.g., F5 and Ctrl+F)
  don't work while a UI is mounted. The host has to decide as soon as the DOM
  event arrives, but the UI system only finds out whether anything uses a key
  when it processes its queue. This overlaps with the zoom shortcuts (above)
  and with passing Escape to the embedder (below). [demo:sandbox] {discuss}
- Add a "primary" hint for large, long-lived GPU surfaces (see "A primary GPU
  surface" in [platform.md](platform.md)). This may become critical for `art`
  if the per-frame copy is noticeable on phones. [probe]
- Add icons for the web build and the desktop window. [cleanup] {atomic}
- Let an app give a partial palette spec (in the app config, or later)
  rather than writing a whole palette into the UI system, and have `alia_app`
  merge it with the host's colors before completing it, deciding which wins
  for each role (probably the app's). An app that sets its own palette (even
  to add one role) currently stops following the host's scheme and colors
  (see "Colors" in [platform.md](platform.md) and "Palette specs" in
  [style_environment.md](style_environment.md)). Also give apps an accessor
  for the host's colors and a notification when they change, so that one
  that builds its own palette can still follow them. And revisit how
  `alia_app` decides that the app has set its own palette: it compares the
  UI's palette with the last one that it set, byte for byte, which is a
  heuristic rather than a record of who set it. [cleanup] {discuss}
- Expose the adaptor from a component function to an `alia_ui_controller`
  (which `run_app` has internally), so that programs that create the app
  themselves (the sandboxes and labs) and embeddings don't each write their
  own. Decide whether it (and `run_app`) should also take callables with
  state, and what keeps them alive on the web, where the app outlives `main`.
  [cleanup] {discuss}
- Report the system's light/dark preference on Windows (the app theme setting,
  and its changes through `WM_SETTINGCHANGE`), so that desktop apps follow it
  as web apps already do (see "Colors" in [platform.md](platform.md)).
  [probe]
- Avoid showing a wrong first frame while a web app starts. The page template
  (`platform/web/shell_dom.html`) always has a dark background, and until the
  embedding page answers an embedded app's handshake, the app shows the
  system's scheme and the stock text size, so its colors flash, and its text
  and its height jump when the answer arrives. The app could hold its first
  frame (or correct it) until the handshake is answered, with a timeout for
  pages that never answer. (The page could also follow
  `prefers-color-scheme` in CSS, and an embedding page could pass the scheme
  in the URL.) [cleanup]
- Add a manifest that the build writes beside each web app, for the facts that
  an embedder needs before the app loads (e.g., the commit it was built from,
  or a fallback for browsers that can't run it). The blog could then read the
  build details at build time instead of from a hand-written `DEMO.md`. The
  app's title and height don't need it, since the app sends them once it
  loads (see "Embedding on the web" in [platform.md](platform.md)).
  [cleanup] {discuss}
- Settle the prototype of passing Escape to the embedder and move it from the
  blog's demo harness into the platform. When the user presses Escape and
  nothing in an embedded app uses it, the app posts an `escape` message, so
  that the embedder can close whatever it has open (e.g., the blog's
  expanded demos). For now, `sandboxes/blog/entries.hpp` sends it, by
  listening for an unacknowledged global key press after the entry's
  content. The platform could do the same around the app's root component,
  or the UI system could report the keys that nothing acknowledged (which
  would also suit desktop hosts). [demo:sandbox] {discuss}
- Fit a desktop window to its content when the app gives it no size (see
  "The window's size" in [platform.md](platform.md)). This needs a width to
  fit at (from the app, or the content's natural width).
  For now, such a window gets a default size. [cleanup] {discuss}
- Choose the stock fonts (see "Stock fonts" in [platform.md](platform.md)). The
  contenders are Roboto (the current one), Inter, IBM Plex Sans, Source Sans 3,
  Geist and Atkinson Hyperlegible Next. The font picker (a lab) compares them,
  along with Nunito, Source Serif 4 and Literata. This is deferred on purpose,
  and nothing depends on it. IBM Plex Sans with Commit Mono looked promising.
  The blog's fonts should follow whatever the shell ships. [probe] {discuss}
  - Decide whether Alia's own look (its docs, demos and logo) should have fonts
    of its own. The idea is clean and minimal with a hint of 8-bit, like
    headings in Departure Mono and a logo that's made of pixels. Apps shouldn't
    get that by default.
  - Consider offering a small menu of stock sets that suit different kinds of
    apps (e.g., one that's friendlier or more legible).
  - Only offer one with a serif along with a `prose` role for it (see "Open
    questions" in [platform.md](platform.md)), so that controls stay in a sans.
- Let font atlases be loaded from files as an alternative to compiling them
  into the app (e.g., for large atlases, or for web apps to cache separately).
  Loading one after startup depends on the renderer interface in
  [gpu_images.md](gpu_images.md). [cleanup] {discuss}
- Restructure the platform so that it defines the host interface and its
  dependencies run in one direction (see "Structure" in
  [platform.md](platform.md)). [cleanup]
  - Decide whether the composition (`alia_app`) should be renamed, now that
    the layer it composes is the platform. {discuss}
  - Define the host interface as a C ABI in the platform (absorbing
    `alia/host/frame.h` and `window_state.h`), with capability queries for the
    root surface kind, GPU availability, a native text engine, the run model
    and whether the host zooms the content itself (which `alia_app` needs in
    order to resolve the shell's zoom default).
  - Port the Win32 and DOM hosts to implement it, and move their
    platform-specific accessors (e.g., `alia_host_as_win32`) into their own
    drivers' APIs.
  - Add pairing drivers that provide each platform's default host and
    renderer, chosen by CMake (with an option to name another pairing or
    none), and retire the portable host (`drivers/platforms/api/`).
  - Remove the platform conditionals from `alia_app`, and let an app opt out
    of the default renderer at runtime.
  - Let `alia_app` handle teardown for hosts that own the loop, so that apps
    don't need `#ifdef`s around their cleanup. `alia_app_run` already hides
    this, but apps that call `alia_app_create` and `alia_app_run_loop`
    themselves (e.g., the sandboxes) still need the `#ifdef`. The run call
    could take ownership of the app instead.
  - Decide where the hosts, pairings and services live. {discuss}
  - Decide whether host-specific open options stay as ignored fields or become
    per-host extensions. {discuss}
  - Decide what units `alia_window_state` uses for the window's size and
    position. The Win32 host treats them as physical pixels, so the same
    requested size gives a window half as large (relative to its content) on a
    display scaled to 200%. Logical units would make the requested size mean
    the same thing everywhere, but saved positions would then need care across
    monitors with different scales. {discuss}
  - Make the platform owned as a whole in the AI tiers (in `AGENTS.md` and the
    README), with its hosts, pairings and services delegated. {discuss}
- Add platform services (see "Scope" in [platform.md](platform.md)).
  - Add persistent key-value storage, and make persisting the window's state a
    user of it (replacing `on_window_state_changed`, which the Win32 host
    never calls).
  - Let outside libraries (e.g., for networking) wake the UI and deliver
    results on the loop's thread.
  - Add file dialogs with the web's semantics (files that the user picks, not
    paths). [probe]
  - Add opening URLs. {atomic}
  - Decide where the clipboard's interface lives (the core or the platform).
    {discuss}

## Assets

The design is described in [assets.md](assets.md).

- Let an app declare its assets in a modular way (e.g., one manifest per
  library or feature, merged by the build), replacing the ad hoc
  `alia_add_font_set` manifest lists. [demo:sandbox]
- Let the platform be built without a GPU renderer, for web apps that only use
  the DOM. Its CMake target and `alia_app` both require one. [cleanup]
- Publish prebuilt copies of the asset builder from CI, for projects that bake
  their own fonts. They currently have to build it, along with FreeType,
  HarfBuzz and msdf-atlas-gen. [cleanup]
- Put the licenses of an app's fonts next to them in web apps. Font sets
  include them, but `alia_configure_web_app` only copies the fonts. [cleanup]
- Produce WOFF2 web fonts. [probe]

## Kernel

- Let field types report the memory that their values own exclusively outside
  the substrate, as a detail with a conventional name (e.g., `owned_bytes`),
  shown next to a field's substrate bytes but never added to them, unless
  the reporter also gives a revision (see "Memory" and "What a tool shows
  must be maintainable incrementally" in [inspection.md](inspection.md)).
  [demo:inspector] {discuss}
- Give the core's field types describe functions where their values are
  worth showing (e.g., a checkbox's state), so that the substrate view shows
  more than their names and roles. Most of them have none yet (see
  "Presenting the substrate" in [inspection.md](inspection.md)).
  [cleanup, demo:inspector]
- Add a handler for problems that the core recovers from, next to the panic
  handler, so that an application can log them, send them to its crash
  reporting or abort. Release builds carry on silently today. Development
  builds would still panic about misuse. [cleanup] {discuss}
  - Decide whether the handler is set for the process (like the panic handler)
    or for each system, and how to avoid reporting the same problem on every
    pass.
  - Decide how it fits with the checked mode's way of reporting (see the item
    about the checked mode).
  - Report keys that are visited more than once in a pass (see "Keyed blocks"
    in [substrate.md](substrate.md)).
  - Report the other problems that release builds carry on after: blocks that
    are created or reactivated outside of a refresh, conditionals and switches
    that don't follow the last refresh, sweeps that follow an incomplete
    refresh and refreshes that never complete.
- Warn in development builds when the table of block types grows past a
  threshold, through the handler for problems that the core recovers from.
  [cleanup]
- Follow through on the scopes of value IDs (see "Value IDs" in
  [ids_and_routing.md](ids_and_routing.md)). [cleanup]
  - Add a helper that tags a choice between sources with its branch (e.g.,
    in C, for a choice between text signals).
  - Make the value ID of C++ `conditional` a variant of its branches' value
    IDs, instead of the value, which only makes sense for small values.
  - Consider letting sources offer an instance ID paired with their count,
    for consumers outside the tree. {discuss}
  - Decide whether `alia_kernel_mint_revision` and `alia_text_with_revision`
    stay. Neither has callers outside the tests, since states and text
    buffers count their own changes. {discuss}
- Release idle memory (`alia_memory_release_idle`) once the UI has been idle
  for a while. The hosts used to release it at the end of every frame that
  didn't need a tick, which cost about 50 microseconds per frame in the
  widgets sandbox (most of the time that the pass log couldn't account for),
  and the memory was taken back on the next frame. Now they don't release it
  at all. Their waits would need a deadline for the release. [cleanup]
- Consolidate memory pools (`alia_memory_consolidate`) after a frame has been
  presented rather than at the end of an update, which is still within the
  frame. The hosts would have to do it. (It only does anything after a pool has
  outgrown its block.) [cleanup] {atomic}
- Let the rest of the memory pools grow without virtual memory (see
  [memory.md](memory.md)). General scratch is the only one left. It's fixed at
  1 MB on the web (see the item about it under "Styling and visual effects").
  [cleanup] {discuss}
  - Run the tests in CI without virtual memory and with tiny first blocks, so
    that everything crosses chunks. {atomic}
  - Measure growing the same way on the desktop, and decide whether to keep
    using virtual memory there. {discuss}
  - Make the limits of pools a setting of the memory system. They're
    compile-time defaults in `base/memory.h`. {atomic}
- Get rid of the check for an empty chunk on every stack pop, or make it free
  (see "The cost of popping" in [memory.md](memory.md)). Try linking the
  entries first, and then not tracking the peak on every push. This needs a
  machine with stable timing. [cleanup]
- Make the substrate the only source of instance IDs (see "The substrate owns
  instance ID lifetimes" in [ids_and_routing.md](ids_and_routing.md)).
  [cleanup]
- Consider hardening the rule that a key scope must be in the block of the
  field whose ID is its key space, or a block nested in it (e.g., a check in
  development builds). [cleanup] {discuss}
- Build on conditionals (see "Conditionals" and "Switches" in
  [substrate.md](substrate.md)). Conditionals and switches exist in the ABI
  (`alia_substrate_begin_conditional` and `alia_substrate_begin_switch`).
  [probe] {discuss}
  - Make changing a conditional's branch (or a switch's case) cheaper. A lone
    `if` that changes on every pass costs about 120 ns more per change than a
    mount point that's deactivated and reactivated (see "Conditionals" in
    [substrate.md](substrate.md)). Each change allocates and frees an entry and
    the owner's header. (Capturing the key no longer allocates for scalar
    keys, which are inline.) With a free-list allocator in place of the
    system heap, the benchmark's `if/conditional/flip` drops from about 122 ns
    to 75, and `chain/conditional/flip` from about 176 ns to 132, so
    allocation is most of the gap. Candidates are a small-object allocator
    (see below) and keeping an owner's header for as long as the owner lives.
    [cleanup]
  - Close the gap between a steady switch and a steady conditional (about
    25 ns against 19 for a three-way chain). Keys are compared inline now
    (which took it from about 27 ns), and taking a branch is an exported call
    too, so profile what's left. [cleanup]
  - Port the function form of conditionals from legacy
    (`legacy/src/alia/core/flow/conditionals.hpp`) and add one for switches.
    Both are chains on a guard object (e.g., `if_(ctx, a, [&]
    {...}).else_if_(b, [&] {...}).else_([&] {...})` and `switch_(ctx,
    route).case_("settings", [&] {...}).default_([&] {...})`), with each arm at
    a site of its own. Once a case is entered, later cases skip their
    comparisons, and `default_` runs only if no case was entered. Development
    builds could report a case after `default_`. As a temporary, the guard ends
    the switch at the end of its statement, and kept in a variable, it's the
    scoped form. Settle how general conditions and keys get (e.g., signals,
    strings and general IDs). Cases with keys of any kind are why the function
    form exists, since the macros only take C++ case values. {discuss}
  - Add `switch_case(ctx, key, policy, fn)`, a switch whose one case is chosen
    by a key at run time, with every key at the same site (e.g., a router that
    runs each page through one call). The name says what it does, since it
    begins a switch, enters a case and ends the switch. (`switch_on` was
    rejected because it reads almost the same as `switch_(ctx, route)`, which
    begins a chain of cases.) The C API already supports cases that share a
    site. Build two forms on it: one that resets its content's state when the
    key changes (`RETAIN_NONE`, like Svelte's `{#key}` block or React's `key`
    prop) and one that keeps state for each key (`RETAIN_ALL`). Those two still
    need names. (Separate calls that each match one value were rejected. Each
    would be a conditional of its own, so they'd have no default case and no
    check that at most one matched, and tools would show them as separate
    conditionals rather than as one switch.) {discuss}
- Report memoization directly within a key scope in development builds.
  [demo:memoization] {atomic}
- Decide whether the C++ API exposes plain mount points at all (see "Mount
  points" in [substrate.md](substrate.md)). Their uses (resets, deactivation
  and building constructs) rarely come up in ordinary C++ code. [cleanup]
  {discuss}
- Audit the field types that do real work (text buffers, text blocks, GPU
  resources, and anything that allocates for itself) so that each skips that
  work under discovery, leaving only a valid field (see "Discovery" in
  [substrate.md](substrate.md)). Text buffers currently
  format and allocate, and text blocks prepare and shape their text, all of
  which the pass discards. Each type opts into `ALIA_SUBSTRATE_DISCOVERY`
  to learn that the pass discards its field. [cleanup]
- Add the remaining substrate features in [substrate.md](substrate.md).
  [probe]
  - Merge contiguous deactivation log entries (see "Merging deactivation log
    entries"). {discuss}
  - Consider an LRU bound on modified inactive blocks, if a real UI
    accumulates them (see "Open questions" in [substrate.md](substrate.md)).
    {discuss}
  - Add offline cleanup (clearing and deleting blocks outside traversals,
    e.g., when idle or in bulk). A refresh records its decisions as it makes
    them (a block's inactive bit and its deactivation log entry, which the
    branch check and display list readers rely on), and queues the work
    (cleanup calls, freeing, moving blocks into the block store, the modified
    answer and counts). The shell drains the queue after presenting the
    frame. Draining it before the next refresh needs no other machinery.
    Deferring it longer (to idle time, or across frames for a large teardown)
    needs a visit to withdraw a queued block, as reactivation retracts a log
    entry.
  - Add external retention (keeping an inactive block alive from outside,
    e.g., for an exit animation). Exit animations may not need it, since the
    component often can't run once its data is gone (see "Open questions" in
    [animation.md](animation.md)). {discuss}
- Improve keyed blocks. [cleanup, demo:zero-alloc]
  - Allocate a keyed block along with its entry, after the entry's captured
    key, so that each key costs one allocation rather than two. It also
    removes a hop to separately allocated memory on every visit. This needs
    `begin_block` to build a block in memory that its owner provides, as
    inline blocks would (see "Inline blocks" in
    [substrate.md](substrate.md)). The block's type is usually known when the
    entry is created, and a block whose type changes (which release builds
    allow) falls back to an allocation of its own. A conditional's retained
    branches can't do this, since their blocks exist before they're retained,
    and blocks can't move. Parked behind the small-object allocator below.
    In the benchmark, a key change (`chain/key-scope/churn`, which creates
    one keyed block and destroys another) costs about 255 ns (the median
    across code and data layouts), with two allocations (an 80-byte entry and
    a 24-byte block). An allocation and a free cost about 50 ns with the
    system heap, so merging would save about 50 ns of the 255, while a
    small-object allocator would save about 100 without the inline block
    machinery, and it would help conditionals too. The hop's cost on a visit
    isn't measured, since the benchmark's blocks stay in cache.
  - Improve discovery for keyed blocks.
  - Make the sweep not take the substrate system type.
- Give the substrate a small-object allocator (e.g., free lists by size
  class) for its entries, owner headers and small blocks. In the benchmarks,
  allocating and freeing through the system heap is about 40% of the cost
  of a key change and most of a conditional's change (see the items
  above), and a free-list allocator would take a key change from about
  255 ns to about 160. But a steady pass allocates nothing, so this only
  matters where a UI changes a lot, and that needs real applications to
  judge. This waits for them, along with the measurement below, which would
  choose the size classes and slab sizes. The outline so far is a new kind
  of pool in the memory system, which the kernel would register for the
  substrate's storage in place of its general pool, so the substrate
  wouldn't change. Size classes would bound the waste from rounding (fine
  steps for small sizes, then steps of about 25%), with larger requests
  going to the heap. Slabs would be kept until the pool is destroyed at
  first. Fragmentation is a second reason to do this, apart from speed. Blocks
  can't move, so scattering them across the heap keeps free space from merging
  on the web, and slabs would keep them together (see "Compacting the heap" in
  [memory.md](memory.md)). Prepared text could use the same kind of pool.
  Sanitizer builds would pass every request to the heap, to keep the
  coverage that it gives (see "Substrate blocks come from the general
  allocator" in [memory_safety.md](memory_safety.md)), and development
  builds would fill freed chunks with a pattern. [cleanup] {discuss}
- Measure the substrate's allocations in real applications, once there are
  some: a histogram of sizes (live, and allocated and freed per frame) from
  the memory system's general pools in development builds, with each
  allocation tagged by what it is (a keyed entry, a keyed block, a retained
  branch or a child block). It would decide the small-object allocator above
  and whether the parked inline block proposal is worth building (see
  "Inline blocks" in [substrate.md](substrate.md)). The widgets sandbox
  isn't representative, so it needs applications like the pass log overlay
  and the shader gallery (once it's complete). The overlay
  (`platform/shell/src/pass_overlay.cpp`) is a good test case. Its small,
  fixed-shape conditionals (each entry's detail line and the `state.expanded`
  sections) would fit inline blocks. Its listing's entry slots also nest one
  of those conditionals inside another, which gives about 130 mounted blocks
  for a few rows of text, but those slots should become keyed blocks instead.
  [probe]
- Measure moving the substrate cursor into the kernel context, as a first
  case of inlining a subsystem's pass state in the context (see "How much
  context access can be inlined in general?" in
  [passes_and_effects.md](passes_and_effects.md)). An inline use currently
  loads the traversal pointer from the context before it reads the cursor.
  The cursor is already public, so the rest of the traversal could stay
  private behind the pointer, but `begin_block`'s save and restore would
  copy the cursor from the context, and the traversal's state would be split
  in two. The tree and flat benchmarks are where it would show. [probe]
- Precompute block types for release builds (see "Precompiled block types" in
  [substrate.md](substrate.md)). [probe] {discuss}
- Update the header comment in `abi/base/ids.h` to describe the `alia_id_*`
  family as structured IDs, and name parameters and fields that hold
  structured IDs by their role (see "Naming in code" in
  [ids_and_routing.md](ids_and_routing.md)). [cleanup] {atomic}
- Split the rest of the scoped C ABI calls that use the substrate into a use
  and the call itself (see "Widgets and the substrate" in
  [c_abi.md](c_abi.md)). Scroll views (and their parts) and style overrides
  already are, and text buffers expose their struct so that callers can embed
  it (`alia_text_buffer_init`, which C++ `format` uses). [cleanup]
  - Split the other containers: the button, the collapsible and the nested
    surface. The button needs the component item below first, since the rows
    that it uses for layout mark themselves as components.
  - Split palette pushes (`alia_palette_push` and
    `alia_palette_push_elevated`) and context ID collapsing.
  - Add a C++ helper for a conditional container, which puts the container's
    use in an `ALIA_IF` and its content outside of it. {discuss}
- Move the component hierarchy out of block types (see "Relationship to the
  substrate" in [inspection.md](inspection.md)). Component markers are recorded
  in the block's type, and development builds check that every pass reaches the
  same ones, so a container that marks itself can't be conditional, even if it
  doesn't use the substrate (e.g., a row). Instead, components could be
  reported on each pass to a tool that's listening, as passes are to the pass
  sink. A tool could keep the last tree that it saw for each block, so that
  it can still show the components of inactive blocks.
  [cleanup, demo:inspector] {discuss}
- Let C++ code mark its own components with `ALIA_COMPONENT`, built on a guard
  object that ends the component when it's destroyed (see "Presenting the
  substrate" in [inspection.md](inspection.md)). The guard should fit with
  the lambda and `scoped_` forms of containers (see "Decide whether to offer
  `scoped_` RAII forms" under "Layout"). The core's C++ wrappers can use it
  too. [demo:inspector]
- Store captured IDs' out-of-line data inline in whatever uses them when the
  call site guarantees its size, so that (e.g.) a pair of integers doesn't
  need an allocation of its own. Genuinely dynamic IDs still allocate, as
  `alia_captured_id` does (see "Capture" in
  [ids_and_routing.md](ids_and_routing.md)). This saves an allocation each
  time a captured ID changes, not work on every pass, so first measure how
  often captures happen (e.g., value IDs during a slider drag). [cleanup]
  - Add a STATIC flag to `alia_id_view`. This is a guarantee from the producer
    that the call site will never produce an ID with a different storage size
    (`alia_id_storage_size`), not a hint and not a property of the type,
    since a dynamic call site can produce an `i32` on one pass and a string
    on the next. The storage size is derived from the view in every family
    except NONE, which stores it in `size_and_flags` when STATIC (since an
    absent ID still needs a size). A pair is STATIC iff both halves are.
    Equality and hashing ignore the flag and NONE's stored size, so there is
    still only one notion of null. (A presence bit was considered instead of
    NONE, but an absent static pair would still need a structure behind it
    just to describe its size.)
  - Add a captured ID slot whose layout depends only on whether the call site
    is static and what its size is. A static slot holds the view and exactly
    that much storage, with the view pointing into it. A dynamic slot is an
    `alia_captured_id`. Check in every build that each capture into a static
    slot is STATIC with the same size, since a wrong promise would overflow
    the slot, and the check is cheap next to a capture.
  - Set the STATIC flag in the C++ API for any ID expression whose type
    determines its storage size (including absent optional IDs, which produce
    a STATIC NONE with the size of the present case).
- Port legacy's `simple_id_by_reference` to the C++ API: a generic
  `make_id_by_reference` for regular types (with `==` and a hash) that
  borrows the object through a custom ID type, with copy and release hooks
  for its captures, registered once per C++ type (see "Capture" in
  [ids_and_routing.md](ids_and_routing.md)). That could exceed
  `ALIA_MAX_ID_TYPES` (64) in a template-heavy program, so the registry would
  need to grow. [cleanup] {discuss}
- Fix the C++ `make_id_by_reference` fallback for trivially copyable types.
  It makes byte strings of their representations, so equal values can get
  different IDs (e.g., because of padding, or `-0.0` and `0.0`), which loses
  a keyed block's state or recomputes a value needlessly. [cleanup]
- Incorporate services into the system (see "System composition" in
  [glossary.md](glossary.md)). [cleanup] {discuss}
- Design a bidirectional string signal API. [demo:forms] {discuss}
- Make sure that outstanding asynchronous requests are handled safely if the
  system is destroyed before they complete. [cleanup]
- Revisit "deflicker" (holding a signal's previous value while a new one is
  pending), including artificial delays after the original delay where
  necessary to avoid flickering. [cleanup]
- Add a C++ wrapper for kernel timers (an object that uses a field for an
  `alia_timer_state`, takes its ID from that use and reports whether the timer
  fired on this pass, with `start` and `stop` actions, as the previous
  generation's `timer` had). Decide whether C gets a use call for timers too,
  now that one field can hold both the timer and its ID. [cleanup] {discuss}
- Add C++ macros that wrap a name in a generic lambda, so that it can be
  passed to `apply` and `lift`: one for an overloaded function (which can't
  be passed by name), one for a type's aggregate initialization and one for a
  member function. The previous generation had `ALIA_LAMBDIFY` and
  `ALIA_AGGREGATOR`, and `ALIA_MEM_FN` is still in
  `legacy/src/alia/core/signals/application.hpp`. [cleanup]
- Add an API for keeping state in external storage (see "External state" in
  [state.md](state.md)). [probe] {discuss}
- Include asynchronous results in frames, within a deadline (see "Asynchronous
  work within a frame" in [passes_and_effects.md](passes_and_effects.md)).
  [probe]
- Give the kernel a pass runner, so that it can deliver events (e.g., timer
  events) itself. The dispatch code in `kernel/flow/` actually depends on the
  UI system (`invoke_controller` sets up layout, output and styling), so the
  kernel can only decide when timers fire (see `alia/kernel/timing.h`) and has
  to leave delivery to the UI system. The layer above would supply a hook that
  sets up its own context around each pass. [cleanup] {discuss}
- Decide whether the kernel's event target gets a neutral name (it's
  `alia_element_id` now) and whether animation belongs in the kernel (see
  "Open questions" in [ids_and_routing.md](ids_and_routing.md)). [cleanup]
  {discuss}
- Name the classes of persistent data (observable state, private data and stage
  results) and state what a pass may write to each (see "What a pass may
  write" in [passes_and_effects.md](passes_and_effects.md)).
  [demo:memoization] {discuss}
- Design asynchronous results that arrive in a later frame (see
  [async.md](async.md)). This depends on routing and dirty tracking. [probe]
  {discuss}
  - Add the result store, keyed by path ID and validated by the value ID of
    the request's inputs.
  - Keep each waiting component's mark in its store entry, so that a recreated
    block is still told when its result arrives.
  - Settle the incarnation policy and how requests are cancelled.
  - Decide how a late result that a refresh pulls can change state (see
    "Deferred writes" in [async.md](async.md)).
- Define the checked mode: one switch and one way of reporting for the checks
  that catch contract violations (identity validation, the placement check,
  the branch-decision check, the memoization comparison and the others listed
  under "One checked mode" in [memory_safety.md](memory_safety.md)). [cleanup]
  {discuss}
  - Decide whether it's a build configuration or a switch on each system.
  - Sort the existing assertions into checks against wrong code and checks
    against wrong data, and keep the second kind on in every build.
  - Record the thread that drives each system, and assert it at the system's
    entry points. {atomic}
- Make the rest of the pooled memory visible to sanitizers (see "Pools that
  sanitizers can see" in [memory_safety.md](memory_safety.md)). [cleanup]
  - Poison layout nodes, placements and display list buffers when their
    contents are replaced.
  - Fill closed pass memory with a pattern in debug builds that have no
    sanitizer. {atomic}
- Decide whether a destroyed block's memory is released after the pass's
  effects have run, so that an effect posted earlier in the pass can't write
  to freed memory (see "Substrate pointers that are good through a pass's
  effects" in [memory_safety.md](memory_safety.md)). [cleanup] {discuss}
- Let effects describe themselves, so that the pass log can show what each
  pass posted. Effects are where the app's state actually changes, so this
  would explain most unexpected refreshes. Effects carry no label (see
  "Passes are mutation-free" in
  [passes_and_effects.md](passes_and_effects.md)). [cleanup] {discuss}
  - Replace the effect's `run` function with a pointer to a static ops struct
    that holds `run` and an optional `describe`, which writes a description
    of the effect. The effect header then shrinks to `{ops, next}`.
  - Have a write describe itself as the bytes that it writes and where. The
    pass log can then name the target with `alia_substrate_path_for_object`,
    which finds the substrate block that owns most state.
  - Have C++ state bindings describe their changes with their value type and
    the old and new values, when the type can be formatted.
  - Call `describe` only while the pass log is recording, before the effect
    runs (so that a write can show the old value) and before the pass's
    scratch arena is reset.
- Fix path IDs that collide when a block uses several mount points before
  beginning their blocks. `block_path_segment` takes the last field that the
  parent used to be the one that holds the block, so all of those blocks get
  the same segment. Either the traversal has to know the index of the field
  that holds the block, or a mount point has to be used right before its
  block begins (checked in development builds). (See "Path IDs" in
  [ids_and_routing.md](ids_and_routing.md).) [cleanup] {discuss}
- Fix erased value IDs that refer to freed memory. `value_id_erased` and the
  `post_*_erased` functions (in `signals/core.hpp`) make ID views of temporary
  IDs, and a view of a composite ID with a long leaf (e.g., a `std::string`)
  borrows the leaf's bytes. Decide where those bytes live: in the signal, or
  in the pass's scratch memory (which runs no destructors, so it would need a
  deep copy of the bytes rather than the typed ID). [cleanup] {discuss}
- Settle when signal writes and moves evaluate their targets and sources.
  Effects run after the pass, so anything that's resolved when an action is
  posted can be stale by then. [cleanup]
  - `subscript_signal` takes a pointer to its element when a write is posted,
    so the pointer dangles if an earlier effect replaces or resizes the
    container. {discuss}
  - `copy_action` takes the value out of a `move` signal when the action is
    posted, but the comments on `move` and `capture_signal_value` say that it's
    only accessed when the effect runs. {discuss}
- Stop `mask` and `mask_reads` from claiming that their signals are nonempty.
  Both keep the capabilities of the signal that they wrap, so a masked signal
  is accepted where a `nonempty_view` is required, and it can be read while it
  has no value. [cleanup] {discuss}
- Make `round_signal_writes` round integers. Its division truncates before the
  rounding is applied (e.g., 17 with a step of 10 gives 10). [cleanup]
  {atomic}
- Fix small problems in the base layer that nothing runs into yet. [cleanup]
  - Make `alia::milliseconds` multiply in 64 bits. It overflows above 4294 ms.
    {atomic}
  - Keep `alia_srgb8_from_hex` from reading past the end of strings that are
    too short. {atomic}
  - Make `alia_id_register_type` panic in every build when the table is full.
    It only asserts, so a release build writes past the end of the table.
    {atomic}
- Have the rest of the core's memory go through the memory system, or at least
  the default memory ops (see "Where memory comes from" in
  [memory.md](memory.md)), so that an app can control all of it. What's left is
  the standard containers in the kernel (the timer requests) and in the UI
  system (the typefaces and the event queue), and the storage for top-level
  objects (`alia_object_alloc`). The ones for animations have their own item
  below. [cleanup]
- Decide when sizes, offsets and counts are `size_t` and when they're
  `uint32_t`, and make the code consistent. Storing them as `uint32_t` seems
  right wherever there are a lot of them. The open question is parameters. A
  `size_t` parameter can be checked before it's narrowed, but it hides the
  limit, and it's pointless for values that are already 32 bits. [cleanup]
  {discuss}
  - Go through the use cases: lengths of text, sizes of draw command payloads,
    shader parameters and stack entries, and counts and offsets that come from
    our own data.
  - Make sure that nothing is narrowed without a check or a guarantee. The
    offsets of draw command payloads are, which is only safe while the cap of
    their pool is below 4 GB. `alia_stack_push` takes its size as a `uint16_t`,
    so a bigger one is cut off before it can be checked.
  - Fix the struct that mixes the two (`alia_display_list`).
- Make every C++ API header compile on its own, and add a test that checks it.
  Eight don't, since `alia/ui/layout/api.hpp` doesn't include
  `alia/impl/events.hpp`. Others depend on private headers (in `core/src`)
  through `alia/kernel/animation.hpp` and `alia/impl/events.hpp`. [cleanup]

## Component traversal

The routing design is in [ids_and_routing.md](ids_and_routing.md), and the
plans for memoization are under "What reruns when" in
[passes_and_effects.md](passes_and_effects.md).

- Design the skippable scope as one primitive that covers refresh, placements
  and display list output, before routing, memoization, culling and
  virtualization each grow their own form of skipping (see "Skipping and
  placement structure" in [layout.md](layout.md) and "Retained fragments" in
  [display_lists.md](display_lists.md)). [demo:memoization] {discuss}
- Design backward dependencies as one concept (a read of a later stage's
  result that's registered, verified and marks its reader dirty on failure),
  covering incomplete refreshes, layout assumptions, state assumptions,
  downstream components, box readers and "last measured" slots (see "Backward
  dependencies" in [passes_and_effects.md](passes_and_effects.md)). [cleanup]
  {discuss}
  - Cover a component whose contents' styles depend on its interaction states.
    It uses the state as of the refresh and marks itself dirty when the state
    changes (see "States and contents" in [style_model.md](style_model.md)).
    The style rebuild does this ad hoc first.
  - Replace the UI system's cap of 100 refresh passes. Discovery needs no
    cap, but development builds should report a block that's discovered on a
    pass after one that discovered something and changed nothing. Refreshes
    that are repeated for failed assumptions need a budget, after which the
    last pass's output is used and the system stays dirty. The refresh event
    then has to say why a pass is incomplete.
- Decide whether the effects that a refresh's last pass posts should leave the
  system dirty. The UI system clears the dirty flag when a refresh finishes,
  so the state that they change isn't refreshed until something else marks
  it (see "Open questions" in [passes_and_effects.md](passes_and_effects.md)).
  {discuss}
- Implement targeted routing. [demo:memoization]
- Add dirty tracking through the routing table (see "Dirty tracking" in
  [passes_and_effects.md](passes_and_effects.md)). [demo:memoization]
  - Add dirty bits to routing table entries, marked by route ID and instance
    ID and propagated through parent links.
  - Replace the system-wide dirty flag (except for external state changes).
  - Remove the unused `component_container` remnants (in `kernel/flow/` and
    `alia/impl/events.hpp`). {atomic}
- Add memoization. [demo:memoization]
  - Design the memoization API in C and C++. {discuss}
  - Implement memoized components as routing nodes.
  - In development builds, rerun components that were skipped and compare what
    they produce with what was kept, to catch undeclared inputs (see "Memoized
    components" in [passes_and_effects.md](passes_and_effects.md)).
- Settle the precise rerun semantics once targeted routing and direct
  invocation exist, and write them up as "what reruns when".
  [demo:memoization] {discuss}
- Investigate direct invocation of demarcated subcomponents (see "Direct
  invocation" in [passes_and_effects.md](passes_and_effects.md)). [probe]
- Investigate downstream components (see the glossary): components that run
  after the upstream results that they read (e.g., layout and hover tracking)
  are final, so that those reads are inputs rather than assumptions. Pointer
  motion would then only rerun the downstream component, through direct
  invocation. Note that it can still make assumptions about its own results
  (e.g., hover within its own elements). [probe] {discuss}
  - Give downstream content a slot in the upstream layout, whose size is
    decided upstream, so that the content can't push back. (Without one, the
    pass log overlay's former graph was a cycle: its text width set the
    graph's width, which decided the hovered frame, which decided the text. It
    only worked because the text had fixed field widths.) The app chooses one
    of three kinds for each slot. A fixed or declared slot has an explicit
    size, or one measured from a worst-case template. (Ordinary size options
    already cover this.) A detached slot is outside the main layout. (This
    exists already.) A last measured slot has the size that the content needed
    last time, as a layout assumption with hysteresis. (This needs layout
    assumptions.) It's always correct, so it's the natural default.
- Draw the frame pipeline (stages, what each one reads and produces, and where
  assumptions and downstream components fit). [cleanup]
- Add culling (skipping subtrees that aren't relevant to the current event).
  [probe]
- Add virtualization (see "Staging" in
  [virtualization.md](virtualization.md)). [demo:virtualization]
  - Implement output culling.
  - Implement fixed-size virtual lists.
  - Implement variable-size virtual lists (with scroll anchors, a size cache
    and layout assumptions). [probe]
  - Implement virtual grids. [probe]

## Input and focus

- Unify pointer events across device types (mouse, touch and pen). [art:r1]
- Reinstate the pointer-related steps of the update loop (hover tracking, cursor
  resolution with capture priority, tooltips, pointer gain and loss
  notifications). See [passes_and_effects.md](passes_and_effects.md). [viz:r2]
- Add camera controls (pan and zoom) for canvases, with mouse and touch input.
  [viz:r2, art:r2]
- Sort out focus navigation (Tab and Shift+Tab) and how focus is rendered.
  [demo:forms]
  - Track whether the focus should be shown, for the `focus_visible` state
    (the rule behind CSS's `:focus-visible`: the keyboard was used last, the
    focus is in something that takes typing, or code moved the focus after
    keyboard use).
- Refactor the "standard" keyboard shortcuts into a general utility that works
  on normal events. [cleanup]
- Separate key repeats from initial key presses. `alia_key_input` doesn't say
  whether a press is a repeat, although every driver can tell (GLFW's
  `GLFW_REPEAT`, the DOM's `repeat` and bit 30 of `lParam` on Win32). The
  hosts only use this for their own shortcuts. Decide whether a repeat is a
  flag on the key press event or an event of its own, so that handlers that
  toggle or trigger actions can ignore repeats. (This was GitHub issue #75.)
  [cleanup] {discuss}
- Sort out event dispatch, targeting and IDs, and clean up `events.hpp`.
  [cleanup] {discuss}
- Rework event classification as described under "Pass types and event
  properties" in [passes_and_effects.md](passes_and_effects.md), after layout
  is separated from refresh. Also decide what `FOCUS_RECOVERY` is (or remove
  it, since it's unused). [cleanup]
- Add state assumptions, so that a refresh that reads the hovered, focused or
  active element reruns when that element changes, the way layout assumptions
  work for layout results. This would remove the need for widgets to call
  `alia_ui_mark_dirty` when hovering changes what they show. [cleanup]
  {discuss}
  - Record which element IDs were read, so that a change of hovered element
    only causes a refresh when the old or new one was read. This saves
    refreshes even without targeted routing. The record can be conservative:
    by default, one contiguous range of element IDs, with scoped hints to
    start new ranges and a small fixed set of ranges that merge when it fills.
    (Check that element IDs come out roughly in traversal order, so that a
    list's items form a tight range.)
  - Decide how to handle reads of the pointer position within an element,
    which any motion invalidates while the element is hovered. Simple widgets
    can quantize their reads (e.g., to the column under the pointer). Heavy
    cases (e.g., a readout of the values under the pointer in an image) are
    better served by downstream components (see "Component traversal").
- Deliver the pointer leaving the window as an event.
  `alia_ui_enqueue_mouse_loss` changes the input state right away, so motion
  that's still in the queue puts the pointer back inside the window when it's
  processed, and whatever was under it stays hovered. [cleanup] {atomic}
- Remove the disabled code in `ui/system/api.cpp` (two `#if 0` blocks and two
  unused functions). The old focus navigation is in there, so keep that part
  until its replacement exists, or move it to `legacy/`. [cleanup]

## Layout

The layout model and its planned work are described in [layout.md](layout.md).

- Separate layout emission from the refresh pass, making layout its own
  pipeline stage that can be invalidated independently. [demo:memoization]
  - Decide whether layout is a separate pass over component code or a retained
    specification for marked scopes that's re-measured without rerunning
    component code (see "Separating layout from refresh" in
    [layout.md](layout.md)). {discuss}
  - Make layout emission its own pipeline stage with its own event.
  - Make layout own (or keep alive) the inputs that it measures, like prepared
    text blocks.
  - Decide which units layout resolves in. Sizes are converted to physical
    pixels at emission, which a retained specification can't resolve again at
    a new magnification (see "Open questions" in [layout.md](layout.md)).
    {discuss}
  - Work out how skipped scopes skip their placements (see "Skipping and
    placement structure" in [layout.md](layout.md)). {discuss}
- Add a primitive for snapshotting external data on refresh passes: a
  substrate value that a component updates from outside data (e.g., a log, a
  clock or a device) on refresh passes and only reads on other passes.
  Component code that polls outside data currently has to follow that rule by
  convention (see "External state changes" in
  [passes_and_effects.md](passes_and_effects.md)). The pass log overlay does
  it by hand (`if (is_refresh_event(ctx)) update(...)`) and needs comments to
  explain why its output only changes on refresh passes. Text buffers already
  absorb the rule for text. [cleanup] {discuss}
- Add loops over changing lists to the C++ API, on top of keyed blocks. Code
  that needs one has to call the C ABI or use a fixed number of slots (as the
  style model lab's viewer does). [cleanup] {discuss}
- Check in development builds that non-refresh passes consume the placements
  that the last refresh emitted (see "Skipping and placement structure" in
  [layout.md](layout.md)). A mismatch currently fails far from its cause. When
  the pass log overlay changed its own state in the middle of an input pass, a
  text leaf read a garbage fragment count and allocated until the placement
  pool's 64 MB cap, so it surfaced as a "pool exhausted" panic. The same kind
  of panic came back later and couldn't be reproduced. Two more ways to cause
  a mismatch turned up while looking for it: timer events were delivered
  without refreshing or resolving layout first, and the shell's F8 key toggled
  the overlay in the middle of a pass. (Both are fixed. The widgets sandbox
  now writes a minidump when a pool is exhausted.) The style model lab's viewer
  made the same mistake as the overlay, by changing what it emits as soon as it
  detected a click rather than posting an action. [cleanup]
- Report the right baseline for a row whose only baseline is that of a child
  that's at the top or bottom of it. It's reported as if the child were
  centered, since a child doesn't tell its parent how it's aligned. It only
  matters if something else makes the row taller. [cleanup] {discuss}
- Implement layout assumptions, with hysteresis, cycle detection and an
  iteration cap (see "Layout assumptions" in [layout.md](layout.md)).
  [demo:layout-assumptions]
- Finish adding natural sizes to layout (see "Natural sizes" in
  [layout.md](layout.md), which has the design, the migration steps that are
  left and the open questions). The open questions are best settled before the
  protocol has outside users. [probe] {discuss}
  - Add text that truncates with an ellipsis.
  - Decide whether to switch to the simpler model for sharing space (see "A
    simpler model for sharing space" there). It should be prototyped and
    measured first. {discuss}
- Measure how often layout wrapper nodes occur in realistic UIs and what it
  would cost to fold the common ones into ordinary nodes (see "Wrapper
  frequency" in [layout.md](layout.md)). [probe]
- Let a text node outside of a flow wrap by itself, so that a label doesn't
  need a flow of its own. If its width fits the whole text, it would act like
  plain text and emit no fragments. Only the labels of checkboxes, radio
  buttons, toggle switches and node expanders use flows today. For a label of
  one, three or ten words, that costs about 110, 140 or 275 ns more than plain
  text does (for a refresh, a resolve and a spatial pass, with MSVC). This is
  only worth doing if a profile of a real application points there. [probe]
- Make layout nodes smaller by giving them a type index instead of a vtable
  pointer and 32-bit offsets instead of pointers to each other. In a prototype
  (with MSVC), nodes took about 20% less memory in the application screens and
  refreshing those was 12 to 26% faster. Resolving was 0 to 5% slower, so the
  point isn't faster dispatch. The index should look up a table of functions,
  since a `switch` over the types was 2 to 32% slower than vtables. Offsets
  would also let a subtree be copied or retained as a block (see "Separating
  layout from refresh" in [layout.md](layout.md)). [probe] {discuss}
  - Decide how custom nodes work (e.g., one index that's reserved for nodes
    that carry a vtable pointer of their own, so that nothing has to be
    registered).
  - Decide what offsets are relative to. The layout contexts could carry the
    base address of the node arena, but the root of a detached tree is stored
    outside of it.
- Come up with a consistent story for layout nodes that only lay out a single
  child. The wrappers (insets, margins, growth overrides, minimum sizes and
  `clamped`) measure and place only their first child. A layout root (the
  main tree, a detached tree or a popup) only places its first node, and Debug
  builds assert on any others. Content
  with several top-level nodes gets a column from the shell, and a button's
  content gets a row from the button, but panels (and any other component that
  takes content) will hit the same problem. It's hard to avoid in an immediate
  mode API, where the caller's content can emit any number of nodes. The
  options include a default container that every content scope gets, an
  assertion in every single-child node, and making the wrappers flags or
  options on ordinary containers (see "Wrapper frequency" in
  [layout.md](layout.md)). [cleanup] {discuss}
- Decide whether to offer `scoped_` RAII forms of containers in C++ alongside
  the lambda forms (see "Scoping" in [cpp_api.md](cpp_api.md)). Settle it as
  one convention for every construct with content (e.g., a scoped row could
  hand out its box), rather than for each one separately. The function form
  of conditionals and switches (see "Build on conditionals" under "Kernel")
  is a guard object that serves as either form, depending on whether it's
  kept in a variable, so it's a model for the others. [cleanup] {discuss}
- Merge container options and layout options into one pack type, so that
  `column(ctx, gap(8) | margin(8))` works. The packs already track the slots
  that they fill, so a function can reject the slots that it doesn't use with
  a `static_assert` (as grids already do for flags). [cleanup]
- Decide if the blog's substrate view should fit its frame to its content now
  that a scroll view can ask for that (see `preferred_height` under "Embedding
  on the web" in [platform.md](platform.md)). It reserves a fixed height
  instead, which keeps the post from moving when nodes are expanded.
  [demo:sandbox] {discuss}

## Text

The text engines and the goals for their interface are described in
[text.md](text.md).

- Consider a font metric for the advance width of `0` (like CSS's `ch`
  unit), so that layouts can be sized in characters (e.g., the columns of a
  monospace tool). Font metrics only have vertical measurements now.
  [demo:inspector] {discuss}
- Add hit testing, caret positions and selection bounds to the text engine
  interface. [demo:forms]
  - Design the additions to the interface. {discuss}
  - Implement them in the MSDF engine.
  - Implement them in the DOM text engine (if text controls on DOM surfaces
    aren't native).
- Add a single-line text control. [demo:forms]
  - Decide whether text controls on DOM surfaces are native inputs. {discuss}
  - Design the C ABI and C++ API (value signal, editing state and focus).
    {discuss}
  - Implement caret movement and insertion and deletion of text.
  - Implement selection with the pointer and the keyboard.
  - Implement the clipboard (copy, cut and paste).
  - Add undo and redo within the control.
  - Style the control (focus, disabled and invalid states).
- Let text on DOM surfaces be selected and copied with the browser's selection
  (see "Probe: selectable text on DOM surfaces" in [text.md](text.md)).
  [probe]
  - Present each selectable block as one DOM element, with its runs in
    reading order and real spaces and line breaks between them (see "Revisit
    emitting a DOM text node per word").
  - Let a drag from empty space beside text start a selection.
  - Clear the selection when a control is pressed.
  - Add a C++ wrapper for `alia_text_selection_push`.
  - Add a "control scope" helper for custom clickable controls that turns
    selection off for their labels, as `button` and the labeled controls do
    for their own (see "Marking selectable text" in [text.md](text.md)).
- Segment DOM text properly (e.g., with `Intl.Segmenter`). [probe]
- Revisit emitting a DOM text node per word. [probe] {discuss}
- Fix baselines on DOM surfaces that are off by a fraction of a pixel because
  of rounded canvas metrics. [cleanup]
- Get the text engine interface ready for full text engines, with shaping and
  right-to-left text (see "Supporting full text engines" in
  [text.md](text.md)). [cleanup]
  - Settle the design. {discuss}
  - Give segments their own heights, and describe text to engines with a
    struct.
  - Let segments and other flow content say that a line can't break before them,
    so that lines don't break between a word and the punctuation after it.
  - Resolve the direction of text in flows and reorder their lines.
  - Let nested flows and other flow content be given a direction.
  - Write a lab with a HarfBuzz engine that measures and lays out text, but
    doesn't draw glyphs. [probe]
- Support input methods (IME). [probe]
- Cache text layout and draw commands. [cleanup]
- Test text with newlines. [cleanup] {atomic}
- Make invalid UTF-8 visible (e.g., as U+FFFD, like browsers do). It currently
  disappears, which is confusing. One way to get it is to write characters as
  escapes (e.g., `\u00e9`) and compile with MSVC without `/utf-8`. [cleanup]
- Improve the C++ API for fonts and text colors (e.g., palette indices).
  [cleanup]
- Find out why text scales differently from other geometry when moving between
  monitors. (Is the DPI scale applied twice?) [cleanup]
- Port the rest of the C++ text utilities from `legacy/` (duplex text signals,
  conversions from text, and a way for other types to convert to text, which
  legacy did through `to_string` and `from_string`). Formatted text is
  `alia_snprintf` (and `format` in C++), and `as_text` converts numbers.
  [cleanup]
- Consider C ABI calls that write numbers into text buffers with
  `std::to_chars` (as `as_text` does in C++), so C call sites can skip parsing
  a format string. [cleanup] {discuss}
- Add a C++ signal for string views (text that the caller owns and versions),
  so strings that aren't literals can be passed to `format` without a copy.
  [cleanup] {discuss}
- Let text input signals have no value (e.g., for `format` when a signal
  argument has none). Empty text stands in for now. [cleanup] {discuss}

## Display lists, surfaces, renderers and platforms

The design is described in [display_lists.md](display_lists.md).

- Let scrims (translucent fills that push whatever is under them away from the
  text color) specify their strength perceptually and resolve the alpha
  through the palette and style system. Blending stays in linear light, which
  keeps edge smoothing correct, but it means that a black scrim at alpha 200
  scales every Oklab lightness by 0.6, so light content stays light under it.
  (This is why the pass log overlay's panel looked like it was under the
  sandbox's buttons.) Click flares already resolve their alpha from a
  lightness step with `alia_oklch_overlay_alpha`, measured against SURFACE,
  since that's their backdrop. A scrim's backdrop is unknown, so it might be
  measured against the text color instead (the worst case for the scrim's
  job). The pass log overlay's panel would be the first user. (Until then,
  it's opaque as a workaround.) [probe] {discuss}
- Add path primitives: filled and stroked polygons and curves. The substrate
  view wants a diamond to mark key scopes, curves that join keyed blocks'
  lines to their scopes' lines and chevrons for its expanders (see
  [inspection.md](inspection.md)), and none of those can be drawn with
  boxes, equilateral triangles and squircles. Each renderer would need to
  rasterize them, and DOM surfaces would need an equivalent (e.g., SVG or
  `clip-path` polygons). [probe] {discuss}
- Add backdrop materials, which sample what's already drawn under them (like
  CSS `backdrop-filter`). They're the only way to dim content evenly
  regardless of what it is (since that isn't linear in the pixel underneath,
  which is all that blending can do), and they make frosted glass possible.
  The idea so far is that when the batcher reaches a Z level that has backdrop
  commands (which it would know from a flag on their materials), the renderer
  snapshots the target before drawing anything at that level, and every
  backdrop at that level samples the same snapshot. A blur could be done once
  per level, on a downsampled snapshot. The cost would then scale with the
  number of such levels rather than the number of panels. The contract would
  be that a backdrop sees everything strictly below its Z, so overlapping
  backdrops at the same Z don't see each other. A snapshot is close to a draw
  target that the renderer fills by copying rather than by drawing, so this
  should share the draw target machinery (including sampling targets as
  images, as [gpu_images.md](gpu_images.md) proposes). A backdrop inside a
  draw target (e.g., in a group faded by an opacity scope) only sees that
  target. CSS has the same limit (opacity and filters create a "backdrop
  root"), and fading the backdrop by animating its resolved strength instead
  would avoid it. DOM surfaces could map backdrops onto CSS `backdrop-filter`.
  Backdrops don't need to see across surfaces, since a GPU surface nested in a
  DOM surface is usually opaque, and a canvas can't read the DOM content under
  it anyway. [probe] {discuss}
- Check that scroll positions survive a change in `devicePixelRatio` on the
  web. The DOM driver keeps the offsets that the browser last reported in
  device pixels, so they're stale until the next scroll event. [cleanup]
- Decide whether shaders should see their surface size in device pixels or
  logical pixels. Since the web now renders GPU surfaces at the device
  resolution, a shader that works in pixels looks different at different
  ratios. [art:r1] {discuss}
- Add custom hit testing within elements, with a stock point set callback (see
  "Custom hit testing within an element" in
  [display_lists.md](display_lists.md)). [viz:r2]
- Add transform and opacity scopes to the display list, with hit testing
  through transforms (see "Transform and opacity scopes" in
  [display_lists.md](display_lists.md)). Camera controls for canvases with
  widgets in them depend on this. [viz:r2] {discuss}
- Keep the display list fragments of skipped scopes and splice them into the
  next list (see "Retained fragments" in
  [display_lists.md](display_lists.md)). This follows the design of the
  skippable scope under "Component traversal". [probe]
- Let input name a surface and a point within it, and let the platform place a
  surface outside its parent's frame (see "Surfaces outside their parent's
  frame" in [display_lists.md](display_lists.md)). [probe] {discuss}
- Add a box list primitive: one command whose payload is an array of boxes
  (each with its own rectangle and paint) in the frame arena, with one z-index
  and one draw ID for the whole list. GPU renderers can draw it as instances.
  It suits data-heavy views (graphs, timelines and heat maps). The pass log
  overlay's timeline strip would be a first user, although it currently keeps
  its command count down by merging frames into runs. Before building it,
  measure whether command count is really where the time goes in such views.
  (The alternative of rasterizing a view into an image when it changes would
  need dynamic image upload.) [probe]
- Replace the renderer's MSDF hooks with GPU images (see
  [gpu_images.md](gpu_images.md)). This is best done before a WebGPU renderer
  is written. [cleanup]
- Have the asset builder produce the tables that the MSDF engine uses (the
  glyphs' boxes and texture coordinates, and the page table for looking them
  up), so that the engine can point to them, as it does for kerning. The engine
  builds them when it's created, which takes no time to speak of, but it means
  that each font's glyphs are stored twice. That's about 10 KB for a stock font
  and 860 KB for one with 21,000 glyphs. This changes the format of font
  descriptions, which GPU images probably will too, so it's best done along
  with them. Descriptions that are written by hand (e.g., in tests) or loaded
  at run time would need a function that builds the tables. [cleanup]
- Add a WebGPU renderer, and keep the GL renderer as the WebGL2 fallback.
  [probe]
- Only redraw surfaces whose content changed. This is one layer of "Minimal
  redraw" in [display_lists.md](display_lists.md), which the next five items
  come from. [cleanup]
- Measure where the time goes in a frame of a running animation (the passes,
  rendering and presenting), using the pass log, before choosing which layer
  of minimal redraw to build first. [probe] {atomic}
- Add a box to draw command headers that bounds what each command paints,
  supplied by whoever emits the command (see "Bounds on draw commands" in
  [display_lists.md](display_lists.md)). Damage, culling and retained
  fragments need it, and it's best added along with the other changes to the
  display list format. [probe] {discuss}
  - Consider a min/max companion to `alia_box` for loops that accumulate
    bounds. It has an empty value, unions and overlap tests are simple, and
    repeated unions don't drift from rounding. It would only be a working type
    (interfaces and stored results keep using `alia_box`), with a name that
    says how it differs (e.g., `alia_minmax_box` rather than `alia_rect`).
    {discuss}
- Let the display list describe values that vary with time, so that an
  animation frame needs no pass (see "Values that vary with time" in
  [display_lists.md](display_lists.md) and "Animations evaluated at render
  time" in [animation.md](animation.md)). This may become critical for `art`
  on phones, where a shader's time input would otherwise run a whole frame of
  passes at the display rate. [probe] {discuss}
  - Decide how a command marks a value as varying with time (patches over the
    payloads or animated forms of each material's payload) and whether hit
    testing follows such values. {discuss}
  - Report a needed render separately from a needed update, with the time
    until which it's needed, and have the hosts and the shell's frame function
    render without updating (see "Frames that only render" in
    [passes_and_effects.md](passes_and_effects.md)).
  - Once the fades of components don't need refreshes, add a flag to buttons
    (e.g., `ALIA_BUTTON_CONTENT_ONLY_USES_TEXT_COLOR`) for contents that use no
    styles of their own, only plain text. Hovering such a button then needs no
    refresh at all (see "States and contents" in
    [style_model.md](style_model.md)).
  - Give shaders a time input as the first periodic value.
  - Let transition and flare queries return their trajectories.
  - Map trajectories onto CSS transitions and animations in the DOM driver.
- Report damage for each GPU surface from retained fragments, and use it in
  one renderer to see what it saves (see "Damage" in
  [display_lists.md](display_lists.md)). [probe]
- Let renderers keep draw targets whose content didn't change (see "Kept draw
  targets" in [display_lists.md](display_lists.md)). Playback over a plot with
  thousands of spots is the motivating case. [probe]
- Do other startup work while the GPU device is being created, by putting one or
  the other on a worker thread. Device creation (mostly the GPU driver loading)
  is the largest part of desktop startup. [probe]
  - Unpack the font atlas, which takes about 26 ms for the `latin` set (see
    "Font sets" in [assets.md](assets.md)). Only the upload needs the device.
  - Find out what else could overlap with it (e.g., building the glyph tables,
    the first refresh and layout, or work that the app supplies).
  - Decide what to do on the web, where threads need special HTTP headers.
- Separate building a display list from presenting it. (Currently, the
  platform is synchronized inside `build_display_list`.) [probe]
- Hand keyboard focus between embedded GPU surfaces and the platform's tab
  order. [cleanup]
- Make native scrollbars suit the theme where CSS `scrollbar-color` doesn't
  apply. That's mainly Safari (which may not support it) and possibly overlay
  scrollbars on macOS and iOS. Test on a Mac to see which of these is needed.
  [demo:sandbox]
  - Set CSS `color-scheme` from whether the theme is dark
    (`alia_style_lightness_mode`), so that the browser at least picks light or
    dark scrollbars. (This is per element, so scroll containers in inverse
    sections can get the other scheme.)
  - Style the scrollbars with `::-webkit-scrollbar` rules that read the colors
    from CSS variables. Note that those rules change the scrollbar's
    thickness, so the gutter must be measured with them in place.
- Record a Z index in `alia_display_scroll`, as `alia_display_surface` does.
  The DOM driver stacks a scroll container as a unit, and it currently has to
  infer the container's layer from the lowest Z index in its content. [cleanup]
  {discuss}
- Decide whether the DOM renderer should destroy the nodes of deactivated
  blocks before the walk (see "Open questions" in
  [display_lists.md](display_lists.md)). [cleanup] {discuss}
- Decide how custom materials work on DOM surfaces. [probe] {discuss}
- Warn in development builds when a renderer skips commands for a material it
  doesn't support. [cleanup] {atomic}
- Document draw targets as part of the drawing contract rather than as one
  material among many. [cleanup]
- Write a display list validator (offsets and counts in range, scopes
  balanced, references that resolve), and run it in checked builds before a
  list is handed to a renderer or a platform (see "Verifying data from outside
  the binary" in [memory_safety.md](memory_safety.md)). [cleanup]
- Give elements a semantics record (role, label, state, value and
  relationships) in a side array, while the display list format is in flux
  (see "Semantics for elements" in [display_lists.md](display_lists.md)).
  Tests, agents, the inspector and native widgets on DOM surfaces need it as
  well as accessibility. [probe] {discuss}
  - Have the built-in widgets supply it.
  - Decide how GPU surfaces expose accessibility.
  - Prototype ARIA attributes on DOM surfaces.
- Settle how commands at the same Z are ordered. The design says that paint
  order breaks Z ties, but `alia_draw_batch_surface` sorts by clip and material
  before paint order, so overlapping commands with different materials can be
  drawn in the wrong order (see [display_lists.md](display_lists.md)).
  [cleanup] {discuss}
- Track each pointer separately in the web host. It keeps one flag for whether
  it has the capture (and one set of held buttons), so several pointers at once
  can confuse it, and taps of two fingers close together count as a double
  click. This is part of unifying pointer events (see "Input and focus").
  [cleanup]
- Handle failures of `Present` in the Win32 host, including a lost device. Its
  result is ignored, so the window would just stop updating. Decide whether the
  renderer can recreate its device or the app is told to. [cleanup] {discuss}
- Clip user shaders in the GL renderer, as the D3D11 renderer does. [cleanup]
  {atomic}
- Check that GL shader programs link, and don't go on to use a shader that
  failed to compile. (Compile errors are printed but otherwise ignored.)
  [cleanup] {atomic}
- Destroy the UI system before the renderer that it refers to in
  `alia_app_destroy`. [cleanup] {atomic}
- Initialize the UI system's DPI. It's undefined until a host sets it.
  [cleanup] {atomic}

## UI library

- Draw icons through the active text engine instead of through MSDF-specific
  calls. [demo:sandbox]
  - Draw the checkbox glyph through the text engine, and look it up once
    rather than every frame.
  - Draw the remaining UI icons through the text engine.
- Pull the pressable box out of the button (the box, the input handling and
  the focus ring, without the colors or the row), so that selectable rows and
  clickable cards can use it. [art:r1] {discuss}
- Make panels real containers, once the new style system is in (see "Rebuild"
  under "Styling and visual effects"). The style model lab has a draft. A
  panel provides the structure, the padding and the layout (a row or a column),
  and the scope that it's given decides how it looks. [art:r1]
  - Decide what they do about pointer events. If they don't register a hit
    region, clicks on a panel's background fall through to whatever is under
    it. That matters for popups, which otherwise need their own. {discuss}
- List the widgets that the examples need, and add an item for each one that's
  missing. [demo:sandbox] {discuss}
- Have controls return a small result with `activated` and the control's
  element ID, so that callers can attach context menus, tooltips and popups
  with the generic detectors, while the control still decides what activates
  it (e.g., the keyboard, or nothing while it's disabled). Most C ABI widgets
  return an element ID, while the button and the collapsible return a `bool`
  (with a TODO on the collapsible in `alia/abi/ui/library.h`). (See "Passes
  are mutation-free" in [passes_and_effects.md](passes_and_effects.md) for
  why the button doesn't report right clicks.) [cleanup] {discuss}
- Finish the dropdown prototype.
- Add tabs.
- Add bordered buttons.
- Add a C++ handle for custom elements (e.g., `alia::element`) that does the
  per-pass work itself. It claims the element's ID, registers its region on
  output passes, answers hover and pointer queries on input passes, and gives
  drawing code a draw context. (An element with overlapping children can use a
  zstack container instead.) [cleanup]
  - Give pass-specific handlers a restricted context through macros in the
    style of `ALIA_IF_` (e.g., `ALIA_ON_DRAW (element) { ... }`). The
    macros shadow `ctx`, so that using the substrate inside a handler is a
    compile-time error, and they silence the shadowing warnings locally.
  - Give the draw context the element's box, its z-index and a draw ID
    counter, and nothing that reaches input state or layout.
  - Lock the substrate while a handler runs in debug builds, and assert on any
    use of it, with a message that names the cause. This catches the escapes
    that shadowing can't (e.g., a captured outer context or a helper that
    claims state and writes it in one step). Note that side effects are a
    separate capability. Writing through references that were claimed before
    the handler is fine.
- Review the default light and dark themes in the sample shell, on both
  renderers, and fix what looks off. [demo:sandbox]
- Consider a checkbox on a transparent background (essentially an inverted
  icon). [probe]
- Revisit how the disabled state of a checkbox's empty fill is derived. (It's
  currently forced to `alia_color_op_none` because fading it toward the page
  color would paint a wash.) [cleanup]
- Clean up the code for palette headers and generation, sliders, radio
  buttons, node expanders, checkboxes, scrolling, scrollbar rendering and
  color selection, the renderer op, the effects API and the shell. [cleanup]
- Add assertions for misuse (e.g., multiple children in a single-child
  wrapper). [cleanup]
- Investigate why the first-click flare is off (only on one laptop so far).
  [cleanup]
- Split `alia/abi/ui/library.h` (over 1,300 lines) into a header for each
  widget and one for scrolling, as the C++ API's headers and the
  implementation files already are. [cleanup]
- Switch the library's leaf widgets (e.g., the separator, checkbox and radio
  button) to `alia_layout_leaf`, which does the emit-or-consume step that each
  of them writes out by hand. [cleanup]
- Make a scroll region acknowledge the keys that it uses, so that nested
  regions don't all scroll on one key press. Keys that it can't use (e.g.,
  because it's already at its end) should go on to the region around it.
  [cleanup] {atomic}
- Keep the space that `ALIA_SCROLL_VIEW_RESERVE_X` and `_Y` ask for when the
  content fits. Placement starts with the reserved scrollbars and then drops
  them, and vertical measurement leaves out the horizontal gutter. [cleanup]
  {atomic}
- Finish vertical sliders. [cleanup]
  - Give them a vertical default size. They use the horizontal one. {atomic}
  - Decide which end of a vertical slider is its minimum. Dragging puts it at
    the top, and the arrow keys assume that it's at the bottom. {discuss}
- Let the toggle switch take a null value, as the checkbox and the radio button
  do. [cleanup] {atomic}

## Styling and visual effects

The style system is due to be rebuilt around named formulas (including
recipes) that any scope can redefine. The goals and vocabulary are in
[styling.md](styling.md), the design is in [style_model.md](style_model.md),
and what exists now is in
[style_environment.md](style_environment.md) and
[resolved_styles.md](resolved_styles.md).

- Rebuild the style system, following "Migration" in
  [style_model.md](style_model.md). [cleanup]
  - Settle the steps that formulas are made of (see "Formula steps" there) and
    what's left of the vocabulary (including sunken areas and the reach of a
    new `surface`). {discuss}
  - Try what's left under "Refinements to try" there in the style model lab.
    [probe]
  - Build the rest of the first version in the core (see "Migration" there for
    the pieces and what they cover), and measure what a theme switch, `raised`,
    an inline override and a live value cost. The button marks itself dirty
    when hovering changes its contents' scope, as an ad hoc backward dependency
    for now.
  - Mark the UI dirty when a mouse button is pressed or released. The button's
    state changes after the event is delivered, so if the app's state is
    tracked, a button whose contents follow it would show a press one frame
    late.
  - Port the other widgets and delete `ui/old_styling/`.
  - Once color programs are gone (or no longer need their steps to be next to
    each other), let the pool for general scratch grow without virtual memory.
    Until then, it stays at a fixed 1 MB on the web, since a chunked pool could
    put a gap between two steps, and only an assertion checks for that (see
    "Arenas and stacks" in [memory.md](memory.md)).
  - Add a basic style viewer: pick a widget and trace a value back to what it's
    derived from. (The style model lab has one.)
  - Fall back to the definition that was replaced when one has an error. This
    needs a way to report an error without stopping.
  - Check that each formula has the type of the symbol that it defines, using
    the operand and result types in `ALIA_STYLE_OPS`. Every symbol's type is
    declared, so a formula's type is known without running it, and `previous`
    has the type of what it replaces. Formulas written in C++ are checked at
    compile time. Nothing says yet when the others are checked. The candidates
    are when a declaration that's written in C is first used (in development
    builds, since no compiler checks that data) and when a theme file is loaded
    (as an error that falls back like any other). {discuss}
  - Extend the viewer with a sheet for each named style, the list of what uses a
    symbol and links to the source. Show light and dark side by side if it's
    cheap to do.
- Bake styles: record the store in an instrumented run, load it at startup,
  report misses, and allow the evaluator to be left out (see "Baking" in
  [style_model.md](style_model.md)). [probe] {discuss}
- Design theme files, reloading them while the application runs, and an editor
  built on the style viewer (see "Theme files and the editor" in
  [style_model.md](style_model.md)). [probe] {discuss}
- Support layout that depends on interaction states, through the same refresh
  on a change of state as a component's contents (see "States that affect more
  than paint" in [style_model.md](style_model.md)), along with the pipeline's
  other backward dependencies. [cleanup] {discuss}
- Make the default formulas work where two accents meet (e.g., a danger badge
  on a primary button, which is nearly invisible against it now). An
  operation that takes both contrast limits at once is the candidate, since a
  fill that meets both existed in every failing case that was checked. See
  "Default formulas" in [styling.md](styling.md). {discuss}
- Have `alia_palette_spec_guess_roles` prefer an accent that isn't red for the
  primary and count very light or dark tints as grays (see "Pasted palettes"
  in [styling.md](styling.md)). [cleanup] {atomic}
- Mark the UI dirty when the style seeds change. `alia_style_generate_defaults`
  currently takes a new environment serial number and metrics revision but
  doesn't mark the UI dirty, unlike the other root setters. [cleanup] {atomic}
- Add palette switching to the sample shell's controls. [art:r1]
- Verify color programs when they enter the system (known ops, operand ranges,
  stack depths and spans within their step regions), so that a malformed
  program can't overrun the evaluator's stacks in a release build (see
  "Verifying data from outside the binary" in
  [memory_safety.md](memory_safety.md)). A step region's length has to travel
  with its base pointer for this. [cleanup] {discuss}
- Report the problems that completion finds in the palettes that `alia_app`
  completes (e.g., in the browser's console when an embedder gives colors
  with too little contrast). `alia_app` currently ignores them. [cleanup]
- Give palettes a range of categorical (series) colors for charts and other
  data, which have no meaning of their own (unlike the accent and danger
  slots). Hues spread evenly around the circle (tried in the pass log overlay)
  clashed with the palette, so the overlay reuses the accent slots and shifts
  their lightness where related kinds share one (`kind_color` in
  `platform/shell/src/pass_overlay.cpp`). Settle whether series colors are
  stored slots (e.g., in the app range) or derived from the accents, how many
  are reliably distinguishable, and how to group related categories into
  families beyond that. [cleanup] {discuss}
- Exercise the color program system more, and build better debugging tools for
  it. (The accent lightness slider in the widgets sandbox is worth revisiting
  with those tools.) [probe]
- Prototype gradient effects (linear, radial, conic, repeating and angled).
  [probe]
- Prototype background effects (glow, color, gradients, graph paper, geometric
  patterns, and blurring the content behind a surface). [probe]
- Prototype MSDF text effects (thickness bias, outlines, and glows or shadows,
  which may require multiple atlases). [probe]
- Experiment with SVG rendering. [probe]
- Fix fades between gray and a color, which pass through unrelated hues (e.g.,
  gray to blue goes through green), since `alia_lerp_oklch` interpolates from
  a hue that means nothing. Toggles and radio buttons show it. Either take the
  other color's hue when one is nearly gray (as CSS does) or interpolate in
  Oklab, which would also change how fades between two saturated colors look.
  [demo:sandbox] {discuss}
- Make the color programs' contrast op find the smallest change that reaches
  its target. It stops at the first midpoint of its search that passes, which
  can be far past it. This changes the colors that the default themes
  produce, so compare them before and after. [cleanup] {atomic}
- Fix the remaining problems in the current style system, unless the rebuild
  replaces it first. [cleanup]
  - Apply the defaults that apps register for their own style variables, which
    are never used. {atomic}
  - Free the style catalog's defaults with the alignment that they were
    allocated with. {atomic}

## Animation

The design is described in [animation.md](animation.md).

- Replace the side tables (`std::unordered_map`s) with tables that use the
  memory system. [demo:zero-alloc]
- Key animation entries by instance ID and a part number instead of by
  address, and purge the entries of destroyed components through the
  deactivation log (see "Known bugs" in [animation.md](animation.md)).
  [cleanup]
- Have an animation that's queried during an output pass mark the output as
  stale rather than the whole UI as dirty, so that its frames skip refresh and
  layout (see "Output-level animations request output, not a refresh" in
  [animation.md](animation.md)). [cleanup]
- Generalize animations: animation IDs supplied by the application, generic
  entries and custom animation types. [probe]
- Let C++ transitions follow a general function of time instead of a cubic
  Bezier curve (e.g., springs or bounces). This conflicts with making curves
  part of the display list format, where they have to be few, fixed and
  expressible in CSS (see "Animations evaluated at render time" in
  [animation.md](animation.md)).
  Decide whether such transitions stay queried (like custom animation types),
  are sampled into a fixed form (e.g., CSS's `linear()` easing) or aren't
  supported. (This was GitHub issue #72.) [probe] {discuss}
- Animate layout changes (see "Animating layout changes" in
  [layout.md](layout.md) and the open questions in
  [animation.md](animation.md)). [probe]
- Decide what happens to a curve whose x control points are outside [0, 1]
  (or aren't finite). Such a curve has no single y for each x, so CSS rejects
  it. The solver returns a point on it, which doesn't mean anything, and
  nothing checks for it. It could be asserted, clamped or rejected where the
  curve is given. [cleanup] {discuss}
- Decide whether `eval_curve_at_x` needs its tolerance parameter. Every
  caller passes 0.00001, and `solve_for_x_at_y` doesn't take one. [cleanup]
  {discuss}

## Tooling

The inspector is described in [inspection.md](inspection.md).

- Finish modules (see "Modules and names" in
  [inspection.md](inspection.md)). `alia_module` and the value types exist,
  and component markers, field types and custom ID types have modules.
  [cleanup]
  - Give stack entry types, text engines and style descriptors modules, and
    switch the stack entry types' describe hook to the value sink. Do this
    along with the first library other than Alia that defines any of them.
  - Add `ALIA_DECLARE_MODULE` and `ALIA_DEFINE_MODULE` to the C++ API, with
    the `component` guard and a way for `type_module` to find a library's
    types (see "Module lookup in C++" under "Open questions" there). Do this
    along with the first C++ library other than Alia. {discuss}
  - Show field types' modules in tools (e.g., on hover or in a detail line),
    once a view has a place for them.
- Finish the pass log overlay (see "The pass log" in
  [inspection.md](inspection.md)). [cleanup]
  - Settle the overlay's toggle key on the web, where browsers may claim
    function keys, and check that the DOM host delivers it. [demo:sandbox]
  - Replace the listings of each row's passes (which a click on the overlay
    toggles) with a detailed view of recent frames, and give the bar's
    segments tooltips once tooltips exist. Rather than a scrolling list, the
    strip could act as the index, with the listing showing the selected frame.
    That keeps the listing to one frame's passes, so it stays short without
    scrolling. The view should probably pause recording while it's expanded,
    so that it doesn't shift under the pointer and the frames that it causes
    don't enter the data. The log only keeps records for its last 128 frames
    by default, which is shorter than the strip at 60 Hz. Hovering a segment
    could fill a caption line in the panel until tooltips exist. The listings
    can be taller than the window. Each input event in a frame adds four
    passes (refresh, layout, output and event), so a frame with five or six
    events (e.g., motion, a press and a release) fills the log's 32 records,
    which lists as about 65 rows. Grouping each event's passes into one row
    would bound the listing by the number of events. (Passes past the 32
    records also go unrecorded, so their time shows as unaccounted.) {discuss}
  - Find what causes the occasional stretches of a few hundred microseconds
    outside any recorded pass in slow frames of the widgets sandbox (e.g.,
    between the last output pass and the render pass). In steady frames, only
    about 6 microseconds are unaccounted for (hit testing and the work between
    passes), which isn't worth recording. (Most of it used to be releasing
    idle memory at the end of the frame, and output records now cover the
    whole build of the display list.)
  - Export recorded frames in the Chrome trace event format, so that they can
    be viewed in Perfetto.
  - Add a one-line summary per frame on standard output, behind a flag, to
    replace ad hoc printing in the sandboxes.
- Let hosts add records for their own work to the pass log (e.g., presenting a
  frame). The Win32 host syncs the surface and presents after the shell's
  frame has ended, so this means moving the marking of frames into the host,
  and adding a kind of record for presenting that tells waiting for vsync
  apart from work. (The kinds are a closed set, which the overlay relies on.)
  {atomic}
- Look into why every input frame in the sandboxes runs two refresh passes and
  two output passes (as the pass log overlay shows). The sandboxes leave the
  app's state untracked, so `needs_refresh` in `work.cpp` is always true, and
  both the event delivery and the end of the update refresh. The output passes
  are the element-only build before event delivery and the drawn build at the
  end of the update. [cleanup]
- Give tools (aggregators and inspector views) a home of their own outside the
  core, and move the pass log overlay there from the shell (see "Where tooling
  lives" in [inspection.md](inspection.md)). (The existing `tools/` directory
  is for asset pipelines.) {discuss}
- Polish the blog's substrate view (see "Presenting the substrate" in
  [inspection.md](inspection.md)). [demo:inspector]
  - Truncate long names and values with an ellipsis. Only string values are
    cut short so far (at 28 characters, with three dots).
  - Show a row's details on hover or selection (its site, field type doc and
    provenance), which needs tooltips.
  - Add a toggle that hides inferred components, once there are any.
  - Let the boundary between the label and value columns be dragged, and
    clip or scroll the rows that don't fit. The label column takes whatever
    width the value column leaves (with a minimum), which fits the demos for
    now.
  - Handle keyboard input in the node expander, which the view's rows would
    pick up, since an expander's element is the row's target. (The expander
    joins the focus order but ignores keys, and focus navigation isn't done.)
  - Describe details only for rows that show them. Describe functions run
    for every field of every snapshot, which is fine while their details are
    cheap, but text engines now report details of their own, and the MSDF
    engine's `missing_glyphs` looks up every character of its text. Describe
    could take a level (summary or full), so that only expanded rows pay for
    their details. {discuss}
  - Copy only what the view shows into its snapshots (the expanded blocks,
    plus totals for collapsed ones). The view copies the whole tree under
    its entry on every frame, and only the raw bytes are limited to the
    expanded rows (see "Walking the substrate" in
    [inspection.md](inspection.md)).
- Try running the tools in a second UI system, side by side with the
  application in the same window, sharing the shell's text engines, atlases
  and renderer (see "Inspecting the inspector" in
  [inspection.md](inspection.md)). [probe]
- Consider per-pass memory figures in the pass log (e.g., the high-water mark
  of the scratch pool). [probe]
- Render the substrate view's resolved nodes as text, as the most basic
  tooling, for agents, diffs, tests and bug reports (see "Walking the
  substrate" in [inspection.md](inspection.md)). The shell's own text dump
  was removed, since it duplicated the view's resolver and lagged behind it.
  This needs the resolver to move out of `sandboxes/blog` into a home for
  tools. Extend it to the display list, and use it on the widgets sandbox.
  Anything it can't explain cleanly is a sign that the model isn't clean
  yet. [demo:sandbox]
  - Show the substrate view live beside a published demo with control flow, so
    that it changes as the demo is used (e.g., a collapsed section's blocks
    staying, inactive, with their bytes retained). The blog sandbox's substrate
    view (see "Walking the substrate" in [inspection.md](inspection.md)) shows
    the counter, and an unpublished test bed (`sandboxes/blog/substrate-test`)
    already shows nested blocks and keyed lists.
- Settle the representation of code sites, shared by the inspector, identity
  validation, precompiled block types and binding debug information (see
  "Sites" in [inspection.md](inspection.md)). Sites are values that are
  recorded in block types, but call paths and function names aren't settled
  (see the rejected call site hints in "Presenting the substrate"). A substrate
  dump of the widgets sandbox showed why call paths matter. Most of its fields
  report the site of a helper in the library (e.g., the instance IDs that
  `routing.h` hands out and the text caches in `layout.cpp`), not the widget or
  the application code that called it. [demo:inspector] {discuss}
- Mark all of the core's components (every library function that uses the
  substrate). Only the components that the blog's counter uses are marked so
  far (button, text, row, column, `alia_snprintf`, `alia_sprintf`, `format`
  and `as_text`). [demo:inspector]
- Infer components from native call stacks (see "Presenting the substrate"
  in [inspection.md](inspection.md)). [demo:inspector, probe]
  - Add a host hook that captures a native stack when a site is discovered.
  - Merge the stacks of a block's fields by common prefix into inferred
    component nodes in the resolver.
  - Symbolize the stacks on each platform (e.g., DbgHelp on Windows and the
    names section of a WebAssembly module on the web).
- Record execution traces for the code tree, and extend the text rendering to
  show it. [demo:inspector]
  - Add a traced refresh pass that records the code tree into scratch memory,
    with no cost when tracing is off.
  - Record layout, element and draw command ranges per node.
  - Record instance IDs per node.
- Build the live structure view. [demo:inspector]
  - Show the code tree, with expansion, library code collapsed by default and
    totals on collapsed nodes.
  - Show loops as nodes with iteration counts, with paged iterations.
  - Show inactive content, dimmed, with its retained bytes, its store bytes,
    which key space each key scope uses and which retained blocks are modified,
    as the blog's substrate view already does for blocks. [demo:inspector,
    demo:retention]
  - Add drilling into a single instance.
  - Show source code next to the selected node.
  - Add the inspector to the sample shell.
- Add memory introspection, with pools grouped by their names (see "Memory" in
  [inspection.md](inspection.md)). [demo:inspector, demo:zero-alloc]
- Show the ABI calls made by each node (see "ABI calls" in
  [inspection.md](inspection.md)). [demo:abi-calls]
  - Generate a machine-readable (e.g., JSON) description of the C ABI from the
    headers. This can also drive binding generators, documentation and the
    context given to AI systems.
  - Generate tracing wrappers from it for development builds.
  - Show the calls per node.
  - Add the log form for a single pass or event.
- Build the activity view. [demo:memoization]
  - Record the last pass that traversed each block.
  - Highlight what ran or changed over the structure view.
- Support clicking on a widget to see its resolved style and how it was
  resolved (style provenance). [probe]
- Expose an inspection and event injection interface that agents can call
  directly, for headless UI testing. [probe]
- Build introspection on events sent into the UI (discovery, then probing).
  [probe]
- Let application code hook into the tooling (e.g., a state signal that
  provides a component for inspecting or editing its value). [probe]
- Support hot reloading (see [state.md](state.md)) and investigate live coding
  (e.g., Live++ or Cling). [probe]
- Add a `.natvis` file for debugging in Visual Studio. [cleanup]
- Try static analysis tools (e.g., clang-tidy). [cleanup]

## Testing and performance

- Add tests that verify that a UI in a steady state doesn't allocate (e.g., by
  instrumenting the memory system or hooking the global allocator).
  [demo:zero-alloc]
- Add tests that record the measured costs of samples (memory, elements and
  draw commands), so that cost changes show up as diffs (see "Measured costs"
  in [docs_app.md](docs_app.md)).
- Improve test coverage. [cleanup]
- Test the build configurations that the usual builds don't cover. CI builds
  Debug and Release with the default options, and so do the local build
  directories (plus ReleaseUnhardened, which only has the benchmarks). So
  these are only tested when someone reconfigures a build by hand and has to
  remember to change it back. Extra CI jobs (or one job that combines several
  configurations) would be simplest, along with a script that does the same
  locally in build directories of its own. [cleanup]
  - Test with `ALIA_HARDENED` off.
  - Test with `ALIA_THREADSAFE` off.
  - Test `ALIA_ENABLE_DEVELOPMENT` in an optimized build.
  - Test with a small `ALIA_SUBSTRATE_MAX_BLOCK_TYPES`, which makes the block
    type table a static array. The test suites fit in a limit of 255 (as
    checked by hand), but the substrate benchmarks don't, since they discover
    the same static slots over and over.
- Add more benchmarks of whole UIs, with the harness that the table benchmark
  uses (`benchmarks/headless_ui.hpp`): a settings screen, a long document,
  collapsibles and detached trees. [cleanup]
- Compare Alia with web frameworks in js-framework-benchmark, whose operations
  the table benchmark (`benchmarks/table.cpp`) uses. It measures from the click
  until the browser has painted, so a fair comparison has to use the DOM
  backend and include updating the DOM and the browser's own work, which the
  table benchmark doesn't do. That takes a web app with the same table, measured
  the way that the other frameworks are and on the same machine. (Published
  results come from another one, and some are measured with the CPU slowed
  down.) GPU rendering could be measured the same way. The app could also be a
  blog post or a demo. [probe]
- Track benchmark results over time. [cleanup] {discuss}
  - Check the counts that the table benchmark prints (allocations, memory,
    elements and draw commands) in CI. They're the same on every run, but
    allocations depend on the standard library, so each compiler needs its own
    expected values.
  - Track times on machines that don't change, with a service that keeps the
    results. Bencher looks like the best fit. It's free for public projects,
    reads nanobench's output, accepts results from any machine and can export
    them. Its own machines only run Linux, so results for MSVC would be
    uploaded from our own. CodSpeed's machines don't run Windows either, and
    it doesn't mention nanobench. Instruction counts aren't a substitute, since
    they miss stalls (see "Container and wrapper nodes are constructed in
    place" in [layout.md](layout.md)).
- Pin the benchmarks to one core at high priority in
  `scripts/compare_benchmarks.py`. On a laptop, that reduced how much the table
  benchmark's times vary between runs from about 30% to 4%. [cleanup] {atomic}
- Find out why some layouts make substrate uses much slower. On a Zen 2
  machine, moving all of the code of one build by 48 bytes made the tree
  scenario 49% slower (8.0 against 5.4 ns per use), and across ten shuffled
  code layouts with random data layouts, its slowest runs were about 10%
  slower than its median. Comparisons now sample layouts (see
  `scripts/compare_benchmarks.py`), but an application gets whichever layout
  its link produces. A profiler with hardware counters (e.g., AMD uProf)
  should show whether it's the op cache, branch prediction or something
  else, and whether the substrate's code can avoid it. (Inline uses took
  most of the substrate's code out of the hot path, so this needs measuring
  again.) A case to start from: three changes together (`bool` flags in the
  cursor, the option for the block type limit and separate key scope
  traversals) made the flat scenario 6.7% slower across a set (2.04 against
  2.18 ns), though flat uses no key scopes and its loop's code was the same
  apart from one instruction fewer. The loop has internal linkage, so it
  only moves by the variants' padding (see the next item). [probe]
- Let the benchmark variants reorder functions with internal linkage. The
  MSVC linker's /ORDER only takes external names, so `use_field` and the
  benchmark's own scenarios keep their relative order in every variant and
  only move by its padding. A Linux build of the variants could cover them,
  since lld's ELF symbol ordering (`--symbol-ordering-file`) takes local
  symbols too. [cleanup]
- Add instruction counts to the substrate benchmarks (e.g., under Cachegrind
  in WSL or on Linux, with a mode that runs each scenario a fixed number of
  times). They're deterministic, so they'd show small changes that wall time
  can't, and they'd serve the CI item above. [cleanup]
- Consider grouping draw commands into array chunks. [probe]
- Test with more recent GCC and Clang versions. [cleanup]
- Turn the development warnings on and fix what they report. Nothing calls
  `alia_set_development_warning_flags` (in `cmake/utilities.cmake`), so neither
  local builds nor CI go beyond the compilers' default warnings. The C ABI's
  headers have an item of their own under "Bindings". [cleanup]
- Fix the tests that can't catch what they're for. [cleanup]
  - `test_events.c` sets the refresh flag itself and then checks it. {atomic}
  - `test_c_abi.cpp` starts with both values false, so an unwanted write would
    still pass. {atomic}
  - `test_bit_packing.cpp` doesn't notice a field that overflows into the next
    one, whose bit is already set. {atomic}
  - `find_field` in `test_substrate.c` returns an invalid index when it fails,
    which its callers go on to use. {atomic}
- Fix the build scripts. [cleanup]
  - Make `apply-code-styling.sh` cover `.c` and `.h` files (so all of the C
    ABI), `platform/`, `sandboxes/`, `labs/` and `tools/`. {atomic}
  - Make `build.bat` work from any directory. It looks for the build directory
    in the current one. {atomic}
  - Raise the minimum CMake version from 3.16 to 3.20. `cmake/fonts.cmake` and
    `cmake/shaders.cmake` already use features from newer versions. {atomic}
- Fuzz the kernel with generated component programs (random trees of
  conditionals, loops, keyed blocks and state writes, driven by random
  events), under the checked mode and a sanitizer (see "Testing" in
  [memory_safety.md](memory_safety.md)). [probe]
- Fuzz the DOM driver against its fake DOM with display lists that pass the
  validator. [probe]

## Bindings

- Audit the ABI against the rules in [c_abi.md](c_abi.md). [cleanup]
  - Give every `static inline` function that has semantics an exported
    equivalent.
  - Move `ui/system/os_interface.hpp` and `ui/system/window_interface.hpp` out
    of the ABI tree or give them C equivalents.
  - Make the ABI headers clean under `-Wall -Wextra` in C. Currently there
    are empty parameter lists (e.g., `alia_affine2_identity()`), stray
    semicolons after `ALIA_DEFINE_EQUALITY_OPERATOR` (which expands to
    nothing in C) and initializers that leave out fields (e.g., in
    `base/ids.h`).
- Define the core's internal C++ layer (currently `alia/impl/`), which the
  shell and drivers can use instead of the C++ API. It should only contain
  things that are free of cost, that don't bring in C++ idioms like signals,
  and that don't depend on the standard library. [cleanup] {discuss}
  - Settle what goes in (only zero-cost templates, or small RAII helpers too),
    which standard headers are allowed (none, or a short list like `<utility>`
    and `<type_traits>`), who may depend on it, its name and location (`impl`
    reads as private to the core), and whether `apis/cpp` builds on it or
    re-exports it.
  - Take the shell off `alia_cpp`. It links it privately for the pass log
    overlay, which uses the containers and their options, `text`, `spacer`,
    `leaf`, `separator`, `swatch`, `format`, `as_text` and `ALIA_IF_`, plus
    `use_memory` from `alia/kernel/substrate.hpp`. The lambda forms of the
    containers are a natural first thing to move into the layer. (The widgets
    are thin wrappers over C ABI calls. `format` and `as_text` aren't, and
    `format` depends on `<format>`.)
  - Take the shell and the sandboxes off the core's private headers
    (`ui/system/object.h`, `ui/system/internal_api.h` and
    `kernel/flow/dispatch.h`).
- Check that `bool` is safe across the FFIs we care about, or switch to a
  fixed-width boolean type in the ABI. [cleanup] {discuss}
- Review the friction encountered by the JS side of the web driver, since it's
  already a de facto binding. [cleanup]
- Give pointers that cross the ABI a closed set of lifetimes (see "A closed
  set of lifetimes" in [memory_safety.md](memory_safety.md)). [cleanup]
  {discuss}
  - Settle the set, and change the rule in [c_abi.md](c_abi.md) from stating
    lifetimes to naming one of them.
  - Tag every pointer parameter and callback registration in the
    machine-readable description of the ABI (under "Tooling"), along with the
    entry points that other threads may call.
  - List the pointers that component code holds across passes, and either give
    each one a longer lifetime explicitly or replace it with an ID.
- Decide what a binding does when component code fails partway through a pass,
  given that nothing may unwind through the core and passes aren't aborted
  (see "Bindings" in [memory_safety.md](memory_safety.md)). [probe] {discuss}
- Write a Rust binding as a probe of the lifetime set: whether component code
  needs any `unsafe`, which ABI functions resist being tagged, and which
  checks have to stay on in release builds. [probe]
- Write a first binding in Zig or Odin. [probe]
- Write a binding for a garbage-collected language (C#, Python or JS) to test
  the handle-in-substrate pattern and the keyed identity mode. [probe]
- Decide how much the identity scheme should vary by language, and whether the
  keyed path is cheap enough to be the default for dynamic languages. [probe]
  {discuss}
- Define a language-neutral convention for component functions (e.g., a
  function and user data pair, possibly with debug information in development
  builds). [probe] {discuss}
- Consider the approach to versioning boilerplate described at
  https://thephd.dev/versioning-and-other-boilerplate for versioned structs in
  the ABI. [probe]

## Documentation

- Rewrite the README's introduction to the library. This replaces the vision
  section that used to open [principles.md](principles.md) (an abstract
  machine for interactive applications, with a cost model and a continuous
  implementation space from declarative code down to memory layouts and
  cycles). That framing is in the Git history if it's useful. Candidate points
  are the programming model (declarative code that re-executes with stable
  identity, annotated control flow and persistent state in a substrate that
  follows the shape of the code), inspection as the main argument for the
  approach, data-oriented design in the core, one display list driving
  multiple renderers, and deferring to the browser or the OS where it does
  things better. [demo:sandbox]
- Write a human-written statement of the project's policies for the README,
  including the split between the core and drivers and integrations (see
  "Maintenance tiers" in [principles.md](principles.md)). [demo:sandbox]
- State the maintenance status of each driver and integration in the source
  tree. [demo:sandbox] {atomic}
- Document the code organization and how to build. [demo:sandbox]
- Document the cost model, starting from what the inspector shows.
- Write the spec for the normative interfaces listed in
  [principles.md](principles.md), independent of the implementation.
- Pair widget galleries with cost information. [probe]
- Implement examples of equivalent widgets in C and C++. [probe]
- Host the documentation with Alia itself, mixing DOM surfaces for prose with
  GPU surfaces for examples and effects. [probe]
- Extract API documentation from the headers (e.g., with Tree-sitter), using
  natural prose with minimal conventions rather than `@tag` syntax. [probe]
- Plan the user-facing documentation. Ideas so far include introductions from
  several perspectives (direct, immediate mode, React and object-oriented) and
  a tutorial that introduces one concept at a time, with each new function
  introduced to solve a concrete problem in the code. There could also be a
  conventions section (e.g., `on_` vs. `handler`, and the rules for context
  parameters), flowcharts for choosing between signal types, and links from
  each example to the documentation that explains it. Other topics are
  efficiency considerations, testing, minimal integration and real
  contribution guidelines. [probe] {discuss}
- Bring the design documents back in line with the code. [cleanup]
  - In [substrate.md](substrate.md), move the features that exist out of
    "Proposals", say that only development builds check for duplicate keys
    (the document contradicts itself), and replace the reference to
    `if_block`, which no longer exists. {atomic}
  - In [ids_and_routing.md](ids_and_routing.md), qualify the contract that
    instance IDs are never reused, since each traversal starts its discovery
    IDs over. {atomic}
  - In [layout.md](layout.md), settle whether `SPACED` should exist. The
    document says that nodes opt in to spacing with it, but nothing in the
    core reads it. {discuss}
  - In [passes_and_effects.md](passes_and_effects.md), say in the status that
    focus changes aren't implemented. {atomic}
- Clean up the comments and small leftovers in the code. [cleanup]
  - Settle whether `alia_rgba` is premultiplied. `color.h` says that it is, but
    the conversions to it don't multiply by alpha. {discuss}
  - Fix the comments that are wrong (e.g., on `ALIA_STACK_HEADER_AREA` and on
    `alia_ui_enqueue_key_press`) or left over (e.g., in `alia_stack_pop`),
    along with typos (including one in the README), non-ASCII characters and
    unused variables. {atomic}
  - Remove `sandboxes/common/allocation_probe.h` (which never reports
    anything), and decide whether to keep the C++ API's `function_view.hpp`,
    `base/geometry.hpp` and `kernel/animation.hpp`, which nothing in the tree
    includes. {discuss}
