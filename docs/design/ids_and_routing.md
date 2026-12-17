# IDs and Routing

Status: partially implemented. Instance IDs, element IDs, draw IDs and
structured IDs exist, and structural paths can be computed
(`alia_substrate_path_for_object`). Path overrides, sole substrate ownership
of instance IDs and targeted routing (including the routing table) don't. The
route field of element IDs is always 0 for now (see `alia_element_id_here`).
Value IDs are scoped (see "Value IDs"). States and text buffers count their
own changes.

This covers how Alia identifies component instances, their parts and values,
and how events are routed to elements. Terms are in
[glossary.md](glossary.md).

## Decisions

### Kinds of IDs

- **No single form of ID serves every purpose.** Instances have instance IDs
  and path IDs. Element IDs and draw IDs build on instance IDs to identify
  parts. All of these except path IDs are fixed-size handles that Alia mints
  or derives. Structured IDs are a separate, general type (variable-size,
  comparable values built from typed primitives), and path IDs, keys, value
  IDs and context IDs are roles that it plays.

### Instance IDs

- **An instance ID (`alia_instance_id`) identifies one incarnation of an
  instance.** It's 64 bits, minted from a kernel-owned pool and never reused.
  Each field of a block has one, so a block's IDs form a contiguous range
  (`alia_instance_id_range`), and a field's ID is the one at its index. Ranges make bulk operations
  cheap. For example, the deactivation log records a block's range, and
  retained display trees use that to drop content without searching.
- **Instance IDs only live as long as their block.** A recreated instance gets
  a new one. They suit animation state, hover tracking and display list
  identity, but not things that must survive an instance coming and going.

### Path IDs

- **A path ID is a structural position, as a path from the root.** Segments are
  positions within parent blocks (an object's offset within its own block,
  and each block's position among its parent's fields) or explicit keys (for
  keyed blocks). Paths are
  built lazily, can be arbitrarily long and cost more than instance IDs, but
  they survive destruction and recreation. That makes them the tool for focus
  (which must persist while its element is temporarily gone), keys for
  external state (see [state.md](state.md)), externalization (e.g., saving to
  disk, URLs) and durable event targets.
- **There are two kinds of stable path.** Explicit key paths use
  application-provided keys at key scopes, keyed blocks, sites of external state
  and wherever else the application wants them. They stay stable across
  application versions as long as the key structure does. Implicit traversal
  paths are made of block offsets. They're stable within one run but can change
  with the code, so they may only be externalized if the data is never reused
  across versions.
- **Each block adds one segment to a path, which depends on what holds it**
  (`alia_substrate_path_for_object`). A block in a mount point field adds the
  field's index. A conditional's branch adds the field's index paired with
  the branch's index, and a switch's case adds it paired with the case's
  key. The pairs keep a path through a branch from ever equaling one
  through a mount point. What holds a block is part of the traversal's state
  (in the cursor) and not of the block's type, since blocks of one type can be
  held by different things. Branches are identified
  by their indices rather than their block types, since type indices depend
  on the order of discovery, so they'd differ between runs of the same code.
- **A keyed block's path goes through its table, not its scope.** Its stable
  identity is its table and its key, since entries move between scopes and
  keep their blocks (e.g., when an item is dragged from one list to
  another). So it adds the index of its key space's field paired with its
  key, and the path continues from the block that holds that field, skipping
  the blocks between the table and the scope. A scope is in its table's
  block (or a block nested in it), so that block is on the traversal stack,
  and it's found by its instance IDs, since each block owns a range of them.
  If a key is visited more than once in a pass (which only builds other than
  development ones allow), the field's index is paired with the number of the
  occurrence, for each one after the first. So those blocks' paths are
  different, and none of them can equal the path of another key.
- **Nothing under a block that's being discovered has a path.** Discovery
  discards it at the end of the pass, including blocks whose types are
  already known, which are shadow blocks (see "Discovery" in
  [substrate.md](substrate.md)).

### Part identity

- **Element IDs and draw IDs both pair the component's instance ID with a part
  number**, and the two numberings are independent.
- **An element ID (`alia_element_id`)** identifies an interactive element: the
  owner's instance ID, a part number (by convention, 0 is the main element,
  and parts like a slider's thumb, chart points or text links share the
  instance ID) and a route ID (see "Routing").
- **A draw ID (`alia_draw_id`)** identifies something a component draws.
  Retained-mode renderers (like the DOM) key their nodes by draw ID, so part
  numbers should be stable from frame to frame.
- **Each component manages its own draw part numbers.** Primitives take the
  exact draw ID of their one command. Utilities that may emit several take the
  first draw ID of a block and return the first one after it, so IDs can be
  threaded through successive utilities. A utility with a bounded count owns a
  fixed block regardless of how many it draws (keeping later part numbers
  stable), and variable-count utilities are best placed last. Details are in
  `alia/abi/ui/drawing/ids.h`. Draw IDs are part of the drawing contract,
  which is a normative interface (see [principles.md](principles.md)) without
  its own document yet.

### Structured IDs

- **A structured ID is a general identity value**: built from typed primitives
  (integers, pointers, byte strings and pairs), comparable for equality and
  capturable from a temporary view into owned storage.
- **The name describes the type, not what it identifies.** Its roles share the
  type but shouldn't be confused: keys (so that a keyed block keeps its state
  when it moves within the evaluation order, usually from application data),
  value IDs (a version of a value, for change tracking - A large signal value's
  value ID must change whenever the value does, and memoized components compare
  their arguments' value IDs, as in
  [passes_and_effects.md](passes_and_effects.md).), path IDs, and context IDs
  (the metrics and paint IDs in `alia_context_ids`, which change when the inputs
  to measurement or drawing change).
- **Structured IDs are in base** (`alia/abi/base/ids.h`), not the kernel. They
  depend on nothing in the kernel, the layers above it use them as values,
  and introspection (also in base) reports them as values
  (see "Modules and names" in [inspection.md](inspection.md)). Instance IDs
  stay in the kernel, which allocates them.

#### Naming in code

- **Unqualified "ID" in a type name means a structured ID** (the `alia_id_*`
  family: `alia_id_view`, `alia_captured_id`, `alia_id_pair`, the
  `alia_id_make_*` constructors and capture support in
  `alia/abi/base/ids.h`, plus `alia/base/ids.hpp`). Qualified names
  (`alia_instance_id`, `alia_element_id`, `alia_draw_id`) are fixed-size
  handles. That's because it's the one general-purpose kind of ID. Adding
  "structured" would make names much longer
  (`alia_structured_id_make_u64`) without making them clearer, an
  abbreviation would be cryptic, and the view/captured distinction matters
  more.
- **Functions are named after the concept, not the struct that carries it.**
  Operations on structured IDs are `alia_id_*` (`alia_id_make_u64`,
  `alia_id_equal`, `alia_id_hash`, `alia_id_copy_into`), even though they
  take and return `alia_id_view`, since that's how IDs are passed. Only
  operations that apply to the owned form alone are `alia_captured_id_*`
  (`alia_captured_id_capture`, `alia_captured_id_release`). The type name
  carries the ownership warning where it matters (a stored field), and the
  most common calls stay short, as with C's `FILE*` and `fopen`.
  - *Rejected:* `alia_id_view_*` for everything that takes a view. It's
    longer on the most common calls (the constructors) and only lets a
    reader find the functions by searching for the type's name.
  - *Rejected:* renaming `alia_id_view` to `alia_id`. The borrowed form is
    the common one, and C usually marks ownership rather than borrowing, but
    `alia_id_view key;` in a record reads as a mistake at review time, while
    `alia_id key;` doesn't. A view whose data is gone isn't caught at run
    time, and tests with integer keys won't find it.
- **Parameters and fields holding structured IDs are named by role** (`key`,
  `value_id`, `path`), as `alia_substrate_begin_keyed_block`'s `key` already
  is. The `ids.h` header comment explains this rule.
- Revisit this if the unqualified name causes real confusion.

#### Capture

- **A captured ID (`alia_captured_id`) is a view that owns a copy of its
  out-of-line data.** That data (a long string's bytes, a pair's node or a
  custom ID's external data) is copied into one block of storage. The root's
  data comes first, and each pair's halves follow it, each starting at a
  multiple of `ALIA_ID_STORAGE_ALIGN` (8). So the view points at the start
  of the block, and the block's size can be computed from the view
  (`alia_id_storage_size`), which makes the view all that's needed to
  release it. An ID without out-of-line data needs no storage.
  - Callers either let `alia_captured_id_capture` allocate the storage with
    a general allocator (which they pass again to release it), or provide
    the storage themselves (`alia_id_copy_into`), as the block store
    does, after each entry.
  - *Rejected:* a slab with the `alia_captured_id` at its start and the data
    after it. The view couldn't be a field of its own, so every caller that
    stored small IDs inline kept a second pointer to a slab for large ones,
    and five callers wrote that by hand.
  - *Rejected:* offsets instead of pointers, so that a copy could be moved
    bytewise. Every read as a view would need a translation, and nothing
    moves captured IDs.
- **Custom ID types own their data.** A type's vtable has `equals`, `hash`,
  `copy` (null to copy bytewise) and `release` (null if there's nothing to
  release). A copy is one object at the start of its storage, and anything
  that it points to is its own (as a C++ object's heap memory is). That
  leaves room for IDs that borrow arbitrary objects (with the view pointing
  at the live object, and only a capture copying it), for equality that
  isn't bytewise, and for copies that hold resources.
  - Views are copied bytewise, so inline custom data is never copied or
    released by hooks. A type that needs them makes external IDs.
  - A custom type's data can require an alignment of at most
    `ALIA_ID_STORAGE_ALIGN`.
  - *Rejected:* a capture callback that ran twice (once to measure and once
    to write into a bump-allocated slab), which let a type pack data of any
    size into the slab. Owning its data is simpler, and it's what C++ types
    do anyway.
  - *Rejected:* dropping custom types, building IDs only from the built-in
    types and pairs. It would rule out IDs that borrow arbitrary C++
    objects, as legacy's `simple_id_by_reference` did.
- **Inline IDs can be compared without a call.** The bytes of an inline
  payload that an ID doesn't use are zero, so `alia_id_equal_inline`
  compares inline built-in IDs bytewise and calls `alia_id_equal` for
  the rest. The substrate uses it for keys (a switch's key, a key scope's
  predicted key and block store lookups), and so do the other comparisons
  that run on every pass (context IDs, style IDs and text value IDs).

### Value IDs

- **Value IDs have scopes, like other IDs.** A value ID only has to be
  unique within its scope, and whatever uses one has to respect its scope.
- **A source whose value only flows down the component tree counts its own
  changes.** Its value ID is unique for the consumers below it, each of which
  is identified by its call site. A count is small (32 bits), and it says how
  often the value has changed, which the inspector shows. States and text
  buffers do this, with the low bit of the revision saying whether there's a
  value.
- **Counts only flow down the component tree.** Every consumer of a source
  is in the source's block or below it, so a block's consumers are destroyed
  along with its sources, and a recreated source's count only starts over
  for consumers that are new too. This mostly follows from what memory
  safety already requires: a signal can't outlive the block that owns its
  storage. Something that passes a value upward or sideways (e.g., a callback
  that an ancestor keeps, a context slot that a descendant writes, or a list
  item that publishes its state to a header above the list) copies the value
  into storage that the receiver owns, which counts its own changes.
- **A count never goes back while its storage exists.** Clearing a value (or
  dropping it from a cache) counts as a change, since a consumer in the same
  block may have seen the old count. A source that counts therefore has the
  block lifetime, so the substrate never resets it, and it drops its contents
  itself (see "Lifetimes, lifecycle bits and roles" in
  [substrate.md](substrate.md)).
- **Whatever chooses between sources tags the choice.** A consumer that's fed
  by different sources at different times could otherwise see the same count
  for different values. So a selection combines the branch with the chosen
  source's value ID (e.g., as a pair). This is a rule for code that chooses,
  and nothing enforces it yet. In C++, `conditional` should use a variant of
  its branches' value IDs, whose index is the branch. (It currently uses the
  value itself, which only makes sense for small values.) C's value IDs are
  structured IDs, so C can do the same, with a helper. Both are tracked in
  the roadmap.
  Note that `if (x) push(A) else push(B)`, where the content that follows
  picks up either value from the context, is a choice with nothing to tag
  it, so values that are pushed that way need a wider scope.
- **Minted revisions have the kernel's scope.** `alia_kernel_mint_revision`
  gives revisions that are unique across the kernel, for values whose IDs
  leave the tree: caches that are shared between call sites (which the style
  system may grow) and the async result store
  ([async.md](async.md)). Nothing outside the tests calls it (or
  `alia_text_with_revision`, which pairs text with such a revision) yet, so
  whether they stay is open (tracked in the roadmap). Palettes have serial
  numbers with the UI system's scope, from a counter of their own (see
  [style_environment.md](style_environment.md)).
- **An instance ID paired with a count lifts the count to the kernel's
  scope.** It's unique across sources and incarnations, so a source could
  offer it to consumers outside the tree.
- **A cache that's shared between call sites can't be keyed on counts.**
  Today, the consumers of value IDs in the core are the text block handle and
  style overrides (`alia_style_override_push`), and both are per call site.
- *Rejected:* minting a revision for every source (as text buffers did) -
  Every source paid 64 bits, and the numbers said nothing about the value,
  though most values only flow down the tree.

## Contracts

- Instance IDs are never reused.
- Components should keep their draw part numbers stable from frame to frame.
- A value ID must change whenever its value does.
- A value ID that counts its source's changes only flows down the component
  tree, and the count never goes back while its storage exists (see "Value
  IDs").

## Rejected

- **Change tracking within composite values** (value IDs that say which parts of
  a map, struct or array changed) would make signals far too sophisticated.
  Applications that need fine-grained tracking should track changes in their own
  containers instead of wrapping a whole container in one signal.
- **Path-based routes** (each routing node checking its slice of a substrate
  path relative to its routing parent, e.g., `/(0/16/0)/(8/4)/`) would let
  implicit structure take part in culling. But they cost a check at every
  implicit node on every pass, tie routing to the substrate's layout, and
  raise the question of whether a route could change between recording and
  use. Explicit routing nodes make them unnecessary.

## Proposals

### The substrate owns instance ID lifetimes

Today, the kernel's pool is reachable through the ABI
(`alia_kernel_instance_ids`), though nothing outside the kernel uses it.

- **The substrate should be the only source of instance IDs**, because
  consumers keyed by instance ID (retained display trees, DOM renderer nodes)
  rely on the deactivation log being complete. An ID minted outside a block is
  never logged, so anything keyed by it leaks.
- **Block-owned IDs** are allocated when a block is initialized and logged
  when it's deactivated or destroyed (as now).
- **IDs needed outside any traversal** (e.g., a shell's chrome or a devtools
  overlay) are allocated and released through the substrate explicitly
  (something like `alia_substrate_alloc_ids` and
  `alia_substrate_release_ids`). Releasing logs the range, and such ranges are
  never reactivated, so their entries are never retracted.
- The log is then a complete account of IDs that are no longer live, and
  development builds could check that an ID belongs to a live range.

### Path overrides

- **Sections of a path can be overridden with readable segments** (e.g.,
  `/settings/`) for externalization. That breaks the link to the substrate
  structure, so resolving an overridden path needs a way to undo the overrides
  (or a variant without them).

### Routing

- **Routing delivers an event that targets one element without traversing the
  whole tree.** During a targeted pass, each routing node only asks whether
  the target is inside it, and skips its content if not.
- **Routing nodes are opt-in.** Memoized components always are, keyed blocks
  (including all large lists) are by default, and others are explicit.
  Structure between routing nodes (conditionals, loops, ordinary blocks)
  isn't represented in routes. Content inside a routing node on the route is
  traversed normally, and nested routing nodes check for themselves, so the
  placement of routing nodes chooses the granularity.
- **The kernel keeps a routing table.** Each entry records its parent entry,
  its node's instance ID, its dirty bits (see "Dirty tracking" in
  [passes_and_effects.md](passes_and_effects.md)) and maybe its depth. An
  entry is allocated when the node's block is initialized and freed on
  destruction (through its field's cleanup). Entries survive deactivation, so
  routes into retained content stay valid, and freed entries can be reused.
- **A route ID (the `route` field of `alia_element_id`) is an index of the
  innermost enclosing routing node's entry.** The full route comes from
  following parent links, which keeps element IDs fixed-size.
- **Skipping a routing node also skips its layout placements**, which the
  placement stream doesn't support directly. Entries might record where each
  node's placements start (see "Skipping and placement structure" in
  [layout.md](layout.md)).
- **Durable targets** (surviving reconstruction, or in content that isn't
  instantiated) are path IDs or keys, resolved to a live element ID first
  (e.g., through a query or after a refresh). Routing itself never deals with
  paths.
- **A container that controls its own iteration** (e.g., a virtualized list)
  could add an index or key to the route as an opt-in hint to jump straight
  to the item. Otherwise, a plain loop still runs during a targeted pass, with
  each item checking itself, which is cheap and unavoidable.
- **Events that target one element are routed directly to it.** Since
  components don't mutate state during a pass, several components could act
  on one event without ordering hazards, if that turns out to be useful.
  Infrastructure like devtools may need to observe all events. If that's
  supported, it should be through a dedicated observer mechanism, not general
  multicast.
- **Stale route IDs are safe.** Element IDs are
  held across passes (focus, hover, capture, timers, platform hit testing,
  async results), so stale route IDs will occur. An entry is only freed when
  its block (and everything in it) is destroyed, so a stale route ID means the
  target is gone too, and route IDs don't need to survive reconstruction.
  Route IDs are indices, not pointers, so a stale one can't dangle (it leads
  to another valid node or fails a bounds check). The final match compares
  instance IDs, so a stale route can never deliver to the wrong element. At
  worst, it wastes traversal.
- **Components known to be safe to run on their own might eventually be
  invoked directly** when an event is routed to them, without their
  ancestors. The consequences aren't well understood yet, and it may turn out
  to be its own kind of routing node (see "Direct invocation" in
  [passes_and_effects.md](passes_and_effects.md)).

## Open questions

- **Will events bubble?** If routing nodes act on events for their
  descendants, stale routes stop being harmless, since a reused entry can name
  the wrong ancestors. Options are to only bubble if the target was actually
  found (sufficient for correctness and needs no extra bits, since a stale
  route never finds its target) or to add a generation to each entry and
  route ID (e.g., splitting the 32 bits into index and generation), which
  rejects a stale route before any traversal. The latter is mainly an
  optimization on top of the former.
- **Should the kernel's event target have a neutral name?**
  `alia_element_id` (documented as an interactive element's identity) lives
  in `alia/abi/kernel/routing.h` and is the target of kernel events, though
  elements are a UI concept and the kernel shouldn't define anything like
  "interaction" (see "Pass types and event properties" in
  [passes_and_effects.md](passes_and_effects.md)). Animation is in the kernel
  too. No client other than the UI layer exercises the split yet (see
  [external_integration.md](external_integration.md)).
- **Should a path be a sequence rather than nested pairs?** A path is a list
  of segments, but the only compound ID is a pair, so it's folded into a
  chain of them (`((root, a), b)`, so that the left side of each pair is the
  path to the enclosing block). Building one allocates a pair for each level,
  and comparing, hashing and capturing one recurse through the chain. A
  built-in sequence ID (an array of segment views, compared element by
  element) would take one allocation, need no recursion and make prefix
  tests (e.g., whether a path is inside another) a comparison of leading
  elements. It would cost a new built-in ID type, with support in capture
  and formatting. Nothing uses paths yet outside the tests, so this waits for
  the first consumer (e.g., async results or focus) to show which operations
  matter. Paths would still be IDs, since their consumers need equality,
  hashing and capture, including for keys of any type.
- **Which routing node is a keyed block's parent?** A keyed block's routing
  entry gets its parent when the block is initialized, so it goes stale when
  the entry moves to another scope. Moves only happen on refresh passes, so
  the parent could be updated then, or the table's routing node could be the
  parent, which would match the block's path (see "Path IDs").
- **Is tracking the current routing node in the context cheap enough for
  every pass?** Dirty tracking needs it during refresh too, so that state
  objects, async requests and layout assumptions can record their route.
