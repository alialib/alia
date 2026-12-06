# Animation

Status: partially implemented. The decisions below are implemented in
`alia/abi/kernel/animation.h`, except that no layout changes are animated
yet. The items under "Planned work" aren't implemented.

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
  pass), and querying an active animation requests another frame.
- **Transitions follow cubic Bezier curves** (`alia_animated_transition`),
  with interpolators for floats and colors. Flares are short-lived events that
  fire and fade. Smoothers (`alia_float_smoother`) animate continuous values
  without a side table, since the component stores all their state.
- **Animating layout changes isn't a feature of the layout engine**, since
  layout is frame-local and always resolves to the final layout. Movement is
  either visual-only (drawn at an interpolated box in the output pass) or
  layout-affecting (refresh-level animation of a layout input). See
  "Animating layout changes" in [layout.md](layout.md).

## Planned work

Remaining work and possible generalizations, for when they're needed:

- **Purging tables** - Entries for components destroyed mid-animation are
  never removed, since their owners never query them again. (Entries for
  deactivated components linger until reactivation.) Tables should be purged
  (e.g., during idle time or through the deactivation log), and could be
  compacted.
- **Stable animation IDs** - Animation IDs could be derived from element IDs
  (or shared IDs supplied by the application) rather than addresses, making them
  stable across reallocation and usable across components (see "Moves between
  containers" below).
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
- **Exit animations** - Removed content has to stay alive and drawable while
  it animates out. See "Planned work" in [substrate.md](substrate.md).
