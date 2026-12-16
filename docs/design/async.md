# Asynchronous Results

Status: proposal. Nothing here is built, and the core has no machinery for
asynchronous requests yet. It depends on routing and dirty tracking (see
[ids_and_routing.md](ids_and_routing.md) and "Dirty tracking" in
[passes_and_effects.md](passes_and_effects.md)).

This covers results that arrive after the pass that asked for them, possibly
after the block that asked is gone. Waiting for a result within a frame is a
separate matter (see "Asynchronous work within a frame" in
[passes_and_effects.md](passes_and_effects.md)). Terms are in
[glossary.md](glossary.md).

## Decisions

- **A result is delivered by path and pulled during refresh.** The completion
  writes the result into a result store keyed by the requester's path ID. It
  never writes into the substrate. The component looks up its own path during
  refresh and takes whatever is there. So nothing has to resolve a path back
  to a block, which the substrate can't do anyway (it only maps an object to
  its path, with `alia_substrate_path_for_object`).
- **Dirtying uses a mark, and the mark only makes the refresh targeted.** The
  mark is the route ID and instance ID of the routing node that encloses the
  waiting component, as in dirty tracking. The path is what makes delivery
  correct. Without a usable mark, the result is still found the next time the
  component refreshes.
- **Checking a mark is safe.** It's a bounds check on the route ID and a
  comparison of the entry's instance ID with the mark's. Instance IDs are never
  reused, so a reused entry can't be mistaken for the original. At worst, the
  node is alive but the component inside it is gone, and the node is rerun
  for nothing.
- **A path doesn't need a stable route ID.** Route IDs don't survive
  reconstruction, but a mark is only needed for a live incarnation that
  wouldn't otherwise rerun. A recreated block runs its refresh anyway and
  finds the result by path.
- **The mark is kept in the store entry, not carried by the request.** If it
  travelled with the request, a block that's destroyed and recreated while
  the request is in flight would never be told: its first refresh finds the
  entry pending, and the result then arrives with the old mark, which is
  dropped. So a component that finds a pending entry at its path writes its
  own mark into it, and the completion marks whoever is currently waiting.
- **An entry also records the value ID of the request's inputs.** A path names
  a position, not a request, so a result for inputs that have since changed
  must not be taken as current. This also covers positions in loops that
  aren't keyed, where the same path can come to mean a different item.
- **The inputs' value IDs need the kernel's scope**, since entries outlive the
  blocks that requested them (see "Value IDs" in
  [ids_and_routing.md](ids_and_routing.md)). Counts start over when a source
  is recreated, so a recreated requester could match an entry for different
  inputs. Minted revisions, or counts paired with instance IDs, don't.
- **The store is bounded**, dropping its oldest results first. Results for
  paths that never return would otherwise pile up.
- **Completions arrive on the UI thread through the event queue**, like other
  background work (see "Frames" in
  [passes_and_effects.md](passes_and_effects.md)).

## Rejected

- **A weak handle to state** (an instance ID and a slot, validated like a
  mark). It drops every result for a block that was recreated, which is wrong
  for content that comes and goes (e.g., a virtual list item that scrolls
  back). Paths cover that case. Only the incarnation check survives, as a
  policy (see "Open questions").
- **Writing the result into the block from the completion.** That holds a raw
  pointer into the substrate across frames, which stops being safe once
  inactive blocks are collected.

## Open questions

- **Incarnation policy.** By path alone, a result that was requested by a
  dialog that has since closed lands in the dialog when it's reopened. That's
  wanted for a virtual list item and probably not for state with an instance
  lifetime. An entry could optionally record the requester's instance ID and
  reject other incarnations. Which is the default, and does it follow the
  lifetime of the state involved?
- **Deferred writes.** A long-running action can't write to a signal when it
  finishes, since state is only written by the effects of a pass that reached
  it (see "Contracts" in [passes_and_effects.md](passes_and_effects.md)). (In
  C++, a `use_state` binding holds a raw pointer to its storage.) Its result
  has to come in through a refresh, like any other. How does a result that a
  refresh pulls then change state, given that refreshes are discouraged from
  posting effects? Actions in general are only valid for the call too (see
  [cpp_api.md](cpp_api.md)).
- **Cancellation.** A requester can cancel from its substrate cleanup (on a
  deactivation or a reset), but that conflicts with results that should
  survive recreation. It probably follows the incarnation policy.
- **The cost of capturing a path.** Paths are built lazily and vary in size,
  so each request allocates one. That's probably fine at the rate requests are
  made.
- **The C ABI.** What does a request look like, and how does a completion from
  another thread reach the queue (see "The platform and the web" in
  [roadmap.md](roadmap.md))?
- **Related designs.** Deflicker (holding the previous value while a new one
  is pending) and asynchronous external state (see [state.md](state.md)) would
  build on this.
