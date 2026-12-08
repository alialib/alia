# The Substrate

Status: partially implemented. Blocks, anchors, discovery with memoized block
specs, objects with cleanup functions, deactivation, the deactivation log, and
key tables with sweeping and explicit deletion exist. Identity validation,
build-time block specs and the items under "Planned work" don't.

The substrate holds the retained data (state and cached data) of component
instances, and this document focuses on how long that data lives. The API is
in `alia/abi/kernel/substrate.h`, whose header comment explains the model
(tracing evaluations through the control flow graph of component code).
Terms are in [glossary.md](glossary.md).

## Decisions

### Model

- **Component code annotates its control flow, and the substrate traces each
  traversal**, building blocks for regions of code that run (or don't) as a
  unit. Within a block, components use memory, instance IDs, objects (memory
  plus a cleanup function), anchors and key tables in the same order on every
  traversal.
- **Each block's layout and instance ID count are measured on its first
  traversal (discovery)** and memoized in a static spec at the usage site, so
  later instances are allocated at exactly the right size. A refresh pass that
  discovers a block is marked incomplete, so another refresh follows.
  Discovery uses a separate pool that's discarded afterward.
- **All substrate memory comes from the memory system** (see
  [principles.md](principles.md)).
- **Objects with cleanup functions are expected to be rare**, so only blocks
  that have them pay for tracking them. Cleanups run in reverse order of
  initialization.

### Lifecycle

- **A block is active, inactive or destroyed.** These transitions define the
  lifetimes of state (see [state.md](state.md)).
  - **Deactivation** (active to inactive) keeps the block but drops its cached
    data and resets its transient state, including in nested blocks. Objects
    get `ALIA_SUBSTRATE_DEACTIVATE`, and the deactivation is logged. A
    conditional block is deactivated explicitly
    (`alia_substrate_deactivate_anchor`), and a key table's blocks are
    deactivated with the table's own block.
  - **Reactivation** is implicit on the next traversal, and it retracts the
    log entry.
  - **Destruction** releases the block and everything in it. Objects get
    `ALIA_SUBSTRATE_DESTROY`. It happens when the parent is destroyed, the
    anchor is reset or the key table entry is swept (and, later, when an
    inactive block is collected).
- **Cleanup has three levels, each including the ones before it.**
  `ALIA_SUBSTRATE_CLEAR_CACHE` drops regenerable data,
  `ALIA_SUBSTRATE_DEACTIVATE` also resets transient state and
  `ALIA_SUBSTRATE_DESTROY` releases everything. Most objects treat the first
  two alike.
- **Clearing caches is outside the lifecycle.** `alia_substrate_clear_caches`
  runs `CLEAR_CACHE` over every active block without changing which blocks are
  active or touching the log, so it isn't a lifecycle decision and can happen
  between passes. Its first use is releasing external resources before they're
  destroyed (text blocks, before the shell destroys its text engine and then
  the UI system). Memory pressure is another use.
  - *Rejected:* deactivating the root block for this. It logged the whole tree
    and reset transient state just to get a side effect.

### Only refresh passes make lifecycle decisions

- **Visiting, deactivating, sweeping and destroying should only happen during
  refresh passes.** They're decisions about what the UI consists of, and refresh
  is the pass that re-specifies the UI. Other passes follow what the last
  refresh left behind, so they can skip anything (e.g., when routing or culling)
  without anything looking stale.
- **Within a refresh, only memoization skips content.** That's safe because
  conditional blocks are deactivated explicitly, and key tables entirely
  inside a skipped component don't record a visit either. The one exception
  is below.

### Keyed blocks

- **A key table is a substrate object** (`alia_substrate_use_key_table`)
  holding a hash map from captured keys to entries. An entry holds the anchor
  for its keyed block, a captured copy of its key, a "last seen" stamp and
  some flags. Every table is also registered in a system-wide registry.
- **Keyed blocks are visited within a key scope**
  (`alia_substrate_begin_key_scope`/`end_key_scope`), and each is bracketed
  by `alia_substrate_begin_keyed_block`/`end_keyed_block`.
- **Key resolution tries a prediction list first.** The table links its
  entries in last-visited order. If the next predicted entry matches, no hash
  lookup is needed, so an unchanged list costs one key comparison per item.
  Otherwise, the key is looked up (or created) and moved in the list. Only
  refresh passes update the list.
- **Sweeping destroys entries whose stamp doesn't match the table's.** Visiting
  an entry stamps it with the current refresh counter, and beginning a key
  scope stamps the table with the same counter. With
  `REQUIRES_EXPLICIT_DELETE`, only unseen entries marked with
  `alia_substrate_delete_key` are destroyed, and unmarked unseen entries are
  left alone (not even deactivated).

### Memoization and key scopes

- **Memoization isn't allowed directly within a key scope** (inside the scope
  but outside its keyed blocks). A key table infers that a block is gone from
  not visiting it, so a memoized component between the scope and its blocks
  would make the table drop live blocks. Memoizing around the whole table or
  within a keyed block is fine. Development builds can check this by tracking
  whether the innermost open scope is a key scope.
- If memoizing at that level is ever needed, a scoped "lifetime guard" could
  mark everything that a skipped region previously visited as seen.

## Contracts

- Every instance at a usage site has the same layout. That's what makes
  memoized and build-time specs valid.
- A usage site is whatever owns the spec that's passed to
  `alia_substrate_begin_block`. In C and C++, that's normally a place in the
  source. But a spec can also be kept with data (e.g., one for each node of an
  interpreted UI description), so content that's dispatched dynamically
  through one place in the source needs a spec for each thing it dispatches
  to.
- A refresh pass that discovers a block is incomplete.
- The refresh counter advances once per refresh (not per refresh pass), so it
  doesn't change on the passes between refreshes. That's why sweeping on
  non-refresh passes is currently harmless.

## Known deviations from the rules

- `if_block` (in `alia/impl/kernel/substrate.hpp`) deactivates its anchor on
  every pass where its condition is false, not only on refresh. That's
  harmless as long as conditions can't change between a refresh and the
  passes that follow it.
- `key_scope` (same header) sweeps on every pass, and stamps are recorded on
  every pass.
- The passes of one refresh share a refresh counter value, so an entry that's
  seen in an incomplete pass but not in the pass after it survives the sweep.
  Stamps should come from a counter that advances on every refresh pass.

## Known bugs

- **Suspected leak in discovery.** An anchor used within a discovering block
  gets no cleanup record (those are only added in INIT mode), but its child
  block is allocated for real if its spec is known (e.g., a reusable
  component within a newly discovered call site). That block and its
  instance ID range appear never to be released. This needs a test. Shadow
  discovery would fix it.

## Rejected

- **A warmup pass** that runs discovery the first time a UI is seen was
  replaced by build-time block specs.
- **Computing specs at compile time directly** would need substrate usage in a
  constant-evaluable form, which doesn't fit imperative component code or
  other language bindings.
- **Hashing a site's own source to detect stale specs** isn't enough, since a
  spec depends on every widget and helper called within the block.

## Proposals

### Identity validation

- **Development builds should tag each usage with a small signature** (size,
  alignment and a type or call site hash) and check it on every revisit.
  Misannotated control flow otherwise silently attaches state to the wrong
  component. A mismatch should name both the original and the current
  requester. The checks should be on by default in debug and development
  builds and in application tests. Sites use the same notion as the inspector
  (see "Sites" in [inspection.md](inspection.md)), shared with build-time
  block specs.
- **A binding for a memory-safe language needs the size, alignment and type
  checked in release builds too**, so the signature should separate that part
  from the site (see "One checked mode" in
  [memory_safety.md](memory_safety.md)).

### Checking branch decisions outside refresh

- **Development builds should compare each condition on a non-refresh pass
  with what the last refresh decided.** "Only refresh passes make lifecycle
  decisions" currently holds by convention: `ALIA_IF` evaluates its condition
  on every pass, and `if_block` acts on it. The anchor already records the
  refresh's decision (whether its block is active), so a mismatch can be
  reported where it happens. It means that state changed without a refresh in
  between (e.g., an unreported change under `TRACKED`, or a write made in
  place during a pass). Today, that fails far from its cause, when placements
  are consumed.
- **The recorded decision can't simply be followed instead.** If the refresh
  took a branch and the condition is now false, the body may depend on what
  the condition guards. Skipping the body safely needs its placements to be
  skippable (see "Skipping and placement structure" in
  [layout.md](layout.md)).
- **This depends on refresh-only lifecycle decisions** (see "Planned work").
  While `if_block` deactivates on every pass, the anchor reflects the latest
  pass rather than the last refresh.
- Loops that aren't keyed could record their iteration count the same way.

### Build-time block specs

- **A spec is a property of the code, not of a run**, since every instance at
  a site has the same layout. So release builds can compile specs in as
  constants and skip discovery (and its extra refreshes) at every site that
  has one.
- **Specs are recorded and fed back into the build, as with PGO.** Build with
  instrumentation, run the application or its tests, then rebuild with the specs
  injected at their sites. A site without a constant falls back to runtime
  discovery (or fails to compile in a strict mode). Ideally, the memoized
  static is simply replaced by a constant, with no runtime table, and missing
  constants are detected by the compiler.
- **Constant block sizes make inline blocks much easier** and could allow
  other layout optimizations.
- **Discovery remains** for development builds and uncovered sites. Bindings
  that can't take generated constants could use a weaker alternative: a
  persistent spec cache, keyed by build ID, saved at exit and loaded at
  startup.

## Planned work

- **Refresh-only lifecycle decisions.** Only refresh passes should stamp key
  table entries, sweep tables and deactivate anchors, with stamps from a
  counter that advances on every refresh pass (fixing the deviations above).
- **Deactivating unseen key table entries** (and logging them), so that
  retaining tables behave like the virtual list use case.
- **Checking memoization within key scopes** in development builds.
- **Sweeping at the end of each key scope on refresh.** If sweeping always
  happens there, the system-wide table registry and
  `alia_substrate_sweep_system_keys` are only needed for offline cleanup, and
  they might be removed.
- **Shadow discovery.** Content nested in a discovering block is currently
  created for real (key tables with their hash maps, entries and captured keys
  from the system allocator, and known-spec keyed blocks with instance IDs),
  then destroyed when the discovering block ends. It should instead be
  traversed in a shadow mode using scratch memory and no instance IDs,
  whether or not its own spec is already known. This
  still matters in development builds even with build-time specs.
- **Collecting inactive blocks through the deactivation log.** Live entries
  are exactly the inactive blocks, in LRU order, so a collector is just
  another reader, and the log's cap becomes a memory budget for inactive
  blocks (collecting the oldest instead of evicting entries). Persistent
  state is saved on collection. This needs a reference from each entry to the
  block's owner (anchor or key entry), a mark for entries of blocks that were
  destroyed outright (which display list readers still need, but whose owner
  references would dangle), trimming that
  follows the collector's cursor too, and (for age-based policies) a
  timestamp in each entry's padding.
- **Sole ownership of instance IDs**, with explicit allocation and release
  (logged in the deactivation log) for IDs needed outside any traversal (see
  "The substrate owns instance ID lifetimes" in
  [ids_and_routing.md](ids_and_routing.md)).
- **Merging contiguous deactivation log entries** (e.g., siblings created and
  deactivated together) would shrink the log and let readers process fewer,
  larger ranges. It complicates per-block retraction, which would need to
  split entries. (Leaving a merged entry unretracted would break the
  guarantee that non-empty entries refer to genuinely inactive blocks.) It
  also complicates collection, which needs one owner reference per entry.
- **Offline cleanup** (clearing and deleting blocks outside traversals, e.g.,
  when idle or in bulk).
- **External retention** (keeping an inactive block alive from outside, e.g.,
  for an exit animation). Exit animations may not need it, since the
  component often can't run once its data is gone (see "Open questions" in
  [animation.md](animation.md)).
- **Inline blocks** (small fixed-layout conditional blocks stored in their
  parent instead of through an anchor).
- **Key table improvements**: inline keys and blocks, a specialized structure,
  better discovery for keyed blocks, and an API that doesn't expose the
  substrate system type.

## Retention use cases

Each of these also wants all its paths deactivated or destroyed with its
parent.

| Structure | Paths | Inactive paths |
| --------- | ----- | -------------- |
| if/else chain, simple switch | unknown number, at most one active | keep state, lose cached data (anchor deactivation) |
| collapsible | like a single `if` block | keep state, lose cached data |
| binary transition | two, one properly active, the other briefly active during a transition | keep state, lose cached data |
| n-ary transition | any number, one properly active, one or more others briefly active during a transition | keep state, lose cached data |
| general switch | like a keyed list whose items aren't discarded | |
| non-virtual list | any number active | can be discarded (normal sweep) |
| virtual list | any number active | lose cached data (e.g., when scrolled offscreen), retained until collected under the inactive-block budget (the third policy under "Open questions"; see [virtualization.md](virtualization.md)) |

Nothing in the widget library uses keyed blocks yet. The kernel tests and the
DOM driver tests exercise them.

## Open questions

- **Key table policies.** A policy is what happens to entries a refresh doesn't
  see. There are at least three candidates: destroy them (normal tables,
  non-virtual lists), deactivate and keep them until explicitly deleted (what
  `REQUIRES_EXPLICIT_DELETE` is meant to become, for virtual lists whose
  application can say when an item is really gone), or deactivate and collect
  them under the inactive-block budget. Virtual lists need the third, since
  keeping a million scrolled-past items doesn't scale and reporting every
  deletion is error-prone, so explicit deletion becomes at most a hint that an
  entry can be collected right away. Is the second policy worth keeping for
  anything else? What should the flags be called (`REQUIRES_EXPLICIT_DELETE`
  names the mechanism, not the behavior)?
- **How much retained-but-inactive state should be allowed to accumulate?**
  (See "Collecting inactive blocks" under "Planned work".)
- **Build-time specs: naming sites.** Constants must be matched to sites by
  names that are stable across builds. In C, a site macro could hash file,
  line and column into a generated constexpr table. In C++, specs are keyed by
  the content lambda's type, which generated code can't name, and
  `std::source_location` can't be a template argument. So either C++ entry
  points take a site macro (or an NTTP from one), or the key must be nameable.
  This is probably the deciding API question.
- **Build-time specs: staleness.** A missing constant is harmless, but a wrong
  one corrupts memory. Constants could be tied to a whole build ID (as with
  PGO). Development builds should check them with the identity validation
  signatures.
- **Thread safety of memoized specs.** Specs are mutable statics that are
  written at the end of discovery, so UI systems running on different threads
  would race on them. (There's a TODO in `alia/impl/kernel/substrate.hpp`.)
  Build-time specs remove the write.
- **Build-time specs: targets and coverage.** Constants are per target and
  configuration (pointer size, alignment, validation fields). A strict mode
  turns coverage gaps into build errors, which might be a feature or a
  nuisance.
