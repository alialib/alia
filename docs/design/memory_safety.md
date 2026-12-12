# Memory Safety

Status: partially implemented. The first checks exist, all in the substrate
(see "Identity validation" in [substrate.md](substrate.md)):

- identity validation, in development builds (`ALIA_DEVELOPMENT`)
- the hardened checks that keep a cleanup from running on memory that holds
  something else, in every build (`ALIA_HARDENED`)
- part of the branch-decision check: entering a block that the last refresh
  didn't leave active panics in development builds

The rest of the proposals here aren't implemented.

This covers what memory safety means for a library built on positional
retained data and pooled memory, which parts of it the design already
provides, where safety depends on the caller, and how to close those gaps
without changing the architecture. Terms are in [glossary.md](glossary.md).

## Goals

In order of how much they ask of the core:

1. The core doesn't corrupt memory when its contracts are met.
2. A violated contract is reported where it happens (in a checked build), not
   as corruption that shows up later.
3. Data that comes from outside the binary can't corrupt memory in any build.
4. A binding in a memory-safe language can offer an API that's safe by that
   language's standards, with a known and small set of checks that stay on in
   release builds.

## Contracts

These already hold (or are already planned) elsewhere. They're collected here
because safety rests on them.

- **A pass is a shared borrow of the UI's state, and its effects are the
  exclusive one.** Component code doesn't mutate observable state during a
  pass, and effects run after it (see
  [passes_and_effects.md](passes_and_effects.md)).
- **Effects run before the pass's pools are closed**
  (`invoke_controller` in `kernel/flow/dispatch.cpp`), so an effect can live in
  scratch memory and refer to it.
- **Only refresh passes should destroy anything** (see "Only refresh passes
  make lifecycle decisions" in [substrate.md](substrate.md), and its known
  deviations). So a pointer into the substrate that's taken during any other
  pass is good through that pass's effects.
- **Things that are held across frames are IDs, not pointers.** Instance IDs
  are never reused. A stale route ID fails a bounds check or an instance ID
  comparison (see "Stale route IDs are safe" in
  [ids_and_routing.md](ids_and_routing.md)). Field handles would carry
  generations (see [style_programs.md](style_programs.md)). Asynchronous
  results are delivered by path into a store (see [async.md](async.md)).
- **Pools are bounded, and exhaustion never returns to the allocator**
  (`alia_memory_exhausted_fn`), so running out of memory is a panic and not a
  null pointer or an overrun.
- **The core is single-threaded.** Other threads reach it through the event
  queue.

## Where safety depends on the caller

These are consequences of the architecture, not defects in it. They're what
the proposals below have to cover.

- **The substrate is positional.** Type and bounds safety come from component
  code using memory in the same order on every traversal. Misannotated
  control flow is type confusion, and an instance whose layout differs from
  its site's type writes out of bounds. Identity validation catches that in
  development builds (see "Identity validation" in
  [substrate.md](substrate.md)). Hardened builds only catch the part of it
  that would run a cleanup on memory that holds something else.
- **The placement stream is positional too**, and it has already failed this
  way (a text leaf that read a garbage fragment count, under "Layout" in
  [roadmap.md](roadmap.md)).
- **Block types are trusted constants.** A discovered type is trusted after
  discovery, and a precompiled one would be trusted from the start. A stale
  one corrupts memory (see "Precompiled types: staleness" in
  [substrate.md](substrate.md)). A stale baked style should only give wrong
  colors (but see "Open questions").
- **A destroyed block is released immediately.** `block_destroy` frees the
  block during the pass. An effect that was posted earlier in the same pass
  with a destination in that block (`alia_post_write` keeps a raw `dst`, as
  does `state_binding::post_write` in C++) then writes to freed memory. This
  needs a write to state and the destruction of its block in one pass, which
  refresh-only lifecycle decisions and the advice against posting effects
  during refresh make unlikely, but nothing prevents it.
- **A few pointers are held across passes**:
  - animation IDs, which are addresses (see "Known bugs" in
    [animation.md](animation.md))
  - the data behind a custom hit test, which would live in application memory
    until the next list (see "Custom hit testing within an element" in
    [display_lists.md](display_lists.md))
  - what layout measures between passes (e.g., prepared text blocks, under
    "Layout" in the roadmap)
  - anything that a renderer or platform keeps from a display list after the
    next one replaces it
- **Callbacks capture whatever the caller gives them.** A C++ action that
  captures a local by reference dangles when its effect runs, and so does any
  user data pointer that doesn't live as long as the thing it's registered
  with.
- **Assertions are compiled out of release builds** (`ALIA_ASSERT`). Where an
  assertion guards against wrong code, that's the intent. Where it guards
  against wrong data, it's a hole. The color program evaluator's stack depth
  checks are assertions, and a program's span isn't checked against its step
  region at all, so a malformed program overruns an 8-entry stack array in a
  release build.

## Proposals

### Scope

- **Safety comes from lifetimes that are regions, not from per-object
  ownership.** Nearly everything in the core lives in one of a few regions
  (see below), so a stale pointer can be caught with one check per region,
  and nothing needs reference counts or per-object handles.
- **The core stays in C++.** It's arena and offset code, which would be
  indices or `unsafe` blocks in any language. The invariants are what's worth
  protecting, and they're the same in any language. A safe language is tried
  at the binding level instead (see "Bindings").
- **Drivers are where memory bugs are most likely to enter**, since they're
  delegated and they consume plain data across a boundary. So the boundary
  gets a validator (see "Verifying data from outside the binary").

### A closed set of lifetimes

- **Every pointer that crosses the C ABI would have one of a fixed set of
  lifetimes**, replacing the free-form statements that
  [c_abi.md](c_abi.md) asks for now. A first cut:

  | Lifetime | Valid until | Examples |
  | -------- | ----------- | -------- |
  | call | the call returns | string and ID views, option structs |
  | scope | the matching pop or end | pushed palettes and overrides |
  | pass | the pass's effects have run | the context, scratch allocations, effects, pointers into the substrate |
  | refresh | the next refresh (or layout resolution) replaces it | layout nodes, placements, what layout measures |
  | display list | the next list replaces it | scopes, commands, elements, payloads, custom hit test data |
  | block | the block is destroyed | substrate objects (as their cleanup functions see them) |
  | system | the system is destroyed | registered styles, text engines, renderer and platform interfaces |
  | static | never | labels, registered names, block types, field types |

- **The rule for component code is that pointers don't outlive a pass and IDs
  do.** The refresh, display list and block lifetimes exist for the core, the
  drivers and objects with cleanup functions. Component code that wants to
  hold something longer holds an ID (or a path) and looks it up.
- **The exceptions are listed, not discovered.** Each pointer that component
  code is expected to hold across passes (currently the ones under "Where
  safety depends on the caller") either gets one of the longer lifetimes
  explicitly or is replaced by an ID.
- **The tags go in the machine-readable description of the ABI** (under
  "Tooling" in the roadmap), so that binding generators can map them to
  whatever the language has (borrows, scope guards, handles) and the checked
  mode's wrappers can know what to check.
- **A callback's user data has the lifetime of whatever it's registered
  with**, and the tag on the registration says which that is.

### Substrate pointers that are good through a pass's effects

- **A destroyed block's memory would be released after the pass's effects
  have run**, not at destruction. Cleanup functions still run at destruction.
  Then "a pointer into the substrate is good through the pass's effects"
  holds without conditions, and a late write lands in memory that's dead but
  still allocated. The cost is a list of blocks awaiting release (linked
  through their headers).
- The alternative is to forbid it: a checked build would track whether an
  effect's destination lies in a block that was destroyed after the effect
  was posted. That needs every effect to declare its destination, which
  custom effects can't be made to do.

### Pools that sanitizers can see

- **Pooled memory hides bugs from sanitizers.** A pass-local pool is one long
  allocation to ASan, so reading last pass's scratch memory looks valid.
  There's no sanitizer configuration in the build today.
- **Pass-local pools would be poisoned when their cursor is closed and
  unpoisoned when it's opened** (in `alia_memory_commit_bump`,
  `alia_memory_discard_bump`, the stack equivalents and the open functions),
  which catches any use of pass memory after its pass. Those are exported
  functions, so the inline allocation path isn't touched. A pool has to say
  that it's pass-local, since some pools are closed and then read (layout
  nodes) or opened in order to be read (placements).
  `ALIA_MEMORY_RELEASE_ON_IDLE` is close to that statement already.
- **Pools with longer lifetimes are poisoned when their contents are
  replaced** (layout nodes and placements at the next refresh, and a display
  list's buffers when the next list is finished). That's what catches a
  driver that kept a pointer into an old list.
- **Allocation could also unpoison only what it hands out**, so that reads
  past the cursor are caught. That puts sanitizer macros in the inline bump
  allocator in `alia/abi/base/arena.h`, so it's a second step.
- **Substrate blocks come from the general allocator**, so sanitizers already
  see them individually, as long as that allocator is the system heap.
  Releasing them after effects (above) delays the report of a late write
  until the pass ends.
- **Debug builds without a sanitizer would fill closed pass memory with a
  pattern**, so that stale reads at least misbehave consistently.

### One checked mode

- **The checks are one feature.** Each of these is built or planned on its
  own today, and each turns a contract violation into a report at its cause:
  - identity validation for substrate uses ([substrate.md](substrate.md))
  - the placement check ("Skipping and placement structure" in
    [layout.md](layout.md))
  - the branch-decision check ([substrate.md](substrate.md))
  - the memoization comparison
    ([passes_and_effects.md](passes_and_effects.md))
  - the check for memoization directly within a key scope
    ([substrate.md](substrate.md))
  - the substrate lock in pass-specific handlers (under "UI library" in the
    roadmap)
  - stale field handles ([style_programs.md](style_programs.md))
  - the driving thread (see "Threads")
- **They'd share one switch and one way of reporting**, with the site of the
  original use and the site of the mismatch (see "Sites" in
  [inspection.md](inspection.md)). The switch is separate from `NDEBUG`, so
  that an optimized build can be checked and application tests can run
  checked. Identity validation's switch is `ALIA_DEVELOPMENT` (on by default
  in debug builds, and turned on in optimized builds by the
  `ALIA_ENABLE_DEVELOPMENT` CMake option). It must be the same for all the
  code that's linked into one program, since the C++ API's inline functions
  depend on it, so the CMake build makes it a public compile definition of
  `alia_core`, always 0 or 1.
- **Checks are sorted by what they guard against.** A check against wrong
  code belongs to the checked mode. A check against wrong data stays on in
  every build (or the data is verified once, where it enters). A cheap check
  against wrong code that would otherwise corrupt memory stays on too, under
  `ALIA_HARDENED`, which is on by default and can be turned off when the core
  is built. The substrate's are the first. For each block, they check that
  its uses stay within its type's size, that an anchor's block has the type
  that the traversal expects, and that the fields with cleanup functions are
  where the type has them, with none skipped. Together, these keep a cleanup
  from running on memory that holds something else. They don't check fields
  without cleanup functions or sites (see "Identity validation" in
  [substrate.md](substrate.md)). Existing assertions need sorting on that
  basis. `alia_substrate_use_id` past a type's instance ID count is one that
  is only asserted (see "Kernel" in [roadmap.md](roadmap.md)).
- **A safe binding needs more of identity validation in release builds.**
  The size, alignment and field type of each substrate use have to match, or
  the binding hands out a reference of the wrong type, and the hardened
  checks only cover the fields with cleanup functions. The site comparison
  and the reporting don't have to be there. So the check should be designed
  as two parts, with the always-on part as small as it can be (see "Open
  questions").

### Verifying data from outside the binary

- **Color programs get a verifier, run when a program enters the system.**
  They have no jumps, so one linear pass can check that every op is known,
  that operands are in range, that neither stack exceeds its depth or
  underflows, that a continuation starts from one color, and that every span
  lies inside its step region. The evaluator then needs no checks of its own.
  Checking spans means that a step region's length travels with its base
  pointer, which it doesn't today. This matters as soon as a theme can be
  loaded from a file or built in a tool (see "Goals" in
  [styling.md](styling.md)).
- **Display lists get a validator at the driver boundary**: offsets and
  counts in range, scopes balanced, and items that refer to scopes and clips
  that exist. It runs in checked builds before a list is handed to a renderer
  or a platform, which also documents what a driver may assume. The DOM
  driver is fuzzed against its fake DOM with lists that pass it.
- **Persistent state is checked against the block that's loading it**, since
  the stored bytes come from another run (or another build) and are copied
  into a block whose layout is fixed. A stored value needs at least a size
  and a type signature (see [state.md](state.md)). Hot reloading has the same
  problem for every block at once.
- **Text, fonts, images and atlases are untrusted wherever an application
  loads them at run time.** The atlas RLE decoder already checks its bounds.
  UTF-8 decoding and the font tables need the same review.
- **Baked constants are trusted like code** (precompiled block types, baked
  styles), on
  the condition that staleness is detected, by tying them to a build ID and
  by checking them in the checked mode.

### Threads

- **A checked build would record the thread that drives each system and
  assert it at the system's entry points.** "Single-threaded" is otherwise
  only a statement in a document.
- **The event queue is the only entry point that other threads may call**,
  and it should be marked as such in the ABI description.
- Block type slots are statics that are shared between systems. With
  `ALIA_THREADSAFE`, the core reads and writes them atomically, so a race
  between systems on different threads only wastes an entry in the table of
  block types (see "Block types" in [substrate.md](substrate.md)).
  `ALIA_THREADSAFE` isn't defined by any build yet.

### Bindings

- **Nothing unwinds through the core.** A panic or an exception that crosses
  C frames is undefined behavior, and a pass that's abandoned partway leaves
  scopes open. A binding catches at its boundary. What it does next is an
  open question.
- **A binding for a language with lifetimes is the test of the lifetime
  set.** The questions for a Rust binding are whether component code needs
  any `unsafe`, which ABI functions resist being tagged, and what has to stay
  checked in release builds. It's a probe of the ABI, not a product.
- **Garbage-collected languages keep a handle in the substrate** (under
  "Bindings" in the roadmap), released by the object's cleanup function. That
  relies on every object getting `ALIA_SUBSTRATE_DESTROY`, including at system
  destruction and when an inactive block is collected.

### Testing

- **The kernel is fuzzed with generated component programs** (random trees of
  conditionals, loops, keyed blocks and state writes, driven by random
  events), under the checked mode and a sanitizer. The substrate's
  invariants are simple to state and hard to exercise by hand.

## Open questions

- **Is the always-on part of identity validation that a safe binding needs
  affordable?** The hardened checks need no extra memory, since every
  build's block types already keep their cleanup fields. Checking every
  field would need each field's type and size in each block type (not in
  each block) and a comparison on each use. A binding might avoid it by
  proving the type statically (e.g., a macro that ties each site to one
  type), but it can't prove that control flow is annotated correctly, which
  is what makes two sites share a position.
- **Is the checked mode a build configuration or a switch on each system?** A
  configuration costs nothing when it's off. With block types (see
  [substrate.md](substrate.md)), it wouldn't change block layouts, since the
  checks compare fields with the types rather than with signatures stored in
  blocks. A switch lets an inspector turn checks on in a running
  application.
- **Does the refresh lifetime belong in the set?** It only exists because
  layout emission is part of refresh, and separating them (see
  [layout.md](layout.md)) changes what's replaced when.
- **Can custom hit test data be checked at all?** It's application memory
  with a display list lifetime. Alternatives are to copy small data into the
  list or to require that it live in the substrate, where its block's
  destruction is at least logged.
- **Can a stale baked style do worse than wrong colors?** It depends on
  whether anything in a sheet is used as an index (slot indices, rule masks,
  offsets into a resolved arena) without a bounds check (see "Prebaked
  styles" in [styling.md](styling.md)).
- **What does a binding do when component code fails partway through a
  pass?** Passes are never aborted, so the options are to finish the pass
  with the failed component's scopes closed for it, or to treat it as fatal.
- **Should inactive blocks be poisoned?** Nothing should read one until it's
  reactivated, but its header is read to find that out, and tools that show
  retained state would have to unpoison it.
