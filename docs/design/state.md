# State Lifetimes and Storage

Status: partially implemented. Ephemeral and persistent data and state with
an instance lifetime exist. In C++, `use_state` keeps its state in the
substrate (surviving deactivation), and its revision number is the signal's
value ID. It marks the tree dirty when it changes. The substrate's
`TRANSIENT` role exists. Lifetimes as substrate roles, transient state in
C++, external state and an API for choosing a lifetime are proposals (see the
TODO in `alia/kernel/signals/state.hpp`).

This covers how long component-accessible data lives and where state can be
stored, including outside the substrate. Terms are in
[glossary.md](glossary.md).

## Decisions

- **Component-accessible data is ephemeral or persistent.** Ephemeral data
  lasts one pass (scratch memory, the current event, the effect log), and an
  ephemeral context (without substrate access) can only use ephemeral data.
  Persistent data lives in the substrate, tied to a block. (Other subsystems,
  such as layout and display lists, have frame-local storage that components
  can't reach directly.)
  - "Persistent" means kept across passes. Surviving the application is
    "durable" (see "External state").
  - *Rejected:* "retained" for this, which also named what a retention
    policy does with an inactive block (and retained-mode rendering). It
    only means the latter now.
- **Persistent data is cached data or state.** Cached data can be recomputed
  (e.g., text layout). It's dropped on deactivation, may be dropped at other
  times (e.g., under memory pressure) and is never saved. State can't be
  recomputed (e.g., whether a panel is expanded).
- **A state's lifetime is named by the first lifecycle transition it doesn't
  survive** (see "Lifecycle" in [substrate.md](substrate.md)):

  | Lifetime          | Lost on      | Example                             |
  | ----------------- | ------------ | ----------------------------------- |
  | transient         | deactivation | a form that starts over when hidden |
  | instance lifetime | destruction  | today's `use_state`                 |

- **Instance lifetime is the current default**, so it rarely needs to be
  named.
- **The substrate has no lifetime beyond its blocks.** State that should
  come back when its block reappears is kept by retaining the block: a
  retention policy only destroys an inactive block without modified state on
  its own, which loses nothing (see "Retention policies" and "Modified state"
  under "Proposals" in [substrate.md](substrate.md)). A block with modified
  state is otherwise destroyed only when its key is deleted (so its data is
  gone), when its owner uses `RETAIN_NONE` (which asks for that) or when its
  owner is destroyed (which its owner's own retention decides). State that
  must survive more than that is external state.
  - *Rejected:* a persistence store that held the modified state of
    destroyed blocks, keyed by path ID, for blocks that were later created at
    the same path. Retaining the blocks does that without copying their
    state, and a store that outlived them would be a second retention policy
    behind the first (with its own bound and its own questions about which
    destructions to save).
- **A state's value ID is its revision**, which counts its changes (see
  "Value IDs" in [ids_and_routing.md](ids_and_routing.md)). It's 32 bits,
  with the low bit recording whether the state has a value, and clearing the
  state counts as a change. Initializing it doesn't, so a count of zero means
  that the state hasn't been modified (see "Modified state" under "Proposals"
  in [substrate.md](substrate.md)). A state reports its count and that bit as
  details, for the inspector. Rejected: taking revisions from the kernel's
  counter, which would double the size of a `state_storage<int>`.

## Proposals

### Lifetimes are roles

This follows "Resets and events" under "Proposals" in
[substrate.md](substrate.md).

- **A field's role is the lifetime of what it holds.** A role is defined by
  the reset that it doesn't survive, which is how lifetimes are named above,
  so each lifetime is a role, and cached data is one more:

  | Role        | Lost on                             | C++                       |
  | ----------- | ----------------------------------- | ------------------------- |
  | `PLAIN`     | (only destruction, and never reset) | `use_memory`              |
  | `STATE`     | destruction (instance lifetime)     | `use_state`, `use_object` |
  | `TRANSIENT` | deactivation                        | `use_transient_state`     |
  | `CACHE`     | deactivation and cache clears       | `use_cache`               |

- **A reset destroys, zeroes and re-creates.** The substrate runs a reset
  field's cleanup, zeroes it and reports it to its next use as new, so the
  code that initializes the field the first time runs again. Nothing has to
  restore an initial value in a cleanup.

### Transient state

- **Transient state is state with the `TRANSIENT` role.** In C++,
  `use_transient_state` is `use_state` with that role. When its block is
  reactivated, its storage is destroyed and zeroed, and `use_state`'s code
  that applies the initial value when the storage is new runs again. The
  role is implemented, but resets (see "Lifetimes are roles") and the C++ API
  aren't.
- **An object that mixes lifetimes resets its own parts.** A `use_object`
  type with the `STATE` role that holds transient parts resets them in
  `reset_transient_state()`, which is called on deactivation, after
  `clear_cache()`, and never on a cache clear, so a cache clear can't reset a
  form that's still showing. An object that's transient as a whole has the
  `TRANSIENT` role instead and needs no hook.

### External state

- **External state is a choice of storage, not a lifetime.** Its value lives
  in a backend that the application supplies, and a block can hold what it
  loaded as ordinary state or cached data. A backend may be **durable**
  (e.g., a file or a server), so its state survives the application, which
  is the case that persistence used to name. The substrate doesn't know
  about durability.
- **Alia isn't in the serialization business.** Applications supply storage
  backends. In C++, the backend is passed explicitly, and it's selected by
  ordinary overloading on the backend and value types, which are both known
  at the call site. The application provides the overloads it uses, carries
  its backend in its context and writes its own wrappers.
- **Alia helps where it already has what's needed.** Path IDs can key
  external state implicitly (see [ids_and_routing.md](ids_and_routing.md)),
  and the platform's configuration storage is a durable backend (see
  [platform.md](platform.md)). A snapshot of a UI's modified state, keyed by
  path ID, could support restoring a session and hot reloading, using the
  modified bit and path IDs. It would need a way to save values, which is
  open.

### C++ API

A lifetime is chosen where state is declared. The names are placeholders.

```cpp
// instance lifetime (the default)
auto a = use_state(ctx, false);
// transient
auto b = use_transient_state(ctx, false);
// external, with an explicit or implicit key (an implicit key is less
// common and may require safeguards)
auto c = use_external_state(ctx, backend, "show-details", false);
auto d = use_external_state(ctx, backend, false);
```

- **State signals name their lifetime in the function** (as above), since
  the same value type can have different lifetimes in different places.
- **Objects take their role from their type.** `use_object<T>` uses
  `T::substrate_role`, which defaults to `STATE`, since an object's type
  usually implies its lifetime (e.g., a text layout is a cache).
  `use_cache<T>` becomes `use_object` with the `CACHE` role, so it no longer
  keeps its value in a `std::optional` to re-create it after a clear.
  `use_memory<T>` is for data that's valid as zeros (`PLAIN`, so `T` must be
  trivial).
- **A type opts into events with a static `substrate_events` member**, and
  `field_use<T>` has accessors for whether the field was reset and for the
  events that it reports (see "Resets and events" under "Proposals" in
  [substrate.md](substrate.md)).

## Hot reloading

Hot reloading is a developer feature that tries to preserve as much UI state as
possible across code changes. These options go from simplest to most
ambitious:

- Discard and rebuild the substrate, relying on external state (or a
  snapshot of modified state, as in "External state"). This works best with
  explicit key paths, since implicit traversal paths can change with the
  code.
- Diff the substrate before and after the reload, using structure and
  metadata (types, call sites) to carry over as much as possible.
- Much later, use the same diffing to reuse external state from older
  application versions whose paths were implicit.

## Open questions

- **What's the C ABI for external storage** (callbacks, rich return values)?
- **How does async external state work?** It combines storage backends with
  asynchronous signals, and it isn't designed yet.
- **How is a saved value checked against the block that loads it?** If a
  snapshot's bytes come from another run (or another build) and are copied
  into a block whose layout is fixed, an entry needs at least a size and a
  type signature (see "Verifying data from outside the binary" in
  [memory_safety.md](memory_safety.md)). Diffing the substrate for hot
  reloading needs the same metadata.
- **How do implicit keys for external state work for keyed blocks whose keys
  come from application data (e.g., list items)?** Presumably, the key path
  makes them stable automatically.
