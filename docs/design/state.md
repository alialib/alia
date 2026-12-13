# State Retention and Persistence

Status: partially implemented. Ephemeral and retained data and state with an
instance lifetime exist. In C++, `use_state` keeps its state in the substrate
(surviving deactivation), and its revision number is the signal's value ID.
It marks the tree dirty when it changes. The substrate's `TRANSIENT` role
exists. Transient state in C++, persistent state (in memory or external) and
an API for choosing a lifetime are proposals (see the TODO in
`alia/kernel/signals/state.hpp`).

This covers how long component-accessible data lives, including state that
outlives its substrate block or the application. Terms are in
[glossary.md](glossary.md).

## Decisions

- **Component-accessible data is ephemeral or retained.** Ephemeral data
  lasts one pass (scratch memory, the current event, the effect log), and an
  ephemeral context (without substrate access) can only use ephemeral data.
  Retained data lives in the substrate, tied to a block. (Other subsystems,
  such as layout and display lists, have frame-local storage that components
  can't reach directly.)
- **Retained data is cached data or state.** Cached data can be recomputed
  (e.g., text layout). It's dropped on deactivation, may be dropped at other
  times (e.g., under memory pressure) and is never persisted. State can't be
  recomputed (e.g., whether a panel is expanded).
- **A state's lifetime is named by the first lifecycle transition it doesn't
  survive** (see "Lifecycle" in [substrate.md](substrate.md)):

  | Lifetime          | Lost on                | Example |
  | ----------------- | ---------------------- | ------- |
  | transient         | deactivation           | a form that starts over when hidden |
  | instance lifetime | destruction            | today's `use_state` |
  | persistent        | (survives destruction) | state restored when a block is recreated at the same path |

- **Instance lifetime is the current default**, so it rarely needs to be
  named.
- **A state's value ID is its revision**, which counts its changes (see
  "Value IDs" in [ids_and_routing.md](ids_and_routing.md)). It's 32 bits,
  with the low bit recording whether the state has a value, and clearing the
  state counts as a change. Initializing it doesn't, so a count of zero means
  that the state hasn't been modified (see "Modified state" under "Proposals"
  in [substrate.md](substrate.md)). A state reports its count and that bit as
  details, for the inspector. Rejected: taking revisions from the kernel's
  counter, which would double the size of a `state_storage<int>`.

## Proposals

### Transient state

- **Transient state is a substrate object whose cleanup resets it on
  deactivation**, like cached data. Its field type has the `TRANSIENT` role,
  and a field of that role without a cleanup function is zeroed on
  deactivation (see "Modified state" under "Proposals" in
  [substrate.md](substrate.md)). The role is implemented, but the C++ API
  isn't.
- **In C++, a `use_object` type resets its transient state in
  `reset_transient_state()`.** It's called on deactivation, after
  `clear_cache()`, and never on a cache clear, so a cache clear can't reset a
  form that's still showing.

### Persistent state

- **Persistent state lives in the block like other state while the block
  exists.** A system-wide persistence store holds the data of destroyed
  blocks, keyed by path ID (see [ids_and_routing.md](ids_and_routing.md)). A
  new block looks up its path and initializes from any entry, and a destroyed
  block writes its data back.
- **Only modified state is persisted.** State that still has its initial value
  isn't stored.
- **The persistence store must be bounded.** It should support LRU
  collection, so that state for blocks that never return doesn't pile up.
- **External storage is a choice of storage, not a separate lifetime.**
  Externally stored state can outlive the application.
- **Alia isn't in the serialization business.** Applications supply storage
  backends. In C++, the backend is passed explicitly, and it's selected by
  ordinary overloading on the backend and value types, which are both known
  at the call site. The application provides the overloads it uses, carries
  its backend in its context and writes its own wrappers.
- **Persistence matters when a block with modified state is destroyed.**
  Retention policies only destroy an inactive block without modified state
  on their own, which loses nothing (see "Retention policies" and "Modified
  state" under "Proposals" in [substrate.md](substrate.md)). A block with
  modified state is destroyed when its owner uses `KEEP_NONE`, when its key is
  deleted or when its owner is destroyed, and only persistent state survives
  that. The same answer that retention policies use could decide what's
  persisted.

### C++ API

A lifetime is chosen where state is declared. The names are placeholders.

```cpp
// instance lifetime (the default)
auto a = use_state(ctx, false);
// transient
auto b = use_transient_state(ctx, false);
// persistent, in memory (with an implicit or explicit key)
auto c = use_persistent_state(ctx, false);
auto d = use_persistent_state<T>(ctx, "show-details", false);
// persistent, external (an implicit key is less common and may require
// safeguards)
auto e = use_external_state(ctx, backend, "show-details", false);
auto f = use_external_state(ctx, backend, false);
```

## Hot reloading

Hot reloading is a developer feature that tries to preserve as much UI state as
possible across code changes. These options go from simplest to most
ambitious:

- Discard and rebuild the substrate, relying on persistent state. This works
  best with explicit key paths, since implicit traversal paths can change with
  the code.
- Diff the substrate before and after the reload, using structure and
  metadata (types, call sites) to carry over as much as possible.
- Much later, use the same diffing to reuse external state from older
  application versions whose paths were implicit.

## Open questions

- **Should every destruction save persistent state?** Saving fits a parent's
  destruction, but a keyed item deleted because its data is gone just leaves
  a store entry to age out. `alia_substrate_delete_key` knows the difference,
  and a scope under `KEEP_NONE` doesn't, so a "final" destruction may need to
  be expressible.
- **Which lifetime should `use_state` default to?** The leaning is instance
  lifetime (the cheapest one that behaves as people expect), with transient
  and persistent state opt-in. Earlier drafts proposed persistent.
- **What's the C ABI for external storage** (callbacks, rich return values)?
- **How does async external state work?** It combines storage backends with
  asynchronous signals, and it isn't designed yet.
- **How is a stored value checked against the block that loads it?** The
  bytes come from another run (or another build) and are copied into a block
  whose layout is fixed, so a store entry needs at least a size and a type
  signature (see "Verifying data from outside the binary" in
  [memory_safety.md](memory_safety.md)). Diffing the substrate for hot
  reloading needs the same metadata.
- **How does persistence interact with keyed blocks whose keys come from
  application data (e.g., list items)?** Presumably, the key path makes them
  stable automatically.
