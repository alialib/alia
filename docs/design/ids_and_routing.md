# IDs and Routing

This document describes how Alia identifies component instances, their parts
(interactive elements and drawn content) and values, and how events are routed
to elements. Terms are defined in [glossary.md](glossary.md). Related work
items are in [roadmap.md](roadmap.md).

Status: Instance IDs, element IDs, draw IDs and structured IDs are
implemented. Structural paths can be computed
(`alia_substrate_path_for_object`). Path overrides and targeted routing
(including the routing table) are not implemented yet. The route field of
element IDs is always 0 for now (see `alia_element_id_here`).

## Kinds of IDs

Alia needs to identify things for several different purposes, and no single
form of ID is good at all of them. There are two main forms of identity for
component instances: instance IDs and path IDs. Element IDs and draw IDs are
built on top of instance IDs to identify the individual parts of an instance.

All of these except path IDs are fixed-size handles that Alia mints or
derives. Structured IDs are a separate, more general type: variable-size,
comparable values built from typed primitives. Path IDs are one role that
structured IDs play. Keys, value IDs and context IDs are others.

## Instance identity

### Instance IDs

An instance ID (`alia_instance_id`) identifies one incarnation of a component
instance. Instance IDs are 64-bit values minted from a pool that's owned by
the kernel, and they're never reused. Each substrate block memoizes the number
of identity slots it needs (as part of its spec), so a block's IDs form a
contiguous range (`alia_instance_id_range`).

Instance IDs are cheap to store and compare, and ranges make bulk operations
cheap. For example, when a block is deactivated or destroyed, the substrate
records its range in the deactivation log, and consumers like retained
display trees use that to drop content without searching for it.

The limitation of instance IDs is that they're only valid as long as the
associated block exists. If an instance is destroyed and recreated (e.g., a
list item that scrolls far offscreen and has its block collected), it gets a
new ID. This makes instance IDs a good fit for things like animation state,
hover tracking and display list identity, but not for things that must survive
an instance coming and going.

(Instance IDs replace an earlier idea of "short-form" IDs made of a substrate
address and a generation counter.)

#### The substrate owns instance ID lifetimes

Status: planned. Currently, the kernel's ID pool is also reachable through the
ABI (`alia_kernel_instance_ids`), although nothing outside the kernel uses it.

The deactivation log is only useful if it's complete. Consumers keyed by
instance ID (e.g., retained display trees and the DOM renderer's nodes) rely on
it to learn when content goes away. An ID minted directly from the pool
wouldn't belong to any block, so its removal would never be logged, and
anything keyed by it would leak. So the substrate should be the only source of
instance IDs:

- IDs owned by blocks are allocated when a block is initialized and logged when
  it's deactivated or destroyed (as they are now).
- IDs that are needed outside of any traversal (e.g., for things owned by the
  system rather than the component tree, like a shell's chrome or a devtools
  overlay) are allocated and released through the substrate explicitly
  (something like `alia_substrate_alloc_ids(system, count)` and
  `alia_substrate_release_ids(system, range)`). Releasing a range records it
  in the deactivation log. Such ranges can't be reactivated, so their entries
  never need to be retracted.

With every live instance ID belonging to a range that the substrate tracks,
the log is a complete account of IDs that are no longer live. Development
builds could also check that an ID belongs to a live range.

### Path IDs

A path ID describes the structural position of something within the substrate
as a path from the root. Path segments are either offsets within parent blocks
(for most of the structure) or explicit keys (for keyed blocks). Paths are
constructed lazily, only when they're needed. They're arbitrarily long and
more expensive to work with than instance IDs, but they survive the
destruction and recreation of instances, so they're the right tool for:

- focus, which must persist even if the focused element temporarily
  disappears
- state persistence beyond the lifetime of an instance (see
  [state.md](state.md))
- externalization (e.g., saving UI state to disk or exposing it in URLs)
- durable event targets, which are resolved to live element IDs before
  routing (see "Durable targets" below)

There are two ways that a path can become stable enough to externalize:

- *explicit key paths* - The application provides explicit keys at significant
  points in the traversal: key scopes, keyed blocks (which already require
  keys) and persistent data usage sites. Applications can optionally add keys
  at other scopes for their own purposes. This produces a path that stays
  stable across application versions as long as the key structure stays
  consistent.
- *implicit traversal paths* - Without explicit keys, the path is made of block
  offsets. It's stable within an application instance, but it can change
  whenever the code changes. These paths can be externalized only if the
  stored data is never reused across application versions.

For externalization, sections of a path can be overridden with readable
segments (e.g., `/settings/` instead of an arbitrary sequence of offsets).
Overrides break the relationship between the path and the substrate structure,
so resolving an overridden path back to a live element needs a way to undo
them (or a variant of the path that doesn't apply them).

## Part identity

A component instance often has several parts that need their own identities,
either as things the user can interact with or as things that get drawn. Both
kinds of part identity pair the instance ID of the component with a part
number. The part numbers of the two kinds are independent of each other.

### Element IDs

An element ID (`alia_element_id`) identifies an interactive element. It
combines:

- the instance ID of the component that owns the element
- a part number - A component's interactive parts (e.g., the thumb of a
  slider, the data points of a chart, or the links in a block of text) share
  the component's instance ID and are numbered by part. By convention, part 0
  is the component's main element.
- a route ID, which tells the event system how to reach the element (see
  "Routing" below)

### Draw IDs

A draw ID (`alia_draw_id`) identifies something that a component draws. It
pairs the component's instance ID with a part number that distinguishes the
draw commands that the component emits. Retained renderers (like the DOM) key
their nodes by draw ID, so a component should keep its part numbers stable
from frame to frame.

Each component manages its own draw part numbers. Drawing primitives take the
exact draw ID of the one command that they emit. Utilities that may emit
several commands take the first draw ID of a block of parts and return the
first draw ID after the block that they own, so a component can thread the
draw ID through successive utilities. A utility that draws a bounded number of
things owns a fixed block, regardless of how many it actually draws, which
keeps the part numbers of later utilities stable. Utilities that draw a
variable number of things are best placed last. (See
`alia/abi/ui/drawing/ids.h` for the details.)

Draw IDs are part of the drawing contract, which is listed among the
normative interfaces in [principles.md](principles.md) and doesn't have its
own design document yet.

## Structured IDs

A structured ID is a general-purpose identity value. It's built from typed
primitives (integers, pointers, byte strings and pairs), it can be compared
for equality, and it can be captured from a temporary view into owned
storage. Unlike instance, element and draw IDs, which are fixed-size handles
that Alia mints or derives, a structured ID can be any size.

The name describes the type, not what it identifies. Structured IDs play
several distinct roles, which share the type but shouldn't be confused with
each other:

- **keys** identify keyed blocks, so that a block keeps its state when it moves
  within the evaluation order (`alia_substrate_begin_keyed_block`). Keys
  usually come from the application's data (e.g., the ID of a list item).
- **value IDs** identify a particular version of a value. They're used for
  change tracking. For example, a large signal value carries a value ID that
  must change whenever the value changes, and memoized components compare the
  value IDs of their arguments (see
  [passes_and_effects.md](passes_and_effects.md)).
- **path IDs** describe a position in the substrate (see "Path IDs" above).
  `alia_substrate_path_for_object` returns one.
- **context IDs** identify the state of the ambient inputs of a pass. The
  metrics ID and paint ID in `alia_context_ids` change whenever the inputs
  that affect measurement or drawing change.

### Naming in code

In code, structured IDs are the `alia_id_*` family: `alia_id_view` (a
temporary view), `alia_captured_id` (an owned copy), `alia_id_pair`, the
`alia_id_view_make_*` constructors and the capture support in
`alia/abi/kernel/ids.h`, along with the C++ machinery in `alia/kernel/id.hpp`.

These names don't include "structured", and that's intentional. The rule is
that an unqualified "ID" in a type name means a structured ID, since it's the
one general-purpose kind of ID, while qualified names (`alia_instance_id`,
`alia_element_id`, `alia_draw_id`) are specific fixed-size handles. Adding
"structured" to every name in the family would make them much longer (e.g.,
`alia_structured_id_view_make_u64`) without making them much clearer, and an
abbreviation would be cryptic. The distinction between views and captured IDs,
which is already in the names, matters more.

What matters most for readers is the *role* that a structured ID plays, so
parameters and fields that hold structured IDs should be named by role (e.g.,
`key`, `value_id`, `path`), as the `key` parameter of
`alia_substrate_begin_keyed_block` already is. The header comment in
`alia/abi/kernel/ids.h` should also use the term "structured ID" and explain
this rule.

If the unqualified name causes real confusion in practice, this can be
revisited.

### Rejected: change tracking within composite values

An idea that was considered and rejected is to give composite data structures
(maps, structs, arrays) value IDs that can tell callers which parts of the
structure have changed. That would make the signal system much more
sophisticated than it should be. Applications that need fine-grained change
tracking should track changes in their own containers and avoid wrapping the
whole container in a single signal.

## Routing

Status: proposal. None of this is implemented yet.

Routing lets an event that targets a single element be delivered without
traversing the whole component tree. During a targeted pass, each routing node
only needs to answer one question: is the target inside me? If not, its
content is skipped.

### Routing nodes

Components opt in to being routing nodes. Memoized components are always
routing nodes, and keyed blocks (which includes all large lists) are routing
nodes by default. Other routing nodes are defined explicitly.

Only routing nodes take part in routing. Structure between two routing nodes
(conditionals, loops, ordinary blocks) doesn't need to be represented in a
route. When a routing node is on the route, its content is traversed normally,
and any nested routing nodes check for themselves whether they're next on the
route. So non-routing content within a routing node is traversed, which is
exactly the granularity that the placement of routing nodes chooses.

### The routing table

The kernel keeps a table of routing nodes. Each entry records the node's
parent entry, the instance ID of the node itself, its dirty bits (see "Dirty
tracking" in [passes_and_effects.md](passes_and_effects.md)) and possibly its
depth. An entry is allocated when a routing
node's block is initialized and freed when the block is destroyed (through a
substrate object's `DESTROY` cleanup). It survives deactivation, so routes into
retained content stay valid. Freed entries can be reused.

A route ID (the `route` field of `alia_element_id`) is an index into this
table, identifying the innermost routing node that encloses the element. The
full route is recovered by following parent links from that entry. This keeps
element IDs fixed-size.

Skipping a routing node's content also means skipping its layout placements,
which the current placement stream doesn't support directly. Entries in the
routing table might also record where each node's placements start. See
"Skipping and placement structure" in [layout.md](layout.md).

### Stale routes

A route ID is only as useful as the instance ID that it's bundled with. Since
an entry is only freed when its block is destroyed (along with everything
inside it), a stale route ID means that the target element is gone too, so
route IDs don't need to survive reconstruction. However, element IDs are held
across passes (for focus, hover, capture, timers, platform hit testing and
asynchronous results), so stale route IDs must be handled safely:

- Route IDs are indices, not pointers, so a stale one can't dangle. Following a
  stale index simply leads to some other valid node (or the table's bounds
  check fails).
- The final match at the target compares instance IDs, which are never reused,
  so a stale route can never deliver an event to the wrong element. At worst,
  it wastes some traversal before the event is dropped.

### Durable targets

Targets that must survive reconstruction (e.g., focus on an element whose
instance is destroyed and recreated, or an element in content that isn't
currently instantiated) are identified by path IDs or keys instead. Those are
resolved to a live element ID first (e.g., through a query or after a
refresh), and the event is then routed by that element ID. Routing itself never
deals with paths.

### Large containers

A list built with an ordinary loop still runs the loop during a targeted pass,
and each item (as a routing node) checks itself. That's cheap and unavoidable
unless the container controls its own iteration. A container that does (e.g.,
a virtualized list) could add an index or key to the route as a hint, so that
it can jump directly to the right item. This would be opt-in per container.

### Rejected: path-based routes

An earlier design derived routes from substrate paths, with each routing node
storing and checking its own portion of the path relative to its routing parent
(e.g., `/(0/16/0)/(8/4)/`). That would let implicit structure (conditionals and
blocks) take part in culling, but it would cost a check at every implicit node
on every pass, tie routing to the internal layout of the substrate, and raise
the question of whether a route could change between when it was recorded and
when it was used. Explicit routing nodes make it unnecessary.

### Event delivery

Events that target a single element are routed directly to it. Since
components don't mutate state during a pass (see
[passes_and_effects.md](passes_and_effects.md)), delivering an event to more
than one component doesn't create ordering hazards, so multiple components
could act on the same event if that turns out to be useful. Whether events
bubble (and how) is still open.

Infrastructure components like devtools may need to observe all events. If
that's supported, it should be through a dedicated observer mechanism rather
than general multicast.

Components that are known to be safe to invoke on their own could eventually
be invoked directly when an event is routed to them, without invoking their
ancestors. The consequences of this aren't well understood yet, and it may
turn out to be its own kind of routing node. See "Direct invocation" in
[passes_and_effects.md](passes_and_effects.md).

## Open questions

- Will events bubble (i.e., will routing nodes act on events that target their
  descendants)? If so, stale routes stop being harmless. A reused table entry
  can name the wrong ancestors, which would then act on an event meant for an
  element that no longer exists. Options:
  - Only bubble if the target was actually found during the traversal. Since
    instance IDs are never reused, a stale route never finds its target. This
    is sufficient for correctness and needs no extra bits.
  - Add a generation counter to each table entry (and to route IDs, e.g., by
    splitting the 32 bits into an index and a generation). A mismatch rejects
    a stale route before any traversal. This would mainly be an optimization
    on top of the first option.
- What's the exact cost of tracking the current routing node in the context,
  and is it cheap enough to do in every pass? (Routing isn't the only thing
  that needs it. Dirty tracking needs it during refresh, so that state
  objects, asynchronous requests and layout assumptions can record the route
  of their enclosing routing node.)
