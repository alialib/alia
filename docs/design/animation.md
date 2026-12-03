# Animation

This document describes how components animate values and the planned
generalizations of the animation system. Terms are defined in
[glossary.md](glossary.md).

Status: partially implemented. The system described under "Current design" is
implemented in `alia/abi/kernel/animation.h`. The items under "Planned work"
are not.

## Current design

- Components opt in explicitly. Each animated component keeps a few bits of
  component-local state (an `alia_bitref`) that record whether it has an
  active animation, so it only queries animation state when one is running.
- Active animation state lives in side tables (one for transitions and one for
  flares) keyed by an animation ID, which is derived from the address of the
  component's bits. An entry is removed when its owner queries it after the
  animation ends.
- Animations are computed wherever they're queried, which is typically the
  output pass, and querying an active animation requests another frame.
- Transitions follow cubic Bezier curves (`alia_animated_transition`), and
  there are interpolators for floats and colors. Flares are short-lived
  events that fire and fade. Smoothers (`alia_float_smoother`) animate
  continuous values without a side table, since their state is stored
  entirely by the component.

## Planned work

These are remaining work and possible generalizations, for when they're
needed:

- **Purging tables** - Entries for components that are destroyed in the
  middle of an animation are never removed, since their owners never query
  them again. (Entries for deactivated components linger until the components
  are reactivated.) Tables should be purged (e.g., during idle time, or
  through the deactivation log), and could be compacted as well.
- **Stable animation IDs** - Animation IDs could be derived from element IDs
  (or shared IDs supplied by the application) rather than from addresses,
  which would make them stable across reallocation and usable across
  components (see "Moves between containers" below).
- **Generic entries** - Table entries could share a generic header (start
  time, duration, expiration), and components could keep a pointer to their
  own entry.
- **Custom animation types** - Custom animation types could supply their own
  payload and update function, so that the animation system doesn't
  prescribe interpolation.
- **Memory** - The side tables are `std::unordered_map`s and should be
  replaced with something that uses the memory system.

## Animating layout changes

Animating layout changes isn't a feature of the layout engine. Movement is
either visual-only (drawn at an interpolated box in the output pass) or
layout-affecting (refresh-level animation of an input to layout). See
"Animating layout changes" in [layout.md](layout.md). Open problems:

- **Coordinate frames** - Boxes are relative to their parents, so if a
  parent and a child both move, comparing the child's local boxes misses (or
  compounds) the parent's motion. Comparing in surface space fixes that, but
  then nested animations would fight each other.
- **Moves between containers** - An item that moves from one container to
  another (or a "shared element" transition) needs its previous box to be
  found under an identity that outlives its source block, which suggests a
  side table keyed by an application-supplied ID.
- **Exit animations** - Content that has been removed has to stay alive and
  drawable while it animates out. See "External retention" in
  [substrate.md](substrate.md).
