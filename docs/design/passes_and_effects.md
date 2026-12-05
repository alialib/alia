# Passes and Effects

This document describes the execution contract between Alia and component
code: what happens in a frame, what component code may and may not do during a
pass, and how changes are applied. It also collects what's known so far about
"what reruns when". Terms are defined in [glossary.md](glossary.md).

Status: The effect model, incomplete refresh passes and the work-step update
API are implemented. Dirty tracking, memoized components and targeted routing are
not. Several questions about the overall pass structure are still open (see
the end of this document).

## Overview

At a high level, Alia follows the standard flow of declarative UI systems:

1. The system receives an event.
2. Processing the event changes application state.
3. The component code specifies a new UI based on the new state.
4. The system makes the presented UI match the new specification.

Alia is multipass, so steps 2 and 3 happen in separate passes over the
component code, and further passes (or offline stages like layout
resolution) are needed to complete step 4. A frame generally involves:

- one or more passes to deliver queued input and timer events
- one or more refresh passes, which observe state, re-specify the UI and emit
  layout
- layout resolution, which isn't a pass over component code
- an output pass, which builds the display list (see
  [display_lists.md](display_lists.md))

## Kinds of events

Every pass delivers exactly one event, so "event" covers everything that
drives a pass, not just things that happened in the outside world. The kinds
are defined in [glossary.md](glossary.md):

| Kind                       | Purpose                                | May post effects?       | Examples                                               |
| -------------------------- | -------------------------------------- | ----------------------- | ------------------------------------------------------ |
| pipeline event             | run a stage of the frame pipeline      | discouraged (see below) | refresh, output (and eventually layout)                |
| input event                | report that something happened         | yes                     | key press, pointer motion, scroll input, timer, focus gain/loss, mouse gain/loss/hover |
| internal event (command)   | ask components to make a change        | yes                     | scroll into view                                       |
| internal event (query)     | ask components for information         | no                      | focus predecessor, focus successor                     |

Keeping these distinct matters for the contract below. Queries are
read-only, so Alia can issue them at any time (e.g., while handling a key
press, to find where focus should go) without worrying about state changes.
Commands and input events are where effects are expected. Pipeline events
have their own rules: refresh observes state and re-specifies the UI, and
output only emits.

Layout emission is currently part of the refresh pass. Once it's separated
(see the "Frames and asynchronous work" section of [roadmap.md](roadmap.md)),
layout will be its own pipeline stage, driven by its own pipeline event, and
it will be able to be invalidated independently of refresh.

The code doesn't make this distinction yet. Its event categories are
`REFRESH`, `OUTPUT` and `INPUT`, where `INPUT` holds everything that isn't a
pipeline event, including the scroll-into-view command and the focus
predecessor and successor queries. (`FOCUS_RECOVERY` is also in `INPUT`, but
it's currently unused and its kind isn't settled.)

### Pass types and event properties

Status: direction agreed, encoding still open.

In the code, an event's category currently serves two different purposes:

- **mechanics** - Almost every use of a category is a widget choosing which
  branch of its implementation to run: emit layout on refresh, or consume its
  box and then either run interaction logic or emit output. Commands and
  queries ended up in `INPUT` because, mechanically, they need the same
  things as input (placements, element IDs and the widget's interaction
  logic). For example, a scroll view needs its box to scroll something into
  view.
- **semantics** - The kinds above describe what an event *is* and what
  components may do in response.

No single hierarchy captures all the useful ways of grouping events, because
the axes cut across each other:

- effects - Input events and commands may post effects. Queries and pipeline
  events may not.
- origin - Input events come from outside the component code. Commands and
  queries come from Alia.
- mechanics - Refresh emits layout (for now). Interaction events consume
  placements. Output consumes placements and emits a display list.
- routing - Events are either targeted or broadcast. (This is already a flag.)

A tiered code (with groups in the upper bits) would make exactly one of these
groupings cheap to test and the rest awkward. So the direction is:

- **A pass type** - A few bits of each event type's code are reserved for the
  type of pass that the event drives, which widgets can `switch` on for their
  main branch (e.g., refresh, layout once it's separated, interaction and
  output). This is what most component code needs. It replaces the current
  categories, and it's named for the pass rather than the event because
  that's the question widgets are really asking ("What kind of pass is
  this?"). It also pairs with the existing event type: the event type is the
  specific event, and it determines the pass type. For example:

  ```c
  switch (alia_pass_type(ctx))
  {
      case ALIA_PASS_REFRESH: ...
      case ALIA_PASS_INTERACTION: ...
      case ALIA_PASS_OUTPUT: ...
  }
  ```

  Other names that were considered and rejected are "phase" (already used for
  the phases of layout resolution, with "stage" used for the frame pipeline),
  "mode" (already used for substrate traversal modes) and "class" (too
  generic). "Pass kind" would also work, but "kind" is already used for the
  semantic kinds of events above.
- **Property bits** - Each event type also declares its properties as bits in
  the event X-macro table, alongside the existing flags column. Possible
  properties include `EMITS_LAYOUT`, `CONSUMES_PLACEMENTS`,
  `MAY_POST_EFFECTS`, `INTERNAL` and `TARGETED`. Any axis is then a single mask
  test, and named compound masks can cover the groupings that people actually
  use. Since the table is static, nonsensical combinations can be caught at
  compile time.

Property bits also make it possible to:

- enforce the query rule in development builds (e.g., assert that a pass
  delivering an event without `MAY_POST_EFFECTS` posts no effects)
- label passes meaningfully in traces and the inspector
- add new kinds of passes without rethinking a hierarchy - For example, an
  inspector probe pass would consume placements but post no effects.
- generate tables for bindings and documentation (in keeping with the X-macro
  rule in [c_abi.md](c_abi.md))

Properties should be layered the same way the code is. The kernel owns the
effect log, routing and the notion of refresh, so it defines properties like
`MAY_POST_EFFECTS`, `TARGETED` and something like `OBSERVES_STATE`. Layout,
placements and output are UI concepts, so the UI layer defines those bits. A
non-UI client of the kernel (e.g., a driver for an external object tree; see
[external_integration.md](external_integration.md)) would define its own
events using whichever kernel properties it needs. Note that this means the
kernel shouldn't define anything like "interaction" itself.

Open questions:

- What's the exact encoding (how many bits for the pass type, and which
  properties are worth having)? This should be settled after layout is
  separated from refresh, since that changes which pass types and mechanical
  properties exist.
- What pass types should the kernel itself define? Currently, the kernel
  defines the `REFRESH` and `INPUT` categories (with timers in `INPUT`).
- Is "command" the right name? It matches command-query separation, but
  "command" may also be wanted later for application-level commands (menu
  items, keyboard shortcuts). "Directive" is an alternative.

## The contract

### Passes are mutation-free

Component code doesn't mutate state during a pass. Instead, it posts effects
(`alia_post_effect`, `alia_post_write`), which are queued in a pass-local FIFO
log and run after the pass completes. Effect objects are generally allocated
from the pass's scratch arena, and anything they refer to must either be
copied there or remain valid until the end of the pass.

This replaces the model used by previous generations of Alia, in which a
component that changed state in response to an event would abort the pass
(by throwing an exception in C++) so that downstream code wouldn't act on
inconsistent state. **Passes are never aborted anymore.** Every pass runs to
completion.

Because nothing changes until the pass is over, every component in a pass sees
the same state. This also means that delivering an event to more than one
component doesn't create ordering hazards, so multiple components could act on
the same event if that turns out to be useful. (Though effect order could still
matter, of course.)

### How components communicate changes

The layers divide the work as follows:

- C ABI widgets don't post effects for the application. They report what
  happened by returning event codes and values (or element IDs), or by writing
  back through signals. A signal write is reported by setting
  `ALIA_SIGNAL_WRITTEN` in the signal's flags (and writing the value into the
  signal structure for fixed-size values). It's then the caller's
  responsibility to translate that into an effect.
- Applications post effects through the C ABI.
- The C++ API bundles this together through actions and signals:
  - An action is a declarative description of the effects to post in response
    to an event. The application passes it into a component, and the
    component invokes it when the event occurs.
  - A writable signal turns writes into effects. When a component writes to
    a signal, the signal posts the write (`post_write`) rather than applying
    it, so the change takes effect after the pass like any other effect. This
    also covers translating the signal writes reported by C ABI widgets.

  Ideally, APIs for other languages will offer something similarly clean.

### Refresh passes

Refresh passes are where component code observes state (in particular,
external application state) and re-specifies the UI. A refresh pass can't be
aborted, but subregions of the tree can be culled when they're known not to
need a refresh.

A refresh pass can be marked as **incomplete**, in which case another refresh
pass is issued once it finishes, until a pass completes cleanly. (The passes
of one refresh share a refresh counter value.) Currently, the main reason for
an incomplete pass is substrate discovery: a pass that discovers a new block
marks itself as incomplete.

A refresh can also be invalidated by layout. Components can make assumptions
about their own layout results during refresh (e.g., about their assigned
width or the visible part of their content), and if layout resolution finds
that an assumption doesn't hold, another refresh pass is issued. This is
proposed in "Layout assumptions" in [layout.md](layout.md). Both kinds of
repetition need the same safeguards: detecting cycles, capping the number of
passes and reporting what failed to converge in development builds.

Changing internal state during a refresh pass is discouraged. It may still be
allowed, but if any code in the pass had already observed that state, the pass
would have to be marked as incomplete. Whether this is allowed at all is still
to be decided.

Only refresh passes make substrate lifecycle decisions (recording which
blocks were visited, deactivating, sweeping and destroying). Other passes
follow the structure that the last refresh left behind, so they can skip
content freely. See "Only refresh passes make lifecycle decisions" in
[substrate.md](substrate.md).

### Focus

Focus is observable during refresh (e.g., a component can ask whether one of
its elements has focus). Focus changes are requested rather than applied
directly, and they take effect after the pass, which in turn triggers a
refresh so that the UI can reflect the new focus. Keyboard navigation follows
the structural order of focusable elements, and finding the next or previous
focusable element is done by issuing a query event through the tree. (The old
implementation of this is still in `ui/system/api.cpp`, disabled.)

## Events and frames

The UI system keeps an event queue. Hosts enqueue platform input and then
drive the system through the work-step API:

```c
alia_ui_system_begin_update(ui);
while (alia_ui_work_step(ui) != ALIA_UI_WORK_STEP_IDLE) { }
alia_ui_system_end_update(ui);
```

The state tracking mode (`alia_ui_set_state_tracking`) says how the system
learns about changes to the app state that the UI observes, and thus when a
refresh is issued before input is delivered and before drawing:

- `ALIA_UI_STATE_UNTRACKED` (the default) assumes that the app may change
  state without saying so, so it always refreshes.
- `ALIA_UI_STATE_TRACKED` assumes that the app reports every change that the
  UI doesn't already know about (through `alia_ui_mark_dirty`), so it only
  refreshes when the UI is dirty. Changes that go through Alia (e.g., signal
  writes in actions, timers and system events) already mark the UI dirty.

Note that there's no mode that never refreshes. The system marks the UI dirty
for its own changes (e.g., effects, a new surface size or a loaded font), so
ignoring the flag wouldn't be correct for any app. There's also a single mode
rather than one for each point at which a refresh can happen. A change that
the system doesn't know about can affect which elements exist and where they
are, not just what's drawn, so input needs the same refresh as drawing.

Some guidelines for event processing:

- When multiple events arrive within a frame, they're delivered in sequence,
  with a refresh in between when an event has caused a state change.
- Consecutive pointer moves (e.g., drag updates) within a frame can be
  merged.
- Events queued by component code (or by effects) are delivered within the
  same frame.
- Timers are implemented as scheduled events. Animations request animation
  refreshes. The system tracks whether anything requires another frame
  (`alia_ui_needs_tick`, `alia_ui_next_wake_ns`).

### Asynchronous work within a frame (proposal)

Passes often request asynchronous work whose results the frame would ideally
include: web fonts, images, measurements, and computations that are
expected to finish quickly. The policy is to favor a smooth UI where results
arrive gradually over one that stalls to stay consistent:

- Waiting is only ever an optimization. Anything that depends on pending work
  must have a fallback that's correct to show (e.g., a placeholder, stale
  data, or fallback metrics), and the frame must be able to go out without
  the result.
- Waits are bounded by the frame. Each frame has a deadline, and work that
  finishes within a few milliseconds of slack (something like 5 to 10 ms) can
  still make it into the frame. A frame never waits past its deadline for
  results, so the UI never freezes for more than a frame. (Holding the first
  frame for longer might be worth offering as an opt-in.)
- Completion invalidates only the stage that consumes the result, rather than
  always requiring a refresh:
  - refresh, for results that change structure or component state
  - layout, for results that change measurements (e.g., a font's metrics)
  - output, for results that change what's drawn but not where
  - render, for results that a renderer or engine can use directly (e.g., a
    freshly rasterized glyph or a decoded image), provided the display list
    refers to the resource by handle rather than including its contents - A
    renderer uses whatever is ready when it renders and requests another
    render (not a refresh) if something wasn't.

Within a frame, each stage would check whether work that it consumes is still
pending and whether the deadline leaves room to wait for it, and then either
wait briefly or fall back and move on. Pending work would be registered from
passes with a hint about whether it's worth waiting for, and completions
would wake the host the same way that input and timers do. Before this can
work, two things need to change:

- Building and presenting have to be separate steps. Currently, the platform
  is synchronized inside `build_display_list`, so for the DOM, building a
  display list is the same as presenting it.
- Layout has to be a stage that can be invalidated on its own, which is part
  of the plan to separate layout emission from the refresh pass. This means
  that layout has to own (or keep alive) the inputs that it measures, like
  prepared text blocks, which are currently only rebuilt on refresh because
  layout nodes borrow them.

### Pointer state

The order of operations in the update loop of the previous implementation is a
useful reference for the pointer-related steps that still need to be
reinstated:

1. Refresh if the event queue is empty, and then drain the input queue.
2. Process due timers. (Timer requests made during this cycle are deferred to
   the next one, so that a timer can't loop within a single update.)
3. Resolve layout and update which element is hot (under the pointer).
4. Honor any pending requests to make an element visible (e.g., scrolling it
   into view), which may require another refresh.
5. Refresh again before drawing, if one is needed.
6. Resolve the mouse cursor. If an element has captured the pointer, its cursor
   takes priority over the cursor of the element under the pointer.
7. Update tooltips based on the passage of time.
8. If the element that the pointer is interacting with has changed, deliver
   pointer loss and gain notifications, which may require another refresh.

Pointer capture overrides hit testing for subsequent pointer events, which is
how dragging works. Pointer events should eventually be unified across device
types (mouse, touch, pen), with metadata for the device type, pressure and
tilt.

## Threading

The core is single-threaded. Component code always runs on the thread that
drives the UI system, and the core's data structures aren't safe for
simultaneous access from multiple threads. Synchronization is the application's
responsibility. Background work reports progress and results through the event
queue (see the "Frames and asynchronous work" section of
[roadmap.md](roadmap.md)).

## Errors and exceptions

Component code (and the functions that it applies to signal values) is
assumed not to throw. The core doesn't depend on exceptions for control flow,
so it should be possible to build without them (including on Emscripten,
where they're still enabled for now). In development builds, the C++ API could
make a best-effort attempt to catch and display unexpected exceptions thrown
from component code. The overall error strategy (what's a panic, what's a
returned error, what's an assertion) still needs to be sorted out.

## What reruns when

This is the part of the model that people will ask about first, and it should
eventually be a section of the spec. Currently, every refresh is a full
traversal. The plan is to let refresh passes skip work that can't have
changed.

### Memoized components

The main tool for this is **memoization**. Memoization is a choice made where
a component is invoked (e.g., something like `memoize(ctx, f, args...)`): Alia
skips the call unless something that the component depends on has changed.

A memoized component is always a routing node (see "Routing nodes" in
[ids_and_routing.md](ids_and_routing.md)). Being a routing node is cheap
compared to the rest of what memoization needs, and a memoized component
already needs everything that routing relies on: a block of its own, the
ability to skip its content (including its layout placements) and a way to
be found when something inside it needs attention. Its routing table entry
is also where its dirty bit lives (see "Dirty tracking" below).

#### The contract: declared inputs

A component can only be memoized if it has **no undeclared inputs**. Everything
it reads must come from one of the following:

- **its arguments** - These must be passed as signals (or as values that
  Alia can compare), so that their value IDs can be compared from one
  invocation to the next.
- **its own retained state** - State that the component keeps in the substrate
  (e.g., through `use_state`) counts as a declared input, so a memoized
  component can still be stateful.
- **ambient context** - Values that come from the context, such as spacing,
  styles and the theme, are covered by the context's metrics and paint IDs
  (`alia_context_ids`), which change whenever those values change.

In particular, a memoized component must not reach around its arguments to
read application data through pointers, globals or captured references, since
Alia can't see when that data changes.

Note that posting effects doesn't violate the contract. Since passes are
mutation-free, effects are outputs of a pass, not side effects within it.

#### When a memoized component reruns

During refresh, a memoized component is skipped unless at least one of the
following is true:

- **An argument has changed.** Its value ID differs from the one recorded on
  the previous invocation.
- **Ambient context has changed.** The metrics or paint ID differs from the
  one recorded on the previous invocation.
- **The component is dirty.** Something inside it (its own state, an
  asynchronous result that it requested, a layout assumption that failed, or
  a refresh-level animation) has marked it as needing a refresh. See "Dirty
  tracking" below.

The first two are checked at the call site, by comparing against what was
recorded on the previous invocation. The last one is a bit in the
component's routing table entry.

When a memoized component reruns, all of its code runs, including the parts
that didn't change. Content within it that should be skipped independently
has to be memoized separately. (Going further, by invoking a changed
component without running its ancestors' code, is what "Direct invocation"
below is about.)

Events that target an element within a memoized component are still
delivered to it, by routing through it.

#### Requirements and caching

A memoized component must emit a single top-level layout node. That lets its
layout be cached and reused. The cache would hold the input IDs used for
change tracking, the layout specification of the component's subtree, and
the resolved requirements and geometry. Layout can be recomputed from the
cached specification if something outside the component changes, and caches
can be discarded in bulk to reduce memory usage. If the component made layout
assumptions, they're checked again as part of that, and a failed one marks
the component as dirty (see "Layout assumptions" in [layout.md](layout.md)).

Skipping a memoized component in passes after refresh also means skipping its
layout placements. See "Skipping and placement structure" in
[layout.md](layout.md).

A memoized component also can't be invoked directly within a key scope (i.e.,
between a key table's scope and its keyed blocks). Key tables infer that a
keyed block is gone from the fact that a refresh pass didn't visit it, so
skipping a keyed block that way would destroy (or deactivate) it. Memoizing a
component that contains the whole table, or memoizing within a keyed block,
is fine. See "Memoization and key scopes" in [substrate.md](substrate.md).

#### Terminology

These were previously called "pure components" (in the legacy design and in
earlier versions of these documents). "Pure" was dropped because it's only
accurate under a specific model (in which retained state and ambient context
count as inputs and effects count as outputs), so readers would have to accept
that model before the term means the right thing. In particular, it suggests
that a component can't be stateful. "Memoized" states the behavior directly.

### Dirty tracking

Status: proposal. Currently, there's only a single, system-wide dirty flag
(`alia_kernel_mark_dirty`), which is set whenever state changes or effects
run, and which simply causes a full refresh. (There's also a half-ported
remnant of the legacy design in `kernel/flow/traversal.h`: a tree of
`component_container` objects with parent links and dirty bits, which isn't
used.)

The legacy design had the right shape: parent-linked records at the points
where traversal can skip, with marks that propagate toward the root. The
routing table provides that structure without the need for a separate tree:

- **Each routing table entry has a dirty bit.** (It may also have an
  "animating" bit, which works like a dirty bit that stays set on every frame
  until the animation ends.)
- **A mark names a routing node by route ID and instance ID.** The entry
  records the instance ID of its routing node, so a mark whose instance ID
  doesn't match is stale (the node is gone) and is dropped. Otherwise, the
  mark sets the dirty bit of that entry and its ancestors, following parent
  links until it reaches an entry that's already dirty.
- **Refresh descends through dirty entries.** A memoized component is only
  skipped if its entry isn't dirty (and its inputs haven't changed). Its bit
  is cleared when it's entered. Routing nodes that aren't memoized (e.g.,
  keyed blocks) never skip during refresh, so their bits just mark the path
  to what changed.

Anything that may need to mark something dirty records the route ID and
instance ID of its enclosing routing node when it's created (i.e., during a
refresh pass, when the traversal knows the current routing node):

- **state changes** - A state object records its enclosing route, and writing
  to it (in an effect) marks that route.
- **asynchronous results** - A request records the route of the component
  that made it, and its result marks that route when it arrives.
- **failed layout assumptions** - An assumption node records its component's
  route when it's emitted, and marks it if the assumption fails.
- **refresh-level animation** - The component sets its "animating" bit.
- **external application state** - There's no route. A system-wide flag causes
  the root to be rerun, and memoized components below it are still skipped if
  their inputs haven't changed. (See "External state changes" below.)

Some consequences:

- This replaces an earlier idea of building a trie of the routes of pending
  asynchronous results for each refresh pass. Marking dirty bits when the
  results arrive does the same job without a per-refresh structure.
- Marks on inactive content are kept until the content is reactivated, at
  which point it's refreshed. (Routing table entries survive deactivation.)
- Marks on content that has been destroyed are dropped by the instance ID
  check, which is safe, since there's nothing left to refresh.
- Setting a dirty bit outside of a pass (in an effect or during layout
  resolution) doesn't break the mutation-free rule, since the routing table is
  Alia's own bookkeeping.

### Direct invocation (to investigate)

Direct invocation of demarcated subcomponents (see [roadmap.md](roadmap.md))
would invoke a component without running its ancestors' code, e.g., to
deliver an event to it or to refresh it when only it is dirty. It relies on
the same declared-inputs contract as memoization, since the component has to
be able to run without anything that its ancestors would have provided. It
also needs a way to reconstruct the context that the component would have
been invoked with, and to start at the right place in the layout placements.

The consequences aren't well understood yet. It's a separate mechanism from
memoization and shouldn't share the name. It may turn out to be its own kind
of routing node.

### External state changes

External state is only observed during refresh, so a formalization of
external state change notifications is needed to decide when refresh is
actually necessary. Some ideas:

- Actions that call back into the application could indicate an external
  state change, whereas changes to internally managed state (e.g.,
  `use_state`) wouldn't.
- Applications could mark routing nodes as dirty directly, to report relevant
  state changes at a fine granularity.

## Open questions

- What is the true pass structure? Specifically:
  - When is a refresh needed?
  - Should refresh always emit layout? (The roadmap plans to separate layout
    emission from refresh.)
  - When is layout resolution needed, and can multiple layout resolutions per
    frame be avoided?
  - What should the output pass API look like, who is responsible for the
    refresh before it, and when does the host take over drawing?
- Should the host drive passes itself? Two options were sketched. In the first,
  the application drives dispatch:

  ```c
  frame = alia_ui_begin_frame(ui_system, ...);
  alia_ui_push_event(ui_system, ...);
  alia_ui_begin_dispatch(frame);
  while (alia_ui_needs_pass(frame))
  {
      pass = alia_ui_next_pass(frame);
      ctx = alia_ui_begin_pass(pass);
      app_ui(ctx, ...);
      alia_end_pass(ctx);
  }
  alia_ui_end_dispatch(frame);
  alia_end_frame(ui_system);
  ```

  In the second, Alia drives dispatch through a callback
  (`alia_dispatch_frame(ui_system, app_ui_fn, app_ui_userdata)`). The current
  work-step API is a middle ground. The first option matters for languages
  where calling back into application code from the core is awkward.
- Is changing internal state during a refresh pass allowed, as long as the
  pass is marked as incomplete?
- How should events bubble, if at all?
- Should the C ABI offer a direct `alia_is_refresh_event` check, and how much
  can context access be inlined in general?
