# Animation

Status: partially implemented. The decisions below are implemented in
`alia/abi/kernel/animation.h`, except that no layout changes are animated
yet. The items under "Proposals" and "Planned work" aren't implemented.

This covers how components animate values and the planned generalizations of
the animation system. Terms are in [glossary.md](glossary.md).

## Decisions

- **Components opt in explicitly.** Each animated component keeps a few bits
  of component-local state (an `alia_bitref`) recording whether it has an
  active animation, so it only queries animation state while one is running.
- **Active animation state lives in side tables** (one for transitions, one
  for flares), keyed by an animation ID derived from the address of the
  component's bits. An entry is removed when its owner queries it after the
  animation ends.
- **Animations are computed wherever they're queried** (typically the output
  pass), and querying an active animation requests another frame. The request
  (`alia_timing_request_animation_refresh`) marks the whole UI dirty, whichever
  pass it's made in, so every frame of an animation runs a refresh, layout
  resolution and an output pass. (See "Proposals" for reducing that.)
- **Transitions follow cubic Bezier curves** (`alia_animated_transition`),
  with interpolators for floats and colors. Flares are short-lived events that
  fire and fade. Smoothers (`alia_float_smoother`) animate continuous values
  without a side table, since the component stores all their state.
- **A transition that's reversed partway through continues from its current
  value**, resuming the same curve at the time where it gives that value. So
  going back only takes as long as it took to get there if the curve is
  symmetric. A curve that has overshot its end resumes from the end.
- **A transition with no duration takes effect on the pass that sees the
  change**, without requesting another frame.
- **Animating layout changes isn't a feature of the layout engine**, since
  layout is frame-local and always resolves to the final layout. Movement is
  either visual-only (drawn at an interpolated box in the output pass) or
  layout-affecting (refresh-level animation of a layout input). See
  "Animating layout changes" in [layout.md](layout.md).

## Known bugs

- **A component can inherit another's flares.** Animation IDs are addresses,
  entries for components that are destroyed in the middle of an animation are
  never removed, and firing a flare appends to whatever group is already
  under its ID. So a component that's allocated at the address of one that
  was destroyed mid-flare starts with the leftover flares (which only show if
  they haven't expired yet). Transitions aren't affected, since starting one
  overwrites its entry. Otherwise, the stale entries just leak. Keying
  entries by instance ID (which is never reused) and a part number fixes
  this, and it lets the deactivation log drive purging.

## Proposals

Direction agreed. To design. These are the animation system's part of
"Minimal redraw" in [display_lists.md](display_lists.md), which lists what a
frame costs when little changes.

### Output-level animations request output, not a refresh

- **An animation that's queried during an output pass only affects drawing**,
  so its request would mark the output as stale and leave the UI clean. The
  next frame then builds a display list without a refresh or layout
  resolution. Most of the built-in animations are like this (the toggle
  switch, the radio button, the node expander and click flares).
- **An animation that's queried during refresh still requests a refresh**
  (e.g., the collapsible's expansion, which feeds layout). With dirty
  tracking, it sets the animating bit of its routing entry (see "Dirty
  tracking" in [passes_and_effects.md](passes_and_effects.md)).
- **This only helps under `TRACKED` state tracking**, since `UNTRACKED`
  refreshes every frame anyway.

### Animations evaluated at render time

- **A query would be able to return the rest of its trajectory instead of its
  current value**, for the component to hand to the display list (see "Values
  that vary with time" in [display_lists.md](display_lists.md)). For a
  transition, that's what its table entry already holds (the end time and the
  direction) along with the curve, the duration and the two values. The side
  tables and the handling of reversals don't change.
- **The component doesn't run again while the animation plays, or when it
  ends.** The description is complete, and it evaluates to its end value from
  then on. The component's bits and its table entry are cleaned up the next
  time that the component runs for another reason.
- **Both forms are kept**, which replaces "computed wherever they're queried"
  as the contract. A value that only goes into a draw command is handed over.
  A value that feeds computation or layout is queried, and it costs passes as
  it does now.
- **Periodic values need no table entry**, since they depend on the time
  alone (the rotation of a spinner, a shader's time input). Nothing provides
  one today. A spinner would be built on `alia_animation_tick_count`, which
  marks the UI dirty every frame.
- **The interpolators and curves become part of the display list format**
  rather than code that the component calls. They have to be few and fixed
  (floats, colors, cubic Bezier curves and steps), and they have to agree with
  CSS on DOM surfaces. `alia_unit_cubic_bezier` is already CSS's
  `cubic-bezier()`, and a transition that's reversed partway through
  corresponds to a negative delay.
- **Custom animation types** (under "Planned work") **can't be evaluated at
  render time** unless they reduce to the fixed forms, so they stay queried.
- **Smoothers stay queried**, since their targets change from outside.

## Planned work

Remaining work and possible generalizations, for when they're needed:

- **Purging tables** - Entries for components destroyed mid-animation are
  never removed, since their owners never query them again. (Entries for
  deactivated components linger until reactivation.) Tables should be purged
  (e.g., during idle time or through the deactivation log), and could be
  compacted.
- **Stable animation IDs** - Animation IDs should be derived from instance IDs
  (see "Known bugs"), or from shared IDs supplied by the application, rather
  than addresses. That makes them stable across reallocation and usable
  across components (see "Moves between containers" below).
- **Generic entries** - Entries could share a generic header (start time,
  duration, expiration), and components could keep a pointer to their own
  entry.
- **Custom animation types** - Custom types could supply their own payload and
  update function, so the system doesn't prescribe interpolation.
- **Memory** - The side tables are `std::unordered_map`s and should use the
  memory system instead.

## Open questions

Open problems in animating layout changes:

- **Coordinate frames** - Boxes are relative to their parents, so if a parent
  and a child both move, comparing the child's local boxes misses (or
  compounds) the parent's motion. Comparing in surface space fixes that, but
  then nested animations would fight each other.
- **Moves between containers** - An item moving to another container (or a
  "shared element" transition) needs its previous box found under an identity
  that outlives its source block, which suggests a side table keyed by an
  application-supplied ID.
- **Exit animations** - Removed content has to stay drawable while it
  animates out. Keeping its block alive (see "External retention" in
  [substrate.md](substrate.md)) isn't enough when the item's data is gone,
  since its component can't run without it. The likely direction is to keep
  the content's last display list fragment and draw that under a transform or
  opacity scope (see "Retained fragments" and "Transform and opacity scopes"
  in [display_lists.md](display_lists.md)). The same scopes would let
  visual-only movement apply to a whole subtree, instead of each component
  offsetting its own drawing.
