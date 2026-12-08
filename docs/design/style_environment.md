# The Style Environment

Status: implemented, except for a setter of its own for the seeds and the C++
API (see "Open questions").

The style environment (`alia_style_environment`) holds the palette (OKLCH
colors that color programs sample), the style vars (scalars that programs
read) and the style seeds (generation-time geometry inputs). This covers
setting it for the whole UI between passes and pushing palettes for part of a
UI within a pass. Root setters are in `alia/abi/ui/system/api.h`, and palette
pushes are in `alia/abi/ui/styling/context_api.h`. Caching resolved styles on
top of this is in [resolved_styles.md](resolved_styles.md), and the goals of
the style system as a whole are in [styling.md](styling.md).

## Decisions

### Root setters

- **The system's environment is read-only from outside, and each field has
  its own setter** (`alia_ui_set_palette` and `alia_ui_set_style_var`). Each
  setter compares the new value with the old one and does exactly the
  invalidation its field needs, so callers don't need to know the rules.
  There's no whole-environment setter, since changing one var shouldn't copy
  and compare about 1 KB.
- **Setters mark the UI dirty** (as well as taking new serial numbers and
  bumping the paint revision). In either state tracking mode, the update loop
  then refreshes before the next input event or draw, so no pass runs against
  the old environment. A setter never runs a refresh itself. Environment
  changes are rare (e.g., switching themes), so the extra refresh doesn't
  matter.
- **Setters assert that no pass is running.** Changes from inside the UI go
  through effects. In C++, actions and signal writes already run after the
  pass.
- **The palette update pattern is copy, modify and set.** Palette generation
  only writes the core slots, so starting from a copy preserves the app's
  slots.
- **`alia_style_generate_defaults` still doubles as the seed setter.** It
  should eventually only regenerate the defaults from the current seeds (e.g.,
  after registering a style slot), with seeds set through their own setter
  (tracked in the roadmap).

### The initial environment

- **The system starts with the default palette in dark mode**
  (`alia_palette_generate` with a null recipe), generated in
  `alia_ui_system_init`. The core already generates the default styles there,
  and they hold color programs, which resolve to nothing visible against an
  empty palette. An application that never sets a palette still gets a usable
  UI.
- **The mode is a fixed choice**, since the core can't see the system's
  light/dark preference. Following that preference is the platform's job
  (tracked in the roadmap).

### Scoped palettes

- **A palette is pushed and popped like other ambient style values**, cheaply
  enough for every elevated panel. A push doesn't copy the palette. It swaps a
  pointer and re-resolves the text and focus colors. The palette must stay
  valid until the pop.
- **The palette is held apart from the rest of the environment.** The style
  context holds the active palette and its serial number, and the context's
  environment is const and only supplies the vars and seeds. Color programs
  resolve against a palette and the vars. That way, a push doesn't copy the
  environment, and a derived palette doesn't carry vars that could go stale.
- **Each palette that's made active has a serial number** (`uint64_t`) from a
  single counter in the UI system. New numbers come from
  `alia_ui_set_palette` (on a real change) and from recomputing a derived
  palette. Checking for a change is then one integer comparison, and it only
  becomes an ID view where it feeds general change detection.
- **`alia_palette_push` uses a substrate record**, which holds the scope's
  environment serial number and resolved styles (see
  [resolved_styles.md](resolved_styles.md)). The usual substrate rules apply
  to it.

### Derived palettes

- **A derived palette (e.g., an elevated one) is cached inline in the
  substrate.** Storage comes from the ordinary `use` functions, and the caller
  does its own comparison of plain values (base serial number and derivation
  parameters). No palette-specific caching machinery is needed.
  `alia_palette_push_elevated(ctx, delta_l)` packages this. It costs about 768
  bytes per scope.
- **The check only runs on refresh passes**, because the active palette is
  observed state and refresh is the pass that observes state. This matches the
  rule for substrate lifecycle decisions ([substrate.md](substrate.md)), and
  new serial numbers are only taken during refreshes. The one exception is a
  palette that has never been computed, which is computed on any pass, since
  pushing uninitialized colors would be worse.
- **Recomputing during a refresh doesn't violate the rule about changing
  internal state during a refresh**, since nothing earlier in the pass can
  have observed the palette before the push that exposes it.
- **`alia_is_refresh_pass` is a single load** of a flag that the dispatcher
  caches in the kernel context. Debug builds check it against the event's
  category.
- **Inverse sections and theme previews follow the same pattern** with their
  own derivations. `alia_palette_lightness_mode(alia_palette_active(ctx))` is
  the hook for per-element CSS `color-scheme` on DOM surfaces.

## Contracts

| Field   | Read by | A change requires |
| ------- | ------- | ----------------- |
| palette | color programs (through resolved styles), the text and focus colors at pass start, derived palettes, the shell's foundation underlay | a new palette serial number, a new environment serial number, a new paint revision and a dirty mark |
| vars    | color programs | a new environment serial number, a new paint revision and a dirty mark |
| seeds   | style generators (through the defaults), spacing and the focus ring at pass start | regenerating the defaults, a new environment serial number, a new metrics revision and a dirty mark |

- Style defaults hold color programs, not colors, so a palette change takes
  effect without regenerating them. That's what makes a scoped palette cheap.
- Derived palettes depend on palette changes being followed by a refresh.
  Otherwise, a later pass could push a palette derived from the old one.
- A palette push re-resolves the text color to the new palette's TEXT slot,
  which overrides an explicit text color from an enclosing scope.

## Rejected

- **Leaving the default palette to the shell** would leave anything that uses
  the core without the shell (e.g., an embedding or a test) with an empty
  palette until it generates one.
- **Writing into the environment directly and calling
  `alia_ui_paint_changed`** (the old way) let writes happen during passes
  (mixing two palettes in one pass), let scoped overrides mutate the root
  (visible to everything, and left elevated on an early exit), and made each
  call site get the invalidation rules right on its own.
- **A revision counter local to each derived palette** can collide: after
  `if (x) push(A) else push(B)`, shared content can see both as "revision 1".
- **Composing an ID from the parent and the derivation parameters** is safe,
  but it grows with nesting.
- **Keying caches on the context's paint ID** would recompute for unrelated
  reasons (e.g., text color pushes).

## Open questions

- **Scoped vars and seeds.** Vars could be pushed like the palette, since they
  only affect color programs. Seeds can't be scoped cheaply, because they feed
  the defaults and metrics. Nothing needs either yet.
- **Explicit text colors under a palette push.** Overriding them seems right
  for inverse sections. The alternative is recording the text color as a
  palette slot rather than a resolved color.
- **Context IDs.** No ambient push (fonts, text colors, spacing or palettes)
  feeds the context's paint or metrics IDs yet. Memoized components will need
  them to. A palette push would reflect its environment serial number.
- **A generic keyed cache.** The derived palette pattern (storage from `use`,
  a comparison on refresh, recomputation on change) may recur. If it does, a
  generic utility could help, especially for composite keys.
- **The C++ API.** Neither root changes nor scoped palettes have a C++ form
  yet. The sandboxes' `with_elevated_palette` (in `sandboxes/common/panel.h`)
  is a stand-in. Options for root changes include a plain function called from
  actions, a `set_style_environment` action, or a palette that follows a
  signal and is applied after any pass in which its value ID changes.
