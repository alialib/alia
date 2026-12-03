# Inspection

This document describes how Alia plans to let developers see what a running UI
consists of, what each part of it costs, and what changed in response to an
event. Terms are defined in [glossary.md](glossary.md).

Status: proposal. Nothing described here exists yet beyond the per-pass trace
sink in `alia/abi/ui/trace.h`, which records the kind, timing and output
counts of each pass. That sink is a natural starting point for the
instrumentation described below.

## Motivation

Everything that Alia does should be observable. Inspectability is a core
feature, not polish to be added later. Inspection is also the main argument
for Alia's approach. Describing properties like "an abstract machine" or "a
cost model" doesn't convince people on its own. What convinces them is
seeing, for a UI that they understand, exactly what exists and what it costs,
down to bytes and draw commands.

Existing tools cover parts of this. React DevTools' profiler shows which
components rendered in a commit, how long they took and why they rendered.
Dear ImGui's metrics window shows draw lists and the ID stack. What they don't
offer is a single view that follows a piece of component code all the way
down: the memory it retains, the IDs it was assigned, the layout it produced
and the elements and draw commands it emitted, stated in machine terms.

Inspection is also expected to make the cost model concrete. Costs should be
stated in machine terms so that they compose. For example, a widget's cost
might be one substrate block of N bytes, two elements and three draw
commands, plus the conditions under which it reruns. If the inspector can show
what each piece of code holds and emits, then documenting the cost of a
component is mostly a matter of reading it off. (The part of the cost model
that can't be observed this way is "what reruns when", since that's a matter
of semantics. See [passes_and_effects.md](passes_and_effects.md).) If a cost
turns out to be hard to read off, that's a sign that the model isn't clean yet.

## The code tree

The inspector is organized around the code, not around instance IDs. Instance
IDs are runtime identities, but people think about their UIs in terms of the
code that specifies them. "What does this loop over rows cost?" is a question
about a place in the source.

The main view is a **code tree** that follows the execution tree of the
component code. Each node corresponds to a stretch of code at a particular
site: a component call, a control flow construct (e.g., an `ALIA_IF` or a
loop) or a container's content. Expanding a call shows what's inside it
_inline_, beneath the call, rather than jumping to the code that defines it.
(The node still shows where that code lives, and the inspector can open it.)
Ideally, the tree shows the code itself, annotated with what each part holds
and emits.

Each node shows:

- the site (function name, file and line)
- the substrate memory that it uses, and where that memory lives
- the instance IDs that it was assigned
- the layout nodes that it emitted and their resolved boxes
- the elements and draw commands that it emitted
- the ABI calls that it made (see "ABI calls")
- whether it ran in the most recent pass of each type (see "Activity" below)

A collapsed node shows totals for everything beneath it, so collapsing never
hides cost.

### Relationship to the substrate

The code tree runs parallel to the substrate. A block covers a stretch of
execution between control flow points, so each block corresponds to a
contiguous run of nodes in the code tree. A block is "flattened" in the sense
that function calls within it don't create blocks of their own. The calls
that use memory within it simply use it in order.

Since components use substrate memory in the same order on every traversal,
each node also corresponds to a byte range within its block. So the code tree
can show the memory layout of a block directly: expanding a block's nodes
shows which bytes belong to which call.

The same ordering argument applies to the other outputs. Layout nodes,
elements and draw commands are stored in the order in which they're emitted
(within each scope), so each node of the code tree corresponds to contiguous
ranges within each of those streams as well. Note that layout is emitted
during refresh and draw commands during the output pass, so a node's ranges
come from traces of different passes.

### What to include

Not every function call is worth a node. Some discretion is needed:

- Only instrumented sites appear as nodes (see "Instrumentation"). Code that
  isn't instrumented is folded into the nearest enclosing node.
- Library code (including the built-in widgets) is collapsed by default, and
  application code is expanded. A built-in widget would typically appear as a
  leaf with totals unless it's deliberately expanded.
- Nodes that hold and emit nothing can be hidden.

### Loops

A loop appears as a single node with an iteration count and totals. Expanding
it lists the iterations, paged if there are many. For keyed loops, the
iterations are labeled by their keys.

Aggregation by site is useful here. A loop's body is one site with many
instances, so the inspector can say "this row body: 40 instances, 52 bytes
each".

### Inactive content

Content that isn't currently active still appears, dimmed, along with what
it retains (e.g., "inactive, 212 bytes retained"). This makes the retention
of inactive blocks visible, which is otherwise hard to explain (see
[substrate.md](substrate.md) and [state.md](state.md)).

### Virtualized content

A virtual container only invokes the items that are visible (see
[virtualization.md](virtualization.md)), so the code tree only shows those
items, along with the container's total item count. That's convincing in its
own right, but it's a different lesson from the one that the code tree is
meant to teach first (see "Demonstrating inspection").

## Instances

The code tree is the primary way to navigate, but each node can be drilled
into to see individual instances: the actual blocks, instance IDs, layout
boxes, elements and draw commands of one instance of that site.

There are two views, both organized under the same code tree:

- **structure** - what exists now and what it's currently emitting
- **activity** - what ran or changed in the most recent frame, pass or
  event, drawn over the structure

The structure view is the foundation and probably the larger piece of work.
The activity view is mostly a matter of highlighting, but it's what makes
routing and memoization visible. In the structure view, a memoized subtree
looks the same as one that reran. In the activity view, it's the part that
stayed dark when something was clicked.

## Sites

The code tree needs a stable identity for each site in the code. Several
other planned features need the same thing:

- identity validation, which tags substrate usage with a call site hash (see
  "Identity validation" in [substrate.md](substrate.md))
- build-time block specs, where naming sites stably is the main open question
  (see "Build-time block specs" in [substrate.md](substrate.md))
- debug information for component functions in bindings (a name, file and
  line), as mentioned under "Bindings" in [roadmap.md](roadmap.md)

These should share a single notion of a site, so that the naming problem is
solved once.

A site inside a library function (e.g., the inside of `checkbox()`) is shared
by every caller. The inspector needs to show such a site either as one site or
broken down by caller, which means that a node is really identified by a short
chain of sites (its call path), not just its own site.

## ABI calls

The inspector should be able to show the C ABI calls that component code
makes. This makes it concrete that the C++ API (or any other binding) is a
layer over a C ABI. A `checkbox(ctx, ...)` call in C++ visibly turns into a
handful of `alia_*` calls.

ABI calls would be shown in two forms:

- **per node** - Each node of the code tree lists the ABI calls that it made
  in the most recent pass of each type. This is the primary form, since it
  keeps the calls next to the code that made them.
- **as a log** - A flat, ordered log of the ABI calls made during a pass or in
  response to an event, similar to what tools like apitrace record for
  graphics APIs. This is useful for following one event through the system.

A log of ABI calls is also a candidate for recording and replay. Replaying the
calls that an event produced, headlessly and deterministically, would fit the
headless testing described under "Testing" in
[display_lists.md](display_lists.md). Whether a call log is sufficient for
replay (e.g., given callbacks and pointers into application memory) is an open
question.

The tracing wrappers shouldn't be written by hand. The roadmap already plans a
machine-readable description of the C ABI (see "Tooling" in
[roadmap.md](roadmap.md)), and development builds could generate tracing
wrappers from it. If the ABI's enumerations follow the preference for X-macro
lists (see [c_abi.md](c_abi.md)), the log can also show enumerated arguments by
name rather than as raw integers.

Some ABI functions are trivial and called very often (e.g., geometry
helpers), and some are `static inline`. The former should probably be
filtered out by default, and the latter are invisible to this kind of tracing
unless they have exported equivalents.

## Memory

Beyond what each node uses, the inspector should show the memory system as a
whole: its pools, their caps and their usage. Pools will need labels and some
form of grouping before a dump of them is readable. For example, the display
system alone registers 17 pools (one per array for each of its two display
list buffers, plus scratch space). The pools themselves aren't the problem,
since each array has to grow independently. The likely shape is that a pool
registers with a short label and an optional parent group (e.g.,
"display/drawn/scopes"), and introspection walks the groups.

## Instrumentation

In development builds, the core would record a trace of execution for
inspection:

- entering and leaving each instrumented site
- each substrate usage (with its size, alignment and site, as in identity
  validation)
- the positions in the layout, element and command streams at each node
  boundary, so that each node maps to ranges within them
- the ABI calls made within each node (see "ABI calls")

Instrumentation would come from the places that already annotate the code.
The control flow macros already mark conditionals and loops. Component
functions could mark themselves (e.g., with a macro, or with a
`std::source_location` default argument in C++), and bindings would pass the
file and line explicitly.

Recording a full trace on every pass would be expensive, so tracing is
probably done on demand: the inspector requests a traced pass, and the trace
is written into a scratch buffer. The activity view needs something cheaper
that runs on every pass, such as a stamp in each block recording the last
pass that traversed it. Both should cost nothing when inspection is off,
following the existing trace sink, where a null sink means that the core skips
the work entirely.

Showing the code itself requires the inspector to have the source. For the web
demos, the source of the samples would ship alongside them.

## Demonstrating inspection

The inspector should be introduced with a small example where every node of
the code tree is something that the audience can read, e.g., a settings panel
with a collapsible section, a few toggles and a short list. That's enough to
show function calls, conditionals with retained state and a loop in a dozen
lines of code.

Scale should be a separate example: the same view applied to an application
with a million entries, showing that only the few dozen visible rows exist and
that clicking one of them only reruns a handful of blocks.

## Open questions

- **Call paths** - How long should the recorded chain of sites be, and how is
  it represented cheaply?
- **C++ site naming** - Block specs are currently keyed by the types of
  content lambdas, which can't be named from generated code. The inspector
  only needs names at runtime, so it's less constrained than build-time specs,
  but the two should still agree.
- **Granularity** - Which constructs other than component calls and control
  flow deserve nodes (e.g., containers, layout wrappers, signal adaptors)?
- **Inspecting the inspector** - The tooling is built with the core widgets,
  so it will run inside an Alia UI. Whether it can inspect itself (and how it
  avoids recording its own traces) is worth deciding early.
- **Transport** - On the web, the inspector might run in the same page, a
  separate panel or a separate process. The trace format should be plain data
  so that it can cross any of those boundaries.
