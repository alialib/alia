# Resolved Styles

Status: implemented, except for the C++ API's form of the resolved style
parameter. [style_model.md](style_model.md) proposes replacing it, with a
central store in place of a cache table for each palette scope.

A widget's style (color programs plus geometry) is resolved into plain colors
once for each environment and cached, rather than evaluated on every draw.
The code is in `alia/abi/ui/old_styling/paint.h` (resolved types),
`style_catalog.h` (slots, resolvers, overrides) and
`core/src/alia/ui/old_styling/style_catalog.cpp`. It builds on palette scopes
in [style_environment.md](style_environment.md).

## Decisions

- **Every style type has a resolved twin** with each color program replaced
  by its result. A responsive color resolves to one color per interaction
  state (rest, hovered, active and disabled), picked with the same precedence
  as the program. This is because the set of states is small and fixed.
- **A resolved style is self-contained.** It includes geometry, and widgets
  read it for layout as well as drawing. Otherwise, the escape hatch would
  need two objects.
- **Geometry stays in logical pixels.** The geometry scale can change within a
  pass, so caching device pixels would mean clearing the cache within a pass.
- **Each slot has a resolver** next to its generator. That's what lets the
  context fill a cache entry without knowing the widget.
- **One environment serial number per palette scope (and per override)**
  stands for everything that resolution reads. Every cache compares only that
  number. Serial numbers come from the UI system's global counter, because
  hashes and per-site counters can collide and composed IDs grow with nesting.
  They're 64 bits so that wrapping never needs thought.
- **The palette serial number stays separate.** Derived palettes compare it,
  since elevation doesn't depend on the vars. Everything else compares the
  environment serial number.
- **Each palette scope has its own cache table**, and popping a scope
  reactivates the parent's table untouched. A single table that's cleared on
  each push would thrash when content alternates between scopes. The root
  table lives in the style catalog, and pushed tables live in the push site's
  substrate record.
- **Tables are filled lazily**, with a 64-bit mask of resolved slots. A table
  is cleared when it becomes active under a different environment serial
  number. A lookup that hits is one bit test.
- **Table storage comes from the styles pool** and is allocated on the first
  resolution. The record's cleanup frees it at every level, including
  deactivation, so inactive content doesn't hold resolved styles.
- **Derived palettes stay inline in their substrate record**, since they're
  needed on every pass and have a fixed size.
- **Styles and defaults are const once published.** Overrides go through
  `alia_style_override_use`/`_push`/`_pop`, and defaults are replaced with
  `alia_style_set_default`. That's because the cache can't see writes in
  place.
- **Overrides are part of the environment.** An override takes an environment
  serial number (keyed on the parent's, the slot and a value ID for the style)
  and caches its one resolution in its own record. Nested palette pushes then
  handle it without knowing about it.
- **An override's record is fetched separately from the push**, so the push
  can be skipped on some passes without putting the content in a conditional
  block (which would reset the content's state).
- **The style's ID is an ordinary value ID.** It's only compared at the same
  site and under the same parent environment, so a constant delta can use a
  constant ID.
- **Every widget takes an optional resolved style** (last parameter, NULL for
  the active one). That's the escape hatch, since plain data can come from
  anywhere. A custom style built from programs caches its own resolution in
  the substrate, keyed on `alia_style_environment_active_serial` and whatever
  it was built from.

## Contracts

- Root changes (`alia_ui_set_palette`, `alia_ui_set_style_var`,
  `alia_style_set_default` and regenerating defaults) happen between passes.
  Each one that actually changes something takes a new root environment serial
  number.
- Since the environment can't change within a frame, all serial number checks
  and table activations are valid on any pass.
- A resolved style that's passed to a scroll view must stay valid until the
  scroll view ends.
- A slot without a resolver can't be requested in resolved form (it asserts).

## Rejected

- **Resolving while drawing** (the old way) repeated almost all the work, and
  the planned OKHSL ops (gamut cusp searches) would make that costly.
- **Entry pointers in the table**, so that an override could point an entry at
  its own resolution, were dropped in favor of override records.
- **Overwriting the table's entry for the duration of an override** would cost
  two copies per pass and would move pointers that were already handed out.
- **Caching derived styles' steps per site** costs about 1.3 KB per site and
  saves only a linear recipe. Profiling could revive it.
- **Palette pushes resetting overrides** (so that only whole style sheets
  survive) would silently drop variants inside elevated panels and tie styles
  to palettes.
- **Caller-supplied resolutions on overrides** only applied in one scope and
  saved nothing once overrides were cached.
- **Style serial numbers and recipe hashes as override keys** were replaced
  by value IDs, which are site-local change keys, not global identities.

## Open questions

- Should resolvers be required for third-party slots? (Generating the
  resolved struct from a declaration would make the question moot. See
  "Components" in [style_model.md](style_model.md).)
- The mask of resolved slots is 64 bits, which caps the built-in and
  third-party slots together at 64 (`ALIA_STYLE_SLOT_MAX`). A complete
  component set would exceed that.
- Serial numbers come from a counter, so they can't key resolutions that are
  baked ahead of time (see "Baking" in [style_model.md](style_model.md)).
- What's the C++ form of the resolved style parameter (e.g., a named
  argument, per [cpp_api.md](cpp_api.md))?
- Should a single C call push a button variant (e.g.,
  `alia_button_variant_push`) if C callers need one?
- Some vars have different light and dark defaults. For now, each var has a
  value for each mode, and the palette's lightness mode selects one (see
  "Style vars" in [style_environment.md](style_environment.md)), so a pushed
  palette of the opposite mode is resolved correctly. The direction is still
  to replace these vars with ones that don't depend on the mode (see
  "Formulas that don't depend on the mode" in [styling.md](styling.md)). Either
  way, the cache is unaffected, since the selected values follow the palette,
  which the cache is already keyed on.
- A palette push should eventually push a paint ID (see "Context IDs" in
  [style_environment.md](style_environment.md)). The environment serial number
  is the natural thing for it to reflect.
