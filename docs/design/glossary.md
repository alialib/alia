# Glossary

This document defines the terms that the other design documents (and the code)
use with a specific meaning. It's meant to grow as terms are settled. Terms
that are still under discussion are marked as provisional.

## Components and traversal

**component** - a function that specifies part of a UI (or, more generally,
part of a functional specification that Alia re-executes) - A component is the
function itself, not an instance of it. Code that runs inside a component (and
generally isn't pass- or event-specific) is said to be "component-level".

**controller** - the top-level component that an application supplies to the
UI system (`alia_ui_controller`)

**context** - the first argument of every component - It's pass-local. It's
created when Alia starts a traversal and gives component code access to the
traversal state, the substrate, the current event, scratch memory and the
persistent objects of the system. See [cpp_api.md](cpp_api.md) for how
contexts are composed in C++.

**declared inputs** - everything that a component is allowed to depend on if
it's to be memoized: its arguments (as signals or comparable values), its own
retained state, and ambient context (covered by the context's metrics and paint
IDs) - A component with no undeclared inputs doesn't read application data
through pointers, globals or captured references.

**memoized component** - a component invocation that Alia skips during refresh
unless one of the component's declared inputs has changed or something inside
it has been marked as dirty - Memoization is chosen at the call site, and a
memoized component is always a routing node (so events can still reach
elements inside it). These were called "pure components" in the legacy
design. See "What reruns when" in
[passes_and_effects.md](passes_and_effects.md).

Verbs used when talking about components:

- *invoke* - call another component function
- *declare* - include something in the traversal (e.g., "the list declares a
  keyed block for each item")
- *emit* - output layout nodes, draw commands, elements or other pass output

## Frames, passes and events

**event** - the unit of work that drives a pass - Every pass delivers exactly
one event to the component code, and the kind of event determines the kind of
pass. Note that this is broader than the everyday meaning of "event". (Win32's
`WM_PAINT` is a similar case: painting is a message just like a key press.)
There are three kinds of events:

- **pipeline events** - events that run a stage of the frame pipeline -
  Currently, these are refresh (observe state, re-specify the UI and emit
  layout) and output (build the display list). Once layout emission is
  separated from refresh, layout will be a pipeline stage too.
- **input events** - notifications that something happened, either outside
  the component code (key presses, pointer moves, scrolling, timers expiring)
  or in Alia's own interaction state (focus or pointer gain and loss) -
  Components may respond by posting effects.
- **internal events** - events that Alia issues to ask components for
  something - There are two kinds, following the usual command-query
  separation:
  - **commands** ask components to make a change (e.g., scrolling an element
    into view). Components respond by posting effects, and they may
    acknowledge the command in the event itself.
  - **queries** ask components for information without changing anything
    (e.g., finding the focusable element before or after a given one).
    Components answer by writing into the event, and they must not post
    effects.

**event type** - the specific type of an event (e.g., key press, scroll into
view, refresh) - An event's type determines its pass type and its properties.

**pass type** - the coarse, switch-worthy classification of a pass that
component code branches on (e.g., refresh, interaction, output) - Since every
pass delivers exactly one event, the pass type is determined by the event's
type. See "Pass types and event properties" in
[passes_and_effects.md](passes_and_effects.md). (The code currently calls this
the event "category".)

**event properties** - per-event-type bits that describe an event along
independent axes (e.g., whether it may post effects, whether it's internal,
whether it's targeted) - See "Pass types and event properties" in
[passes_and_effects.md](passes_and_effects.md).

See "Kinds of events" in [passes_and_effects.md](passes_and_effects.md) for
how these map onto the event categories in the current code.

**pass** - one top-down run through the component code to deliver a single
event

**traversal** - the mechanics of walking the component tree during a pass -
A pass and its traversal generally correspond one-to-one. The pass says *why*
the tree is being walked, while the traversal says *how* it's walked.

**refresh** - a pass whose purpose is to let the application observe external
state and re-specify its UI - A single refresh can take multiple refresh
passes if one of them is marked as incomplete. See
[passes_and_effects.md](passes_and_effects.md).

**layout assumption** - an assumption that a component makes during refresh
about its own layout results (e.g., its assigned width or the visible part of
its content) - It's encoded in the layout tree and verified during layout
resolution, and if it fails, another refresh pass is issued. See "Layout
assumptions" in [layout.md](layout.md).

**frame** - the period between successive presentations of the UI - A frame
may involve delivering several events and generally involves several passes.

**effect** - a deferred mutation that a component posts during a pass instead
of mutating state in place - Effects run in FIFO order after the pass
completes. See [passes_and_effects.md](passes_and_effects.md).

**action** - a C++ API object that describes which effects to post in response
to an event - Actions are built at the call site and passed into components,
much like signals.

**signal** - a value that a component reads (and possibly writes) through a
uniform interface that also communicates availability (e.g., the value isn't
ready yet) and writability - In the C ABI, signals are small structs that are
built at the call site. In C++, they are still built at the call site but are
composable objects (or raw values) that satisfy a signal concept.

## Memory and identity

**substrate** - the persistent, memory-resident structure that Alia builds by
observing component traversals - It's made of blocks that correspond to
regions of component control flow, and it holds the retained data (state and
cached data) of components. (This was called the "data graph" in previous
generations of Alia.)

**block** - a contiguous region of substrate memory that corresponds to a
section of component code that is executed (or not executed) as a unit

**anchor** - a slot within a block where a child block (typically a
conditional one) attaches

**keyed block** - a block whose identity comes from an application-supplied
key rather than its position in the traversal - Keyed blocks live in key
tables. (These were "named blocks" in previous generations of Alia.)

**key table** - a substrate object that maps keys to keyed blocks - A pass
visits a table's keyed blocks within a **key scope**, and entries that a
refresh pass doesn't visit are swept at the end of the scope.

**discovery** - the first traversal of a block (or the code that defines it),
during which Alia measures its memory layout and the number of instance IDs it
needs - The result is memoized in the block's spec.

**instance ID** - a 64-bit ID that identifies one incarnation of a component
instance (or substrate identity slot) - Instance IDs are minted from a pool and
never reused, so an instance that's destroyed and recreated gets a new ID.

**element ID** - the identity of an interactive element: an instance ID, a
part number and a route ID - See [ids_and_routing.md](ids_and_routing.md).

**routing node** - a component (or block) that takes part in targeted event
delivery by checking whether the target is inside it - Memoized components
are always routing nodes, and keyed blocks are routing nodes by default.
Routing nodes also carry the dirty bits that let refresh passes find what
needs to be rerun.

**route ID** - an index into the kernel's routing table that identifies the
innermost routing node enclosing an element - The full route is recovered by
following parent links. A route ID is only meaningful together with the
instance ID that it's bundled with.

**draw ID** - the identity of something that a component draws: an instance
ID and a part number - Retained renderers key their nodes by draw ID. See
[ids_and_routing.md](ids_and_routing.md).

**structured ID** - a variable-size, comparable identity value built from typed
primitives (integers, pointers, byte strings and pairs) - The name describes
the type, not what it identifies. Keys, value IDs, path IDs and context IDs are
all roles that structured IDs play. In code, these are the unqualified
`alia_id_*` types (e.g., `alia_id_view` and `alia_captured_id`). See
[ids_and_routing.md](ids_and_routing.md).

**key** - a structured ID that identifies a keyed block, so that the block
keeps its state when it moves within the evaluation order - Keys usually come
from the application's data (e.g., the ID of a list item).

**value ID** - a structured ID that identifies a particular version of a value,
for change tracking - It must change whenever the value changes.

**path ID** - a structured ID that describes the structural position of
something within the substrate, as a path from the root - Path IDs survive the
destruction and recreation of instances. See
[ids_and_routing.md](ids_and_routing.md).

**context ID** - a structured ID that identifies the state of the ambient
inputs of a pass - The metrics ID covers inputs that affect measurement (e.g.,
the font and spacing), and the paint ID covers inputs that only affect drawing
(e.g., colors).

## Lifecycle, retention and state

A substrate block is either active, inactive or destroyed. Only refresh passes
should change which of these states a block is in. See
[substrate.md](substrate.md).

**deactivation** - the transition of a block from active to inactive - The
block stays in memory, but its cached data is dropped and its transient state
is reset. It becomes active again when it's next traversed. (Objects are
called with `ALIA_SUBSTRATE_CLEAR_CACHE`, which is planned to be renamed to
`ALIA_SUBSTRATE_DEACTIVATE`.)

**destruction** - the release of a block and everything in it - Objects are
called with `ALIA_SUBSTRATE_DESTROY`.

Data that components can access is either ephemeral or retained:

- **ephemeral** - limited to a single pass (i.e., it lives for less than a
  frame) - This is pass-local data, such as scratch memory, the current event
  and the effect log.
- **retained** - kept across frames in the substrate, tied to a block

**ephemeral context** - a context without access to the substrate, so it can
only use ephemeral data - In C++, this is a `context` whose `HasSubstrate`
parameter is false. (This was called a "dataless" context in previous
generations of Alia.)

**cached data** - retained data that can be recomputed - Cached data is
dropped when its block is deactivated, and it may be dropped at other times
too (e.g., under memory pressure).

**state** - retained data that can't be recomputed (e.g., whether a panel is
expanded) - State has one of the following **lifetimes**, each defined by
the first transition that it doesn't survive:

- **transient** - reset when its block is deactivated, so that hidden content
  starts over when it's shown again
- **instance lifetime** - kept for as long as its block exists, including
  while the block is inactive - This is the default (and what `use_state`
  provides now).
- **persistent** - saved when its block is destroyed and restored when a block
  is created at the same path - It's kept in memory or, through an
  application-supplied backend, beyond the lifetime of the application.

See [state.md](state.md).

## The UI layer

**virtual container** - a component (e.g., a virtual list) that only invokes
the items that are visible (plus pinned items) and represents the rest with
estimated filler - See [virtualization.md](virtualization.md).

**scroll anchor** - the key of an item and an offset within it, which serves
as the scroll position of a virtual container - Scroll anchors are unrelated
to substrate anchors. See [virtualization.md](virtualization.md).

**element** - the smallest interactive unit of a UI (something that can be
hovered, clicked or focused)

**display list** - the output of one UI pass as a plain data structure - See
[display_lists.md](display_lists.md) for this and related terms (surface,
renderer, platform, scope).

## System composition (provisional)

**system** - the persistent composition of the Alia core with a complete set of
backends: one renderer per surface kind, one or more text engines and one of
each platform service

**service** - one component of a system (e.g., a renderer, a text engine, a
clipboard)

**facet** - one component of a context (e.g., the kernel context, the styling
state, an application's own data) - Systems and contexts have parallel
structures, but the system is persistent while the context is pass-local.

## The platform (provisional)

**platform** - the portable environment that an Alia application runs in (its
window or page, its loop, stock assets and services) - It plays the role for
an Alia app that the browser plays for a web app. Note that the core's
platform interface (`alia_platform_ops`) currently uses the word in a narrower
sense. See [platform.md](platform.md).

**host** - a driver that provides a window (or a page) and a loop through the
platform's host interface

**shell** - the chrome that the platform wraps around an application's
content (e.g., the underlay, padding and zoom)

## Writing conventions

- "Alia" is capitalized in prose. (It's still stylized in lowercase in its
  logo.)
- "ID" is written in capitals (e.g., "instance ID", "element ID").
- In text, a "typeface" is size-independent, while a "font" is a typeface at a
  particular size. Neither is a "family". (See `alia/abi/ui/text.h`.)
