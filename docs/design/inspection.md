# Inspection

Status: partially implemented. Only the pass log (see "The pass log" below) and
its overlay exist. Everything under "Proposals" is unbuilt.

This covers how Alia plans to let developers see what a running UI consists of,
what each part of it costs, and what changed in response to an event. Terms are
in [glossary.md](glossary.md).

## Decisions

- **Everything that Alia does should be observable.** Inspectability is a core
  feature, not polish to be added later. It's also the main argument for
  Alia's approach: describing "an abstract machine" or "a cost model" doesn't
  convince people on its own, but seeing exactly what exists and what it
  costs, down to bytes and draw commands, for a UI they understand does.
  Existing tools cover parts of this (React DevTools' profiler shows which
  components rendered and why, and Dear ImGui's metrics window shows draw
  lists and the ID stack), but none follows a piece of component code all the
  way down to the memory it retains, the IDs it was assigned, the layout it
  produced and the elements and draw commands it emitted.
- **Inspection should make the cost model concrete.** Costs should be stated in
  machine terms so that they compose (e.g., one substrate block of N bytes,
  two elements and three draw commands, plus the conditions under which it
  reruns). If the inspector shows what each piece of code holds and emits,
  documenting a component's cost is mostly a matter of reading it off, and a
  cost that's hard to read off is a sign that the model isn't clean yet. "What
  reruns when" can't be observed this way, since it's a matter of semantics
  (see [passes_and_effects.md](passes_and_effects.md)).

### Where tooling lives

- **The core has the machinery to record what introspection needs**: the
  hooks and the collectors that store their records (e.g., the pass sink and
  the pass log). That's hard to avoid, since only the core sees the data.
- **Recording is optional, to whatever degree makes sense.** A release build
  shouldn't have to carry introspection machinery in every component
  function. Cheap hooks like the pass sink are always compiled in but cost a
  pointer check when nothing is installed, and collectors cost nothing unless
  they're attached. Expensive machinery (instrumentation, site markers and ABI
  call wrappers) is opt-in at build time (e.g., in development builds).
- **Tools (aggregators and the inspector's views) are a separate piece** that
  depends on the core and the widgets the way an application does, and
  they're built with the same UI facilities as applications. The core doesn't
  contain UIs for inspecting itself. (The pass log overlay currently lives in
  the shell, until tools have a home of their own.)

### The pass log

The pass log is the cheapest form of inspection. The core reports each pass
that it runs (refresh, event, layout, output and
render) to a sink installed on the UI system, along with its timing and a few
counts (e.g., the elements and draw commands that an output pass emitted). The
sink is declared in `alia/abi/ui/pass_sink.h`, and a collector that keeps a
ring of recent frames is declared in `alia/abi/ui/system/pass_log.h`.

- **The name is deliberately narrow.** "Trace" is reserved for the execution
  traces of the code tree (see "Instrumentation" below), and "log" is accurate
  since the records carry counts as well as timings.
- **It works in release builds**, since timings from development builds say
  little about real costs. When no sink is installed, the core skips the work
  (including reading the clock) after checking a single pointer.
- **Frames belong to the host.** The core doesn't decide when work happens.
  It runs passes when the host (e.g., the
  shell) asks for them, so it's the host that marks where a frame begins and
  ends. Hosts can also contribute records for their own work. (Presenting a
  frame is the obvious one, and isn't recorded yet. The shell currently marks
  frames inside the Win32 host's frame callback, so the host's own work falls
  outside of them.)
- **An output record covers the whole build of the display list**, including
  finishing it and syncing the platform (e.g., the DOM on the web), not just
  the output event.
- **The collector's storage comes from the memory system.** Its capacities are
  runtime parameters, and its memory lives in a pool of its own, so it shows
  up in memory introspection like anything else.
- **Memory statistics are secondary.** Per-pass memory figures (e.g., the
  high-water mark of the scratch pool) would be cheap to add, but timing comes
  first.
- **The first tool is an overlay that shows the pass log**, drawn inside the
  UI that it measures. It's meant to be glanced at: the latest frame's time
  with a bar of its passes in the order they happened (which a click expands
  into a listing), and a strip of the last few seconds
  that marks frames over the app's budget (failures) and frames far above the
  median (outliers). Detail only appears when something stands out. For now, it lives in the shell (which records passes
  when its configuration asks it to), it's written with the C++ API, and F8
  toggles it. Its own cost is included in what it shows, but toggling it off
  removes that cost, so the difference is visible. It reads only the plain
  data that the collector provides, so that it can later move into a separate
  UI system without being rewritten (see "Inspecting the inspector" under
  "Open questions").
- **On the web, timings are only as good as the browser's clock.** Browsers
  coarsen `performance.now()` (to 100 microseconds in Chrome, and more in
  others) unless the page is cross-origin isolated, which requires response
  headers that GitHub Pages can't set. A service worker can add them (e.g.,
  coi-serviceworker), as can a proxy in front of the domain. Until then, web
  demos should show figures averaged over many frames. (The overlay currently shows
  single frames, so its figures will be coarse there.)

## Proposals

### The code tree

- **The inspector is organized around the code, not around instance IDs.**
  Instance IDs are runtime identities, but people think about their UIs in
  terms of the code that specifies them. "What does this loop over rows cost?"
  is a question about a place in the source.
- **The main view is a code tree that follows the execution tree of the
  component code.** Each node is a stretch of code at a particular site: a
  component call, a control flow construct (e.g., an `ALIA_IF` or a loop) or a
  container's content. Expanding a call shows what's inside it _inline_,
  beneath the call, rather than jumping to the code that defines it. (The node
  still shows where that code lives, and the inspector can open it.) Ideally,
  the tree shows the code itself, annotated with what each part holds and
  emits.
- **Each node shows:**
  - the site (function name, file and line)
  - the substrate memory that it uses, and where that memory lives
  - the instance IDs that it was assigned
  - the layout nodes that it emitted and their resolved boxes
  - the elements and draw commands that it emitted
  - the ABI calls that it made (see "ABI calls" below)
  - whether it ran in the most recent pass of each type
- **A collapsed node shows totals for everything beneath it**, so collapsing
  never hides cost.
- **Not every function call is worth a node:**
  - Only instrumented sites appear as nodes (see "Instrumentation" below).
    Code that isn't instrumented is folded into the nearest enclosing node.
  - Library code (including the built-in widgets) is collapsed by default, and
    application code is expanded. A built-in widget would typically appear as a
    leaf with totals unless it's deliberately expanded.
  - Nodes that hold and emit nothing can be hidden.
- **A loop is a single node** with an iteration count and totals. Expanding it
  lists the iterations, paged if there are many, and labeled by their keys for
  keyed loops. Aggregation by site is useful here: a loop's body is one site
  with many instances, so the inspector can say "this row body: 40 instances,
  52 bytes each".
- **Inactive content still appears, dimmed**, along with what it retains
  (e.g., "inactive, 212 bytes retained"). This makes the retention of inactive
  blocks visible, which is otherwise hard to explain (see
  [substrate.md](substrate.md) and [state.md](state.md)).
- **A virtual container only invokes the items that are visible** (see
  [virtualization.md](virtualization.md)), so the code tree only shows those
  items, along with the container's total item count.
  That's convincing in its own right, but it's a different lesson from the one
  that the code tree is meant to teach first (see "Demonstrating inspection"
  below).

#### Relationship to the substrate

The code tree runs parallel to the substrate. A block covers a stretch of
execution between control flow points, so each block corresponds to a
contiguous run of nodes. (Function calls within a block don't create blocks of
their own. The calls that use memory within it simply use it in order.) Since
components use substrate memory in the same order on every traversal, each
node also corresponds to a byte range within its block, so the code tree can
show a block's memory layout directly.

The same argument applies to the other outputs. Layout nodes, elements and
draw commands are stored in the order in which they're emitted (within each
scope), so each node corresponds to contiguous ranges within each of those
streams too. Note that layout is emitted during refresh and draw commands
during output passes, so a node's ranges come from traces of different
passes.

### Instances

- **Each node can be drilled into** to see individual instances: the actual
  blocks, instance IDs, layout boxes, elements and draw commands of one
  instance of that site.
- **There are two views, both organized under the same code tree:**
  - **structure** - what exists now and what it's currently emitting
  - **activity** - what ran or changed in the most recent frame, pass or
    event, drawn over the structure
- **The structure view is the foundation** and probably the larger piece of
  work. The activity view is mostly a matter of highlighting, but it's what
  makes routing and memoization visible. In the structure view, a memoized
  subtree looks the same as one that reran. In the activity view, it's the
  part that stayed dark when something was clicked.

### Sites

- **There should be a single notion of a site**, so that the naming problem is
  solved once. The code tree needs a stable identity for each site in the
  code, and so do:
  - identity validation, which tags substrate usage with a call site hash (see
    "Identity validation" in [substrate.md](substrate.md))
  - build-time block specs, where naming sites stably is the main open
    question (see "Build-time block specs" in [substrate.md](substrate.md))
  - debug information for component functions in bindings (a name, file and
    line), as mentioned under "Bindings" in [roadmap.md](roadmap.md)
- **A node is identified by a short chain of sites (its call path), not just
  its own site.** A site inside a library function (e.g., the inside of
  `checkbox()`) is shared by every caller, and the inspector needs to show it
  either as one site or broken down by caller.

### ABI calls

The inspector should show the C ABI calls that component code makes. This
makes it concrete that the C++ API (or any other binding) is a layer over a C
ABI: a `checkbox(ctx, ...)` call in C++ visibly turns into a handful of
`alia_*` calls.

- **ABI calls would be shown in two forms:**
  - **per node** - Each node lists the ABI calls that it made in the most
    recent pass of each type. This is the primary form, since it keeps the
    calls next to the code that made them.
  - **as a log** - A flat, ordered log of the ABI calls made during a pass or
    in response to an event, similar to what tools like apitrace record for
    graphics APIs. This is useful for following one event through the
    system.
- **A call log is a candidate for recording and replay.** Replaying the calls
  that an event produced, headlessly and deterministically, would fit the
  headless testing described under "Testing" in
  [display_lists.md](display_lists.md). Whether a call log is sufficient for
  replay (e.g., given callbacks and pointers into application memory) is an open
  question.
- **The tracing wrappers shouldn't be written by hand.** The roadmap already
  plans a machine-readable description of the C ABI (see "Tooling" in
  [roadmap.md](roadmap.md)), and development builds could generate tracing
  wrappers from it. If the ABI's enumerations follow the preference for
  X-macro lists (see [c_abi.md](c_abi.md)), the log can also show enumerated
  arguments by name rather than as raw integers.
- **Some ABI functions are trivial and called very often** (e.g., geometry
  helpers), and some are `static inline`. The former should probably be
  filtered out by default, and the latter are invisible to this kind of
  tracing unless they have exported equivalents.

### Memory

The inspector should show the memory system as a whole: its pools, their caps
and their usage. Pools will need labels and some form of grouping before a
dump of them is readable. For example, the display system alone registers 17
pools (one per array for each of its two display list buffers, plus scratch
space). The pools themselves aren't the problem, since each array has to grow
independently. The likely shape is that a pool registers with a short label
and an optional parent group (e.g., "display/drawn/scopes"), and
introspection walks the groups.

### Instrumentation

In development builds, the core would record a trace of execution:

- entering and leaving each instrumented site
- each substrate usage (with its size, alignment and site, as in identity
  validation)
- the positions in the layout, element and command streams at each node
  boundary, so that each node maps to ranges within them
- the ABI calls made within each node

Notes on how it would work:

- **Instrumentation would come from the places that already annotate the
  code.** The control flow macros already mark conditionals and loops.
  Component functions could mark themselves (e.g., with a macro, or with a
  `std::source_location` default argument in C++), and bindings would pass the
  file and line explicitly.
- **Full traces are probably recorded on demand**, since recording one on
  every pass would be expensive: the inspector requests a traced pass, and the
  trace is written into a scratch buffer. The activity view needs something
  cheaper that runs on every pass, such as a stamp in each block recording the
  last pass that traversed it. Both should cost nothing when inspection is
  off, as with the pass sink.
- **Showing the code itself requires the inspector to have the source.** For
  the web demos, the source of the samples would ship alongside them.

### Demonstrating inspection

- **The inspector should be introduced with a small example where every node
  is something the audience can read**, e.g., a settings panel with a
  collapsible section, a few toggles and a short list. That's enough to show
  function calls, conditionals with retained state and a loop in a dozen lines
  of code.
- **Scale should be a separate example**: the same view applied to an
  application with a million entries, showing that only the few dozen visible
  rows exist and that clicking one of them only reruns a handful of blocks.

## Open questions

- **Call paths** - How long should the recorded chain of sites be, and how is
  it represented cheaply?
- **C++ site naming** - Block specs are currently keyed by the types of
  content lambdas, which can't be named from generated code. The inspector
  only needs names at runtime, so it's less constrained than build-time specs,
  but the two should still agree.
- **Granularity** - Which constructs other than component calls and control
  flow deserve nodes (e.g., containers, layout wrappers, signal adaptors)?
- **Inspecting the inspector** - The tooling is built with the core widgets, so
  it will run inside an Alia UI. Whether it can inspect itself (and how it
  avoids recording its own traces) is worth deciding early. Splitting the work
  of one UI system between the application and the tools (e.g., by tagging the
  tools' content) doesn't look worthwhile, since a single pass runs both. The
  cleaner separation is a second UI system for the tools, ideally side by side
  with the application in the same window. A UI system is fairly light on its
  own, since the heavy resources (text engines, glyph atlases and the renderer)
  live in the shell. Most of the work would be in the shell: splitting the
  window, routing input and sharing those resources between the two systems.
- **Transport** - On the web, the inspector might run in the same page, a
  separate panel or a separate process. The trace format should be plain data
  so that it can cross any of those boundaries.
