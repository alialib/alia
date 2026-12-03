# The Substrate

This document describes the substrate, which holds the retained data (state
and cached data) of component instances, with a focus on how long that data is
retained.
The API is in `alia/abi/kernel/substrate.h`, whose header comment explains the
underlying model (tracing evaluations through the control flow graph of the
component code). Terms are defined in [glossary.md](glossary.md).

Status: The core of the substrate is implemented: blocks, anchors, discovery
with memoized block specs, objects with cleanup functions, deactivation, the
deactivation log, and key tables with sweeping and explicit deletion. The
items under "Planned work" are not.

## Current model

Component code annotates its control flow, and the substrate traces each
traversal through it, building blocks for regions of code that run (or don't
run) as a unit. Each block's memory layout and instance ID count are measured
on its first traversal (discovery) and memoized in a static spec at the usage
site, so later instances of the same block are allocated at exactly the right
size. A refresh pass that discovers a block is marked as incomplete, which
causes another refresh pass to be issued.

Within a block, components "use" memory, instance IDs, objects (memory plus a
cleanup function), anchors and key tables, in the same order on every
traversal.

## Lifecycle

A block is in one of three states: active, inactive or destroyed. The
transitions between them define how long the data that components keep
lives (see [state.md](state.md)):

- **deactivation** (active to inactive) - The block is kept, but its cached
  data is dropped and its transient state is reset, in it and in the blocks
  nested within it. Objects are
  called with `ALIA_SUBSTRATE_CLEAR_CACHE`. Deactivations are recorded in the
  deactivation log. A conditional block is deactivated when its condition is
  false (by `alia_substrate_deactivate_anchor`), and the blocks in a key table
  are deactivated when the table's own block is.
- **reactivation** (inactive to active) - This happens implicitly when the
  block is next traversed. Its deactivation log entry is retracted.
- **destruction** - The block and everything in it are released. Objects are
  called with `ALIA_SUBSTRATE_DESTROY`. This happens when the block's parent
  is destroyed, when its anchor is reset, or when its key table entry is
  swept. (Once inactive blocks are collected, it will also happen when an
  inactive block is collected.)

`ALIA_SUBSTRATE_CLEAR_CACHE` is named after one use of deactivation, but it
also resets transient state, so it should be renamed to
`ALIA_SUBSTRATE_DEACTIVATE` to match the transition that it implements.
(Cached data could also be dropped without deactivating its block, e.g., under
memory pressure, but that's a side note rather than part of the lifecycle.)

### Only refresh passes make lifecycle decisions

Lifecycle transitions should only happen during refresh passes. Visiting,
deactivating, sweeping and destroying are all decisions about what the UI
currently consists of, and refresh is the pass that re-specifies the UI. Other
passes follow the structure that the last refresh left behind.

This keeps skipping safe:

- Passes other than refresh can skip whatever they like (e.g., when routing
  events or culling output) without anything looking stale.
- Within a refresh pass, the only thing that skips content is memoization.
  That's safe almost everywhere, since conditional blocks are deactivated
  explicitly (so skipping their parent changes nothing), and key tables that
  are entirely inside a skipped component don't record a visit either. The
  one exception is described under "Memoization and key scopes" below.

Currently, `if_block` in the C++ API deactivates its anchor on every pass in
which its condition is false, not just on refresh passes. That's harmless as
long as conditions can't change between a refresh and the passes that follow
it, but it doesn't follow the rule.

## Keyed blocks

Keyed blocks live in key tables. A key table is a substrate object (retrieved
with `alia_substrate_use_key_table`), and each table holds a hash map from
captured keys to entries. An entry holds the anchor that its keyed block
attaches to, a captured copy of its key, a "last seen" stamp and some flags.
Each table is also registered in a system-wide registry.

A pass visits a table's keyed blocks within a key scope
(`alia_substrate_begin_key_scope` and `alia_substrate_end_key_scope`), and
each keyed block is bracketed by `alia_substrate_begin_keyed_block` and
`alia_substrate_end_keyed_block`. Resolving a key works as follows:

- The table keeps a **prediction list**, which links its entries in the order
  in which they were last visited. If the next predicted entry matches the
  key, it's used without a hash lookup, so a list whose order hasn't changed
  only costs a key comparison per item.
- Otherwise, the key is looked up in the hash map, and a new entry is created
  if it's not there. The entry is then moved to its new position in the
  prediction list.
- Only refresh passes update the prediction list. Other passes follow it.
- The entry is stamped with the current refresh counter.

Beginning a scope stamps the table with the same counter. Sweeping a table
(`alia_substrate_sweep_table_keys`, or `alia_substrate_sweep_system_keys` for
all registered tables) destroys every entry whose stamp doesn't match the
table's, unless the table was created with `REQUIRES_EXPLICIT_DELETE`. In
that case, an entry is only destroyed once it's unseen and has been marked
with `alia_substrate_delete_key`. Unseen entries that haven't been marked are
left as they are. In particular, they aren't deactivated.

The C++ helper `key_scope` sweeps the table at the end of the scope, on every
pass. That's currently safe on passes other than refresh, because the stamps
come from the refresh counter, which doesn't advance between refreshes.

Nothing in the widget library uses keyed blocks yet. They're exercised by the
kernel tests and the DOM driver tests.

### Memoization and key scopes

A key table infers that a block is gone from the fact that it wasn't visited.
(Conditional blocks are told explicitly instead.) So if a refresh pass skips a
keyed block that's still part of the UI, the table will treat it as gone. With
the rule that only refresh passes make lifecycle decisions, the only thing
that can cause that is memoization, and only when a memoized component sits
between a key scope and its keyed blocks. Memoizing a component that contains
the whole table, or memoizing within a keyed block, is fine.

The rule is simply that memoization isn't allowed directly within a key scope
(i.e., within the scope but outside any of its keyed blocks). Development
builds could check this by tracking whether the innermost open scope is a key
scope or a keyed block.

If a real need for memoizing at that level comes up, it could be supported
later with something like a scoped "lifetime guard" that marks everything that
a skipped region previously visited as seen.

## Retention use cases

The following use cases describe how different control flow structures want
their inactive paths to be treated. Each also wants all of its paths to be
deactivated or destroyed along with its parent block.

- **if/else chain** - There's an initially unknown number of paths, and at most
  one is active. Inactive paths keep their state but lose their cached
  data. (This is what anchor deactivation provides.)
- **collapsible** - This behaves the same as a single `if` block.
- **binary transition** - There are two potential paths. One is properly
  active, and the other might also be active temporarily for a transition
  effect. Outside of transitions, the inactive path keeps its state but not
  its cached data.
- **n-ary transition** - There's an arbitrary number of paths. One is properly
  active, and a second (or, depending on the effect, more than one) might be
  active for a transition. Inactive paths keep their state but not their
  cached data.
- **simple switch** - This behaves the same as an if/else chain.
- **general switch** - This behaves the same as a keyed list whose items aren't
  discarded.
- **non-virtual list** - There's an arbitrary number of paths, and an
  arbitrary number are active. Inactive paths can be discarded. (This is what
  a normal key table sweep provides.)
- **virtual list** - There's an arbitrary number of paths, and an arbitrary
  number are active. Inactive paths (e.g., items that are scrolled offscreen)
  lose their cached data but are otherwise retained, until they're collected
  under the memory budget for inactive blocks. (This calls for the third
  policy under "Key table policies" below. See also
  [virtualization.md](virtualization.md).)

A remaining question is how much retained-but-inactive state should be allowed
to accumulate. See "Collecting inactive blocks" below.

## Memory

All substrate memory comes from the memory system (see the memory policy in
[principles.md](principles.md)). Blocks are sized exactly using their memoized
specs, and discovery uses a separate pool whose contents are discarded after
discovery completes.

Objects with cleanup functions are expected to be rare, so the cost of
tracking them should only be paid by blocks that have them. Cleanup functions
should run in the reverse of the order in which their objects were
initialized.

## Planned work

- **Refresh-only lifecycle decisions** - Make sure that only refresh passes
  stamp key table entries, sweep tables and deactivate anchors (see "Only
  refresh passes make lifecycle decisions" above). Stamps should come from a
  counter that advances on every refresh pass rather than once per refresh.
  Currently, the passes of one refresh share a counter value, so an entry
  that's seen in an incomplete pass but not in the pass that follows it
  survives the sweep.
- **Deactivating unseen key table entries** - Entries that aren't seen in a
  refresh pass but aren't destroyed should be deactivated (and logged), so
  that tables that retain unseen items behave like the virtual list use case.
- **Checking memoization within key scopes** - Development builds should
  report memoization directly within a key scope (see "Memoization and key
  scopes" above).
- **Sweeping at the end of the scope** - If sweeping always happens at the end
  of a key scope in a refresh pass, the system-wide table registry and
  `alia_substrate_sweep_system_keys` are only needed for offline cleanup, and
  they might be removed.
- **Renaming `CLEAR_CACHE`** - Rename `ALIA_SUBSTRATE_CLEAR_CACHE` to
  `ALIA_SUBSTRATE_DEACTIVATE` (see "Lifecycle" above).
- **Shadow discovery** - Discovery is wasteful for content nested inside a
  discovering block. A key table inside such a block is created for real (with
  its hash map, entries and captured keys allocated from the system
  allocator), and any keyed block whose spec is already known is allocated for
  real along with its instance ID range. All of that is destroyed when the
  discovering block ends. Instead, everything nested within a discovering
  block should be traversed in a shadow mode that uses scratch memory and
  allocates no instance IDs, whether or not its own spec is already known.
  (With build-time block specs, discovery would mostly be limited to
  development builds, but this would still matter there.)
- **Suspected leak in discovery** - An anchor that's used within a discovering
  block doesn't get a cleanup record (those are only added in INIT mode), but
  its child block is still allocated for real if its spec is already known
  (e.g., a reusable component that appears within a newly discovered call
  site). It looks like that block and its instance ID range are never
  released. This should be confirmed with a test. Shadow discovery would fix
  it.
- **Collecting inactive blocks** - Inactive blocks could be collected through
  the deactivation log. Since reactivation retracts entries, the live entries
  are exactly the inactive blocks, ordered by when they went inactive (i.e.,
  an LRU ranking), so a collector could simply be another reader of the log.
  The log's cap would then become a memory budget for inactive blocks: when
  the log is full, the oldest blocks are collected rather than their entries
  being evicted. Persistent state would be saved when its block is collected
  (see [state.md](state.md)). This would need:
  - a reference from each entry to whatever owns the block (its anchor or key
    entry), so that the collector can release it
  - a way to mark entries for blocks that were destroyed outright, since
    display list readers still need those entries but their owner references
    would be dangling
  - trimming that follows the collector's cursor as well as the display list
    cursors
  - for age-based policies (e.g., "inactive for N refreshes"), a timestamp in
    each entry (which would fit in the entry's existing padding)
- **Sole ownership of instance IDs** - Make the substrate the only source of
  instance IDs, with explicit allocation and release (logged in the
  deactivation log) for IDs that are needed outside of any traversal. See "The
  substrate owns instance ID lifetimes" in
  [ids_and_routing.md](ids_and_routing.md).
- **Merging deactivation log entries** - When a block is deactivated, the
  instance ID range that it records may be contiguous with the range of the
  previous entry (e.g., for sibling blocks that were created together and are
  deactivated together). Merging such entries would make the log smaller and
  let readers process fewer, larger ranges. However, it complicates two other
  things. Retraction works per block, so reactivating one block whose range
  was merged would require splitting the entry (or leaving it unretracted,
  which would break the guarantee that non-empty entries refer to genuinely
  inactive blocks). And collecting inactive blocks through the log would need
  a reference from each entry to the block's owner, which a merged entry
  can't hold for more than one block.
- **Offline cleanup** - Clearing and deleting blocks outside of a traversal
  (e.g., during idle time or in bulk) rather than only when they're
  encountered.
- **External retention** - Letting something outside the traversal keep an
  inactive block alive (e.g., an animation that's still playing out on
  content that has been removed).
- **Inline blocks** - Storing small conditional blocks (e.g., the body of an
  `if` with a fixed layout) inline in their parent block instead of attaching
  them through an anchor.
- **Build-time block specs** - See "Build-time block specs" below.
- **Key tables** - Possible improvements include inline storage of keys and
  blocks, a specialized key table structure, better handling of discovery
  mode for keyed blocks, and an API that doesn't expose the substrate system
  type.
- **Identity validation** - Development builds should check that each usage
  matches the one made on previous traversals. See "Identity validation"
  below.

## Identity validation

Status: proposal.

If control flow isn't annotated correctly, nothing fails loudly. Instead,
state silently ends up associated with the wrong component. Alia should catch
this in development builds by tagging each substrate usage with a small
signature (size, alignment, and a type or call site hash) and checking it
whenever the usage is revisited. A mismatch should produce a clear error that
names both the original and the current requester.

These checks are meant to be on by default in debug and development builds
and to be a regular part of application testing environments.

The call site hash should use the same notion of a site as the inspector and
build-time block specs (see "Sites" in [inspection.md](inspection.md)).

## Build-time block specs

Status: proposal. This replaces an earlier idea of a "warmup pass" that would
run discovery for a UI the first time it's encountered.

Block specs are memoized per usage site, and every instance at a site must
have the same layout, so a spec is a property of the code rather than of any
particular run. This means that a release build could have its specs compiled
in as constants, eliminating discovery (and the extra refresh passes that it
causes) for every site that has one.

Computing specs directly at compile time would require substrate usage to be
expressed in a form that the compiler can evaluate as constants, which
doesn't fit imperative component code (and wouldn't work for other language
bindings). Instead, specs would be recorded and fed back into the build, much
like profile-guided optimization:

1. Build with instrumentation, run the application (or its tests), and record
   the spec for each site that was discovered.
2. Rebuild with the recorded specs injected as constants at their sites. At
   each site, the compiler either finds a constant, in which case there's no
   discovery and no memoized static, or it doesn't, in which case the site
   either falls back to runtime discovery or (in a strict release mode) fails
   to compile.

The ideal result is that the memoized static spec at each site is simply
replaced by a constant. There's no runtime table, and missing constants are
detected by the compiler.

As a side benefit, block sizes become compile-time constants, which makes
inline blocks much easier and could allow other layout optimizations within
the substrate.

Discovery itself remains necessary in development builds and for sites
without constants (e.g., sites that the recording run didn't reach). For
language bindings that can't take generated constants, a weaker alternative
is a persistent spec cache, which saves discovered specs (keyed by build ID)
when the application exits and loads them at startup.

### Open questions

- **Naming sites** - Generated constants have to be matched to their sites,
  so sites need names that are stable across builds. In the C ABI, a macro at
  the site could hash the file, line and column and look up a constant in a
  generated constexpr table. The C++ API is harder. Specs are currently keyed
  by the type of the content lambda (inside library templates like
  `keyed_block<Content>`), and lambda types can't be named from generated
  code. `std::source_location` can't be used as a template argument either.
  So either the C++ entry points take a site macro (or a non-type template
  parameter supplied by one), or the key has to be something that the
  generator can name. This is probably the deciding API question.
- **Staleness** - A missing constant is harmless, but a wrong one corrupts
  memory. A site's spec depends on code outside of the site (every widget and
  helper that's called within the block), so hashing the site's own source
  isn't enough to detect staleness. The constants could be tied to a build ID
  as a whole, so that any change requires recording them again (as with
  profile-guided builds). Development builds should also check each constant
  against the actual usage, using the same signatures as identity validation.
- **Targets and configurations** - Specs depend on the target (pointer size,
  alignment) and the build configuration (e.g., whether identity validation
  adds fields), so constants are per target and per configuration.
- **Coverage** - Sites that the recording run didn't reach get no constant. A
  strict mode would turn gaps in coverage into build errors, which might be a
  feature or a nuisance.

## Open questions

### Key table policies

A key table's policy amounts to choosing what happens to entries that a
refresh pass doesn't see. There are at least three candidates:

- **destroy unseen entries** - This is what a normal table does now, and it
  suits non-virtual lists.
- **deactivate unseen entries and keep them until they're explicitly
  deleted** - This is what `REQUIRES_EXPLICIT_DELETE` is meant to provide
  (once unseen entries are deactivated), and it suits virtual lists whose
  application can say when an item is really gone.
- **deactivate unseen entries and collect them eventually** - Unseen entries
  are treated like any other inactive block and collected under the memory
  budget for inactive blocks (see "Collecting inactive blocks" above), with
  no explicit deletion required.

Virtual lists settle part of this. Keeping every item that has been scrolled
past until it's explicitly deleted doesn't scale (a million-item list would
leave a million inactive blocks behind), and requiring applications to report
every deletion is easy to get wrong. So virtual lists want the third policy,
with explicit deletion at most a hint that an entry can be collected right
away. (See "Retention" in [virtualization.md](virtualization.md).)

It's still open whether the second policy is worth keeping for any other use
case, and what the flags should be called. (`REQUIRES_EXPLICIT_DELETE`
describes the mechanism rather than the retention behavior.)
