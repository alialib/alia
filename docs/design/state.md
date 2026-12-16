# State Lifetimes and Storage

Status: partially implemented. Ephemeral and persistent data, state with the
block lifetime and transient state (in C++, `use_transient_state`) exist. In
C++, `use_state` keeps its state in the substrate (surviving deactivation), and
its revision number is the signal's value ID. It marks the tree dirty when it
changes. External state is a proposal.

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

  | Lifetime       | Lost on      | Example                             |
  | -------------- | ------------ | ----------------------------------- |
  | transient      | deactivation | a form that starts over when hidden |
  | block lifetime | destruction  | `use_state`                         |

- **The block lifetime is the default**, so it rarely needs to be named. (It
  was called the instance lifetime, but "instance" says little on its own, and
  it's the block that decides how long the state lives.)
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
  "Value IDs" in [ids_and_routing.md](ids_and_routing.md)). It's 32 bits, and
  the two low bits say where the state stands:

  | Has a value | Modified | The state                        |
  | ----------- | -------- | -------------------------------- |
  | no          | no       | is waiting for its initial value |
  | yes         | no       | has its initial value            |
  | yes         | yes      | was written                      |
  | no          | yes      | was explicitly cleared           |

  - Applying the initial value doesn't count as a change (see "Modified state"
    under "Proposals" in [substrate.md](substrate.md)), but it sets a bit, so
    the value ID still changes.
  - A state reports its count and whether it has a value as details, for the
    inspector.
  - *Rejected:* taking revisions from the kernel's counter, which would double
    the size of an `int` state's storage.
  - *Rejected:* a count of zero meaning that the state isn't modified. A count
    can't go back, so transient state had to remember the count that it
    started over from.
- **The initial value applies until the state is initialized**, which is when
  it first has a value or is explicitly cleared, not just on its first use.
  So an initial value that arrives late (e.g., one that's loaded) is still
  applied, unless a write came first, and it's ignored from then on.
- **The storage behind `use_state` is internal.** Applications that hold their
  own state make signals for it with `ref`, or with `ref_with_revision` if
  they count its changes themselves.
  - *Rejected:* a public storage type that applications can hold (as in
    previous generations). A state's count is only good as a value ID because
    its consumers are destroyed along with it. A storage that an application
    replaces (e.g., with the document that it's part of) starts its count
    over, and a consumer that has already seen that count would keep showing
    the old value. With `ref_with_revision`, the application decides where the
    count lives.

### Lifetimes in the substrate

- **A field type declares its lifetime and its role separately** (see
  "Lifetimes, lifecycle bits and roles" in [substrate.md](substrate.md)). Its
  lifetime says what resets it, and its role says whether it's state or a
  cache. The usual combinations are:

  | Data            | Lifetime     | Role    | C++                       |
  | --------------- | ------------ | ------- | ------------------------- |
  | state           | `BLOCK`      | `STATE` | `use_state`, `use_object` |
  | transient state | `ACTIVATION` | `STATE` | (an object's own choice)  |
  | cached data     | `CACHE`      | `CACHE` | `use_cache`               |
  | plain data      | (none)       | (none)  | `use_memory`              |

- **A reset destroys, zeroes and re-creates.** The substrate runs a reset
  field's cleanup, zeroes it and reports it to its next use as new, so the
  code that initializes the field the first time runs again. Nothing has to
  restore an initial value in a cleanup.
- **Data whose count is a value ID has the block lifetime**, whatever its
  contents are, so that the count never goes back. It drops its contents when
  it's told about the events that end their lifetime.

### Transient state

- **Transient state is state that starts over when its block is
  deactivated.** Widgets in C keep theirs in fields with the activation
  lifetime, which are simply reset.
- **In C++, `use_transient_state` keeps its storage for the life of its
  block**, since its revision is its signal's value ID. On deactivation, it
  drops its value (which counts as a change), and when its block is
  reactivated, `use_state`'s code that applies the initial value runs again.
- **An object that mixes lifetimes resets its own parts.** A `use_object`
  type with the block lifetime that holds transient parts resets them in
  `alia_deactivated()`, which isn't called on a cache clear, so a cache
  clear can't reset a form that's still showing. An object that's transient as
  a whole, and whose value IDs nothing keeps, can have the activation lifetime
  instead, and it needs no hook.

### Lifetimes in C++

- **State signals name their lifetime in the function** (`use_state` and
  `use_transient_state`), since the same value type can have different
  lifetimes in different places.
- **Objects take their field's flags from their type**, since an object's type
  usually implies them. `T::alia_field_flags` holds everything that a field
  type's flags do in C: its lifetime, the lifecycle bits that it opts into, its
  role and whether its fields' IDs are used. The default is state with the
  block lifetime. A type that has the member gives all of its flags there, and
  leaving out the lifetime or the role is a compile-time error.
  - *Rejected:* a static member for each part. Each one needed a name that
    says what it is out of context (a role could be an accessibility role, and
    events could be input events), and nothing matched them up with C.
- **An object's hooks are named after the lifecycle bits that call them.**
  `alia_cache_cleared()` hears `CACHE_CLEARED`, `alia_deactivated()` hears
  `DEACTIVATED` (and returns whether the object still holds modified state, as
  a cleanup function does), and defining one opts the type into its bit.
  - *Rejected:* hooks named after what they should do (`clear_cache()`,
    `reset_transient_state()` and `is_modified()`). It's the object's choice
    what to drop, the last two were halves of one decision, and an ordinary
    class could easily have the first or the last.
- **The members that Alia looks for in other people's types start with
  `alia_`** (`alia_field_flags`, the hooks and `alia_describe()`). They're
  found by name alone, where Alia's namespace can't protect them, so the prefix
  says which library is asking. Otherwise, a class that happened to have a
  member with the same name would opt in by accident.
- **`use_cache<T>` is `use_object` with the cache lifetime and role**, in place
  of any that `T` gives, so a reset destroys the value, and its next use
  constructs it again. (It used to keep its value in a `std::optional` to
  re-create it after a clear.)
- **`use_memory<T>` is for data that's valid as zeros.** It has no lifetime,
  so it's never reported as new, and `T` must be trivially copyable.
- **`field_use<T>` holds the use's flags**, with `is_new()` for whether the
  field was reset (so the object was just constructed) and `reports()` for the
  lifecycle bits that its type opted into.
  - *Rejected:* keeping `is_initial_use()`, which told the first use of a
    field that's kept from a discovery use. Only a type that opts into
    discovery can tell them apart now.

## Proposals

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

### C++ API for external state

A lifetime is chosen where state is declared, as it is for transient state
(see "Lifetimes in C++"). The names are placeholders.

```cpp
// external, with an explicit or implicit key (an implicit key is less
// common and may require safeguards)
auto c = use_external_state(ctx, backend, "show-details", false);
auto d = use_external_state(ctx, backend, false);
```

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
