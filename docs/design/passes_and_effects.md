# Passes and Effects

Status: partially implemented. The effect model, incomplete refresh passes and
the work-step update API exist. Pass types, property bits (beyond a targeted
flag), dirty tracking, memoized components and targeted routing don't.

This is the execution contract between Alia and component code: what happens
in a frame, what component code may do during a pass, how changes are applied,
and "what reruns when". Terms are in [glossary.md](glossary.md).

## Decisions

### Frames

- **Alia is multipass.** A frame generally runs passes that deliver queued
  input and timer events, one or more refresh passes (which observe state,
  re-specify the UI and emit layout), layout resolution (not a pass over
  component code) and an output pass that builds the display list (see
  [display_lists.md](display_lists.md)).
- **Hosts enqueue input and drive the system through the work-step API**
  (`alia_ui_system_begin_update`, `alia_ui_work_step` until idle, then
  `alia_ui_system_end_update`).
- **The state tracking mode (`alia_ui_set_state_tracking`) says when a refresh
  is needed before input and before drawing.** `UNTRACKED` (the default)
  always refreshes. `TRACKED` refreshes only when the UI is dirty, and the app
  reports changes that Alia doesn't already know about through
  `alia_ui_mark_dirty`. Changes that go through Alia (signal writes in
  actions, timers, system events) mark the UI dirty on their own.
- **There's no mode that never refreshes**, since the system marks the UI
  dirty for its own changes (effects, surface size, loaded fonts). **There's
  one mode, not one per refresh point**, since an unreported change can affect
  which elements exist and where, so input needs the same refresh as drawing.
- **Guidelines for event processing:** events within a frame are delivered in
  sequence, with a refresh in between when one changed state. Consecutive
  pointer moves can be merged. Events queued by components or effects are
  delivered in the same frame.
- **Timers are scheduled events, and animations request refreshes.** The
  system reports whether another frame is needed (`alia_ui_needs_tick`,
  `alia_ui_next_wake_ns`). An animation's request marks the whole UI dirty
  (see "Frames that only render" under "Proposals").
- **A timer is plain data in its owner's data.** The owner embeds an
  `alia_timer_state` and passes one of its element IDs to the calls that start
  the timer and handle its event (as keyboard clicks work). Timers that can run
  at the same time use different parts of the owner's ID.
  - A timer's only state is the time that it fires, which is 0 if it isn't
    armed. A timer that would fire at time 0 fires a nanosecond later.
  - *Rejected:* timers that always have substrate fields of their own (as
    `alia_timer_use` gave them). Each used two fields, one just for an ID, and
    kept a copy of that ID. A use call could still come back as a convenience
    on top of this.
- **The core is single-threaded.** Component code runs on the thread that
  drives the UI system, and synchronization is the application's job.
  Background work reports back through the event queue.

### Kinds of events

- **Every pass delivers exactly one event.** "Event" covers everything that
  drives a pass. The kinds (defined in [glossary.md](glossary.md)) are:

  | Kind | Purpose | May post effects? | Examples |
  | ---- | ------- | ----------------- | -------- |
  | pipeline event | run a stage of the frame pipeline | discouraged | refresh, output (eventually layout) |
  | input event | report that something happened | yes | keys, pointer motion, scroll input, timers, focus and mouse gain/loss/hover |
  | internal event (command) | ask components to make a change | yes | scroll into view |
  | internal event (query) | ask components for information | no | focus predecessor and successor |

- **Queries are read-only**, so Alia can issue them at any time (e.g., while
  handling a key press) without worrying about state changes. Commands and
  input events are where effects are expected. Refresh observes state and
  re-specifies the UI, and output only emits.
- **Refresh is the only pass that decides what's in the UI.** Layout only
  describes the shape of what refresh decided. Layout emission is part of
  refresh today. Separating it lets layout be invalidated independently, and
  whether it then becomes a separate pass over component code or a retained
  specification re-measured without one is open (see "Separating layout from
  refresh" in [layout.md](layout.md)).

### Passes are mutation-free

- **Component code posts effects instead of mutating state**
  (`alia_post_effect`, `alia_post_write`). Effects go into a pass-local FIFO
  log and run after the pass. Effect objects usually live in the pass's
  scratch arena, and anything they refer to must be copied there or outlive
  the pass.
- **Effects carry no label** (`alia_post_effect` and `alia_post_write` take
  none). A label for every assignment is too much to ask of C++ code, and
  the generated alternatives aren't useful (e.g., `std::source_location`
  would point into the library). Effects that describe themselves are the
  plan for showing what a pass posted (tracked in the roadmap).
- **Passes are never aborted.** Previous generations aborted a pass (by
  throwing in C++) when state changed. Every pass now runs to completion, and
  every component in a pass sees the same state. Delivering an event to
  several components therefore has no ordering hazards (though effect order
  can matter).
- **C ABI widgets don't post effects for the application.** They return event
  codes and values (or element IDs), or write back through signals (setting
  `ALIA_SIGNAL_WRITTEN` and, for fixed-size values, writing the value into the
  signal structure). The caller turns that into an effect.
- **The button reports only that it was activated** (`alia_button_begin`
  returns a `bool`, as does C++ `button` without an action). It doesn't
  report right clicks. Context clicks can happen on any element, so they
  belong with the generic element detectors rather than with each control.
  (Giving controls a small result that includes their element ID, so that
  callers can use those detectors, is tracked in the roadmap.)
- **Applications post effects through the C ABI.** In C++, actions describe
  the effects to post for an event, and writable signals post their writes
  (`post_write`), which also covers translating C ABI widget writes. Other
  language APIs should offer something similarly clean.

### Refresh passes

- **Refresh is where component code observes state (including external
  application state) and re-specifies the UI.** It can't be aborted, but
  subtrees can be culled when they're known not to need it.
- **A refresh pass can be marked incomplete**, and refresh passes repeat until
  one completes cleanly. Today, the only cause is substrate discovery, and
  only a complete refresh is swept for what it stopped visiting (see "Keyed
  blocks" and "Conditionals" in [substrate.md](substrate.md)). The UI system
  gives up after 100 passes, and it doesn't sweep then.
- **A failed layout assumption would also trigger another refresh** (proposed in
  "Layout assumptions" in [layout.md](layout.md)). The two kinds of repetition
  call for different limits (see "Backward dependencies" under "Proposals").
- **Only refresh passes make substrate lifecycle decisions** (see
  [substrate.md](substrate.md)).

### Focus

- **Focus is observable during refresh. Changes are requested, take effect
  after the pass and trigger a refresh.** Keyboard navigation follows the
  structural order of focusable elements, found with query events. The old
  implementation is in `ui/system/api.cpp`, disabled with `#if 0`.

### Errors and exceptions

- **Component code (and functions applied to signal values) is assumed not to
  throw.** The core doesn't use exceptions for control flow, so building
  without them should work (including on Emscripten, where they're still
  enabled). Development builds of the C++ API could catch and display
  unexpected exceptions as a best effort.

## Contracts

- No mutation of observable state during a pass. Effects run after it. (The
  built-ins write other persistent data during passes. See "What a pass may
  write" under "Proposals".)
- State in the substrate is only written by the effects of a pass that reached
  it. A state signal isn't kept past its pass's effects, so nothing writes to
  the state of an inactive block. Changes that originate elsewhere (e.g., an
  asynchronous result) come in through a refresh pass, which observes them (see
  [async.md](async.md)).
- Queries post no effects.
- Changing internal state during refresh is discouraged. If code in the pass
  already observed it, the pass would have to be marked incomplete. Whether
  it's allowed at all is open.

## Rejected

- **Aborting passes on state changes** (the legacy model, which kept
  downstream code from acting on inconsistent state). Mutation-free passes
  give every component the same state without aborting.
- **A tiered event code with groups in the upper bits** makes one grouping
  cheap and the rest awkward, since the axes (effects, origin, mechanics,
  routing) cut across each other.
- **"Phase", "mode" and "class" as names for the pass type.** "Phase" is used
  by layout resolution ("stage" is the frame pipeline), "mode" by substrate
  traversal, and "class" is too generic. "Pass kind" would also work, but
  "kind" already names the semantic event kinds.
- **A trie of pending async results' routes per refresh** is replaced by
  marking dirty bits when results arrive.
- **"Pure components"** (see "Memoized components").

## Proposals

### Pass types and event properties

Direction agreed. The encoding is open.

- **An event's category is replaced by a pass type plus property bits.** Today,
  categories (`REFRESH`, `OUTPUT`, `INPUT`) mix mechanics (which branch a
  widget runs) with semantics (what components may do). Commands and queries
  ended up in `INPUT` because they mechanically need placements, element IDs
  and interaction logic.
- **A pass type** is a few reserved bits of each event type's code, which
  widgets `switch` on for their main branch (`alia_pass_type(ctx)`: refresh,
  interaction, output and later layout). The event type determines the pass
  type. It's named for the pass rather than the event because that's the
  question widgets are really asking ("What kind of pass is this?").
- **Property bits** are declared per event type in the event X-macro table
  (e.g., `EMITS_LAYOUT`, `CONSUMES_PLACEMENTS`, `MAY_POST_EFFECTS`,
  `INTERNAL`, `TARGETED`). Any axis is one mask test, named compound masks
  cover common groupings, and nonsensical combinations can be caught at
  compile time. This enables enforcing the query rule in development builds,
  labeling passes in traces and the inspector, adding kinds of passes (e.g.,
  an inspector probe that consumes placements but posts nothing) and
  generating tables for bindings and documentation (per the X-macro rule in
  [c_abi.md](c_abi.md)).
- **Properties are layered like the code.** The kernel owns the effect log,
  routing and the notion of refresh, and layout, placements and output are UI
  concepts. So the kernel defines
  `MAY_POST_EFFECTS`, `TARGETED` and something like `OBSERVES_STATE`. The UI
  layer defines layout, placement and output bits. A non-UI kernel client
  (see [external_integration.md](external_integration.md)) defines its own
  events. The kernel shouldn't define anything like "interaction".

### What reruns when

Currently, every refresh is a full traversal. Eventually, this should be a
section of the spec.

#### Memoized components

- **Memoization is chosen at the call site** (e.g., `memoize(ctx, f,
  args...)`), and the call is skipped unless something it depends on changed.
- **A memoized component has no undeclared inputs.** It may only read its
  arguments (as signals or comparable values, compared by value ID), its own
  persistent state (so it can be stateful), and ambient context (covered by the
  metrics and paint IDs in `alia_context_ids`, whose style part is described
  under "Memoized components" in [style_model.md](style_model.md)). It must not
  read application data through pointers, globals or captured references, since
  Alia can't see when that data changes. Posting effects is fine, since effects
  are outputs of a pass.
- **During refresh, it's skipped unless an argument's value ID changed, the
  metrics or paint ID changed, or it's dirty.** The first two are checked at
  the call site, and the last is a bit in its routing table entry.
- **When it reruns, all of its code runs.** Content that should be skipped
  independently must be memoized separately.
- **A memoized component is always a routing node** (see "Routing" in
  [ids_and_routing.md](ids_and_routing.md)). That's cheap compared with the
  rest of what memoization needs, and it already needs a block, the ability to
  skip its content (and placements) and a way to be found. Events targeting
  elements inside it are routed through it.
- **It must emit a single top-level layout node**, so its layout can be cached
  (input IDs, the subtree's layout specification, resolved requirements and
  geometry). Layout can be recomputed from the cached specification when
  something outside changes. Caches can be dropped in bulk to save memory.
  Its layout assumptions are rechecked then, and a failure marks it dirty.
  Skipping it in later passes also means skipping its placements (see
  "Skipping and placement structure" in [layout.md](layout.md)).
- **It can't sit directly within a key scope** (see "Memoization and key
  scopes" in [substrate.md](substrate.md)).
- **Memoization only covers refresh.** Every update still builds a full
  display list, an elements-only output pass runs before each input event,
  and the confirm step can add another. Widgets also read their signals
  during output, so the application's signal expressions are evaluated on
  every pass. So "a click only reruns a handful of blocks" is true of
  refresh, not of the frame, until skipped scopes can keep their output too
  (see "Retained fragments" in [display_lists.md](display_lists.md)).
- **The declared-inputs contract can be checked by running a skipped component
  anyway.** C++ can't enforce it (content lambdas that capture by reference
  are the idiom). But passes don't mutate and their outputs are plain data, so
  a development build can rerun a component that was skipped and compare the
  layout specification and effects that it produces with what was kept. A
  difference means an undeclared input.
- **"Memoized" replaced "pure components".** "Pure" was only accurate under a
  model where persistent state and context count as inputs and effects as
  outputs, and it suggested statelessness.

#### Dirty tracking

Today, there's one system-wide dirty flag (`alia_kernel_mark_dirty`), set
whenever state changes or effects run, which causes a full refresh.

- **Dirty bits live in routing table entries**, giving the legacy design's
  shape (parent-linked records at skip points, with marks propagating to the
  root) without a separate tree. An entry may also have an "animating" bit,
  which stays set every frame until the animation ends.
- **A mark names a routing node by route ID and instance ID.** A mismatched
  instance ID means the node is gone, and the mark is dropped. Otherwise, it
  sets the entry's bit and its ancestors', stopping at an already dirty entry.
- **Refresh descends through dirty entries.** A memoized component is skipped
  only if its entry is clean (and its inputs are unchanged), and its bit is
  cleared on entry. Non-memoized routing nodes (e.g., keyed blocks) never
  skip during refresh, so their bits just mark the path.
- **Anything that can mark records its enclosing route when it's created (during
  refresh).** State objects mark on write, async requests mark when their result
  arrives (through the mark in their store entry, see [async.md](async.md)),
  layout assumption nodes mark on failure, and refresh-level animations
  set the animating bit. External application state has no route, so a
  system-wide flag reruns the root, and memoized components below are still
  skipped if their inputs are unchanged.
- **Marks on inactive content are kept until reactivation**, since routing
  entries survive deactivation. Marks on destroyed content are dropped by the
  instance ID check, which is safe.
- **Setting a dirty bit outside a pass doesn't break the mutation-free rule**,
  since the routing table is Alia's own bookkeeping.

#### Direct invocation (to investigate)

- Invoking a component without running its ancestors' code (to deliver an
  event or refresh it when only it is dirty) relies on the same
  declared-inputs contract as memoization. It also needs to reconstruct the
  context it would have been invoked with and to start at the right place in
  the placements. It's a separate mechanism from memoization (and shouldn't
  share the name), and it may be its own kind of routing node.

#### External state changes

- External state is only observed during refresh, so deciding when refresh is
  needed requires formal change notifications. Ideas: actions that call back
  into the application imply an external change (but `use_state` changes don't),
  and applications could mark routing nodes dirty directly for fine granularity.

### What a pass may write

Direction agreed. The names are placeholders.

"No state mutation during a pass" is too broad as stated. The built-ins write
persistent data during passes: a checkbox fires its click flare during an input
pass, and a scroll region updates its layout (viewport, content size and
gutters) on every pass other than refresh. There are three classes of
persistent data, with different rules:

- **observable state** - state that other components, or earlier code in the
  same pass, can read (e.g., `use_state`, application data) - It's only
  changed through effects.
- **private data** - data that only its own instance reads, on later passes
  (e.g., a widget's interaction bits) - It can be written in place.
- **stage results** - data that a later point in the pipeline writes and
  earlier code reads (e.g., a scroll state that's declared ahead of its
  region, so that a scrollbar before the region can use it) - These are
  backward dependencies (see below).

- **The classes need names because dirty tracking depends on them.** A write
  made in place leaves no mark, so anything that a refresh (or a memoized
  component) reads has to be observable state or a registered stage result.

### Backward dependencies

Direction agreed. To design.

Several mechanisms let code read a result that's only produced later in the
frame: incomplete refresh passes, layout assumptions, state assumptions,
downstream components, box readers, "last measured" slots (see "Component
traversal" in [roadmap.md](roadmap.md)), and ad hoc cases like the scroll
state above and widgets that call `alia_ui_mark_dirty` when hovering changes
what they show.

- **They're one concept**: a read of a later stage's result, registered with
  what was assumed, verified once the result is known, and marking the reader
  dirty if the assumption fails. They should be designed as one, with the
  frame pipeline drawn out (also on the roadmap), before more of them are
  built separately.
- **State-dependent layout belongs here too** (see "States that affect more
  than paint" in [style_model.md](style_model.md)), and so does a component
  whose contents' styles depend on its interaction states (see "States and
  contents" there).
- **Discovery doesn't need a pass cap.** Each pass that discovers something
  records the type of a slot that had none, and there are only so many slots,
  so the passes always end. (Code that made a new dynamic slot on every pass
  would never finish. A slot that's a field of a block that's being discovered
  is only new once more, since the next pass knows the block's type.) If
  nothing changes after a discovering pass, the next one takes the same paths,
  so it discovers nothing. Development builds could report a block that's
  discovered on such a pass, since that means the refresh observed something
  that isn't deterministic (e.g., external state that changed between the
  passes). That needs a definition of "nothing changed" (the system-wide dirty
  flag is too coarse, and it's due to be replaced) and a refresh event that
  says why a pass is incomplete. (The current cap also lets layout read the
  output of a pass that discovered something, which discovery doesn't allow.)
- **A refresh that's repeated for a failed assumption needs a budget**, since
  assumptions can oscillate. When it runs out, the last pass's output is used.
  (Unlike a discovering pass's, it's usable, just inaccurate.) The system
  stays dirty, so the next frame refreshes again, and development builds
  report the assumption that didn't settle. A pass whose assumption failed
  may be repeated, while one that discovered something must be, so the
  refresh event has to say which happened. Such a pass can still be swept
  for keys if it didn't discover anything, since it visited every key that's
  in use.

### Asynchronous work within a frame

- **Results that arrive in a later frame are a separate design** (see
  [async.md](async.md)).
- **Favor a smooth UI where results arrive gradually over one that stalls to
  stay consistent.**
- **Waiting is only an optimization.** Anything that depends on pending work
  has a fallback that's correct to show (placeholders, stale data, fallback
  metrics), and the frame can always go out without the result.
- **Waits are bounded by the frame's deadline**, with a few milliseconds of
  slack (something like 5 to 10 ms). A frame never waits past its deadline.
  Holding the first frame longer might be an opt-in.
- **Completion invalidates only the stage that consumes the result**: refresh
  (structure or component state), layout (measurements, e.g., font metrics),
  output (what's drawn but not where) or render (resources referenced by
  handle, e.g., glyphs or decoded images, where the renderer uses what's
  ready and requests another render, not a refresh).
- **Each stage checks for pending work it consumes and either waits briefly or
  falls back.** Pending work is registered from passes with a hint about
  whether it's worth waiting for, and completions wake the host like input
  and timers do.
- **Prerequisites:** building and presenting must be separate steps (the
  platform is synchronized inside `build_display_list` today, so on the DOM,
  building is presenting), and layout must be a stage that can be invalidated
  on its own, owning (or keeping alive) the inputs it measures, like prepared
  text blocks (which are only rebuilt on refresh today, because layout nodes
  borrow them).

### Frames that only render

Direction agreed. To design. This is the scheduling side of "Minimal redraw"
in [display_lists.md](display_lists.md).

- **"Another frame is needed" would become three reports**: an update is
  needed (passes), only a new display list is needed (the output is stale),
  or only a render is needed (the latest list varies with time, or a
  resource that a renderer was waiting for arrived). `alia_ui_needs_tick`
  only reports the first today, and every frame that a host runs is an update
  followed by a render of every surface.
- **A frame that only renders runs no component code.** The renderers
  evaluate the latest drawn list for the new time. `alia_ui_render` already
  renders the latest list without rebuilding it when nothing changed, so
  what's missing is the time as an input and the report.
- **The report says until when** (the end of the last trajectory, or
  indefinitely), so that a host can go back to sleep, as it does with
  `alia_ui_next_wake_ns`.
- **A host that ignores the distinction and always updates is still
  correct**, so hosts can adopt it one at a time.
- **On a DOM surface, values that the browser animates need no frame at
  all.**
- **This is the same invalidation as a late resource** (see "Asynchronous
  work within a frame" above), which requests another render and not a
  refresh.

## Reference: the legacy update loop

The pointer-related steps that still need reinstating followed this order:

1. Refresh if the event queue is empty, then drain the input queue.
2. Process due timers. Requests made during this cycle are deferred to the
   next one, so a timer can't loop within an update.
3. Resolve layout and update the element under the pointer.
4. Honor pending requests to make an element visible, which may require
   another refresh.
5. Refresh before drawing if needed.
6. Resolve the cursor. A pointer-capturing element's cursor wins over the
   hovered element's.
7. Update tooltips based on elapsed time.
8. Deliver pointer loss and gain notifications if the interacting element
   changed, which may require another refresh.

Pointer capture overrides hit testing for later pointer events (that's how
dragging works). Pointer events should eventually be unified across mouse,
touch and pen, with device type, pressure and tilt.

## Open questions

- **The true pass structure.** When is a refresh needed? Should refresh always
  emit layout (the roadmap plans to separate them)? When is layout resolution
  needed, and can multiple resolutions per frame be avoided? What should the
  output pass API look like, who's responsible for the refresh before it, and
  when does the host take over drawing?
- **Should the host drive passes itself?** One sketch has the application loop
  over `alia_ui_next_pass`/`alia_ui_begin_pass`/`alia_end_pass` within a frame.
  The other has Alia call back (`alia_dispatch_frame(ui, app_ui_fn, userdata)`).
  The work-step API is a middle ground. The first matters for languages where
  calling back into application code from the core is awkward.
- **Is changing internal state during refresh allowed** if the pass is marked
  incomplete? Relatedly, effects that a refresh pass posts mark the kernel
  dirty, but the UI system clears that when the refresh finishes, so the
  state that the last pass's effects change isn't refreshed until something
  else marks the system dirty.
- **Should events bubble, and how?** (See also the stale-route question in
  [ids_and_routing.md](ids_and_routing.md).)
- **How much context access can be inlined in general?**
- **Pass types:** what's the exact encoding (pass type bits, which properties)?
  Settle it after layout is separated from refresh. What pass types should the
  kernel define (it currently defines `REFRESH` and `INPUT`, with timers in
  `INPUT`)? Is "command" the right name, given that application-level commands
  (menu items, shortcuts) may want it ("directive" is an alternative)?
- **`FOCUS_RECOVERY`** is in the `INPUT` category but unused, and its kind
  isn't settled.
- **What's the overall error strategy** (panics, returned errors, assertions)?
