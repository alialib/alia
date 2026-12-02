# State Retention and Persistence

This document describes how long component-accessible data lives, and the
plans for state that outlives the substrate block that holds it (including
state that's stored outside the application). Terms are defined in
[glossary.md](glossary.md).

Status: Ephemeral and retained data are implemented, and so is state with an
instance lifetime. In C++, `use_state` keeps its state in the substrate (it
survives deactivation), tracks a revision number that serves as the signal's
value ID, and marks the tree as dirty when it changes. Transient and
persistent state (in memory or external) are proposals, and so is an API for
choosing the lifetime of state. (See the TODO in
`alia/kernel/signals/state.hpp`.)

## Ephemeral and retained data

Data that components can access is either:

- **ephemeral** - limited to a single pass - This is pass-local data, such as
  scratch memory, the current event and the effect log. An ephemeral context
  (one without substrate access) can only use ephemeral data.
- **retained** - kept across frames in the substrate, tied to a block

Other subsystems have their own frame-local storage (e.g., for layout and
display lists), but those aren't directly accessible to components.

Retained data comes in two kinds:

- **cached data** - data that can be recomputed (e.g., text layout or
  measurements) - Cached data is dropped when its block is deactivated, and it
  may be dropped at other times as well (e.g., under memory pressure). It
  never needs to be persisted.
- **state** - data that can't be recomputed (e.g., whether a panel is
  expanded)

## State lifetimes

Unlike cached data, state needs a policy for how long it lives. Each lifetime
is defined by the first transition in its block's lifecycle (see "Lifecycle"
in [substrate.md](substrate.md)) that the state doesn't survive:

| Lifetime          | Lost on                | Example                                         |
| ----------------- | ---------------------- | ----------------------------------------------- |
| transient         | deactivation           | a form that should start over when it's hidden  |
| instance lifetime | destruction            | the current `use_state`                         |
| persistent        | (survives destruction) | state that's restored when a block is recreated at the same path |

Instance lifetime is the default, so it rarely needs to be named. Transient
state is implemented with a substrate object whose cleanup function resets it
on deactivation (currently `ALIA_SUBSTRATE_CLEAR_CACHE`, planned to be renamed
to `ALIA_SUBSTRATE_DEACTIVATE`), just like cached data. Persistent state also
needs a persistence store (see below).

## Persistent state

Persistent state behaves the same as other state while its block exists,
and it lives in the same memory. The difference is in what happens when the
block is created and destroyed. A system-wide persistence store holds the
persistent data of blocks that have been destroyed, keyed by path ID (see
[ids_and_routing.md](ids_and_routing.md)). When a block is created, it looks
up its path in the store and, if an entry is found, uses it to initialize the
persistent data that the block contains. When the block is destroyed, it
records that data back to the store.

Some policies:

- Alia only persists state that has actually been modified (e.g., by the
  user). State that still has its initial value doesn't need to be stored.
- The persistence store must be bounded. It should support garbage collection
  of the least recently used entries, so that state for blocks that never come
  back doesn't accumulate forever.

### Relationship to collecting inactive blocks

Persistence matters most once inactive blocks are collected (see "Collecting
inactive blocks" in [substrate.md](substrate.md)). Until then, an inactive
block keeps all of its state, and the difference between instance lifetime and
persistent state only shows when a block is destroyed outright. Once inactive
blocks are collected under a memory budget, state with an instance lifetime in
hidden content only survives as long as the budget allows, while persistent
state survives collection because it's saved to the store.

In that sense, the persistence store is a compact form of the inactive blocks
that have been collected, and both could follow the same oldest-first policy.

### Where persistent state is stored

Persistent state is kept either in memory (in the persistence store) or
outside of Alia, through an application-supplied storage backend. Externally
stored state can outlive the application. This is a choice of storage rather
than a separate lifetime. See "External storage" below.

### Proposed C++ API

The lifetime of a piece of state is chosen where it's declared. The names here
are placeholders.

```cpp
// instance lifetime (the default)
auto show_details = use_state(ctx, false);

// transient
auto show_details = use_transient_state(ctx, false);

// persistent, in memory
auto show_details = use_persistent_state(ctx, false);
// or, with an explicit key:
auto show_details = use_persistent_state<T>(ctx, "show-details", false);

// persistent, external
auto show_details =
    use_external_state(ctx, storage_backend, "show-details", false);
// or, without an explicit key (less common, may require safeguards):
auto show_details = use_external_state(ctx, storage_backend, false);
```

## External storage

Alia is not in the serialization business. External state is handled through
storage backends that the application supplies.

In the C++ API, the application passes the storage backend explicitly. At the
call site, the full types of both the backend and the state value are known,
so the backend can be selected through ordinary overloading on the
combination of the two. It's the application's responsibility to provide an
overload for each combination that it uses. It's also up to the application to
carry its storage backend in its context and to write its own convenience
wrappers if it wants them.

External state that's loaded or saved asynchronously is a combination of this
interface with asynchronous signals. It still needs to be designed.

## Hot reloading

Hot reloading is a developer feature that tries to preserve as much UI state
as possible across code changes.

- The simplest version discards the substrate and rebuilds it, relying on
  persistent state to restore what matters. This works best with explicit key
  paths, since implicit traversal paths can change when the code changes.
- A more sophisticated version would diff the substrate structure before and
  after the reload, using structural information and metadata (type
  information, call sites, etc.) to carry over as much as possible.
- Looking much further ahead, the same kind of diffing could be used to reuse
  externally stored state from previous versions of an application whose paths
  were based on implicit traversal information.

## Open questions

- Should every destruction save persistent state? Saving makes sense when a
  block is collected to save memory or destroyed because its parent was. But
  when a keyed item is deleted because its data is gone, saving its state
  only leaves an entry in the store until it ages out. Key tables that require
  explicit deletion know the difference, but others don't, so there may need
  to be a way to say that a destruction is final.
- Which lifetime should the default `use_state` provide? Earlier versions of
  this document proposed persistent as the default. Instance lifetime is the
  cheapest one that behaves the way people expect, so the current leaning is
  to keep it as the default and make transient and persistent state opt-in.
- What does the C ABI for external storage look like? (Callbacks? Rich return
  values?)
- How does persistence interact with keyed blocks whose keys come from the
  application's data (e.g., list items)? Presumably, the key path makes these
  stable automatically.
