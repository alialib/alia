# The Style Environment

Status: partially implemented. This covers how the style environment (palette,
style vars and style seeds) is set for a whole UI and overridden for part of
one. Scoped palettes (palette serials, separating the palette from the rest of
the environment, and caching derived palettes in the substrate and updating
them only on refresh passes) are implemented as described below. So are root
setters for the palette and the vars. Seeds still go through
`alia_style_generate_defaults`. The C++ API is deliberately left for later.

## Background

`alia_style_environment` holds three things:

- **the palette** - the OKLCH colors that color programs sample (LOAD_COLOR)
- **style vars** - the named scalars that color programs read (LOAD_VAR)
- **style seeds** - generation-time geometry inputs (spacing, scale,
  roundness and outline width)

The UI system owns a single environment. At the start of each pass, dispatch
resolves the context's text and focus colors from the root palette, applies
the seeds to the context (spacing and the focus ring), and points
`alia_ctx_style(ctx)->environment` at the environment.

Before the changes described here, there was no API for changing the
environment other than seeds (which go through `alia_style_generate_defaults`).
Instead, code wrote into it directly, either through
`alia_ui_style_environment(ui)` or by reaching into `ui->styling.environment`,
and then called `alia_ui_paint_changed`. That led to the following problems:

- **Writes happened during passes.** The surfaces lab and the shaders sandbox
  regenerated the palette from a dirty flag at the top of the controller, and
  the widgets sandbox did the same from `theme_dirty`. By then, dispatch had
  already resolved the text and focus colors from the old palette, so the pass
  mixed the two. This breaks the rule that passes are mutation-free (see
  [passes_and_effects.md](passes_and_effects.md)), and it's the reason for the
  comment in the surfaces lab about style defaults only being safe to
  regenerate while the system is idle.
- **Scoped overrides mutated the root.** `with_elevated_palette` in the
  widgets sandbox wrote an elevated palette through the context's environment
  pointer, ran its content, and then restored the original. Everything that
  held the environment pointer saw the elevated palette in the meantime, the
  text and focus colors weren't re-resolved, and an early exit would have left
  it elevated.
- **Callers had to know the invalidation rules.** Palette and var changes only
  need a repaint. Seed changes need the style defaults to be regenerated and
  the metrics revision to be bumped (since they also feed spacing and the
  focus ring). Each call site got this right or wrong on its own.

## What depends on what

| Field   | Read by                                                                                          | A change requires                                         |
| ------- | ------------------------------------------------------------------------------------------------ | --------------------------------------------------------- |
| palette | color programs (resolved at draw time), the text and focus colors at pass start, palettes derived from it (e.g., elevated ones), the shell's foundation underlay | a new palette serial, a new paint revision and marking the UI dirty |
| vars    | color programs                                                                                   | a new paint revision and marking the UI dirty             |
| seeds   | style generators (via the style defaults), spacing and the focus ring at pass start             | regenerating the style defaults, a new metrics revision and marking the UI dirty |

Note that the style defaults hold color *programs*, not resolved colors, so a
palette change takes effect without regenerating them. This is what makes a
scoped palette cheap.

`alia_ui_paint_changed` only bumped the paint revision, which led to a new
display list but not to a refresh. The setters also mark the UI dirty. (A
setter doesn't run a refresh itself. It can't be called during a pass, and running passes is the update
loop's job.) In either state tracking mode (see `alia_ui_set_state_tracking`),
the update loop then refreshes before it delivers the next input event and
before it draws, so no other pass runs against the old environment. This
matters because refresh observes the environment (it resolves the text and
focus colors at pass start), and palettes derived from the active one are only
updated on refresh passes (see "Scoped palettes" below). A palette change that
wasn't followed by a refresh would leave them stale in the passes that follow.
Environment changes are rare (e.g., switching themes), so the extra refresh
doesn't matter.

## Design

There are two separate needs:

1. replacing the environment for the whole UI, which happens between passes
2. overriding the palette for part of the UI (elevated panels, inverse
   sections, previews of other themes), which happens within a pass

### Setting the root environment

The system's environment is read-only from the outside, and each field that
can change has its own setter (in `alia/abi/ui/system/api.h`):

```c
// Get the style environment of `ui`.
alia_style_environment const*
alia_ui_style_environment(alia_ui_system const* ui);

// Set the root palette of `ui` to a copy of `palette`. If this changes it, the
// root palette gets a new serial, the next pass sees a new paint ID, and `ui`
// is marked dirty (so that it's refreshed before the next input event or
// draw). This must not be called during a pass.
void
alia_ui_set_palette(alia_ui_system* ui, alia_palette const* palette);

// Set style var `index` of `ui` to `value`. If this changes it, the next pass
// sees a new paint ID, and `ui` is marked dirty. This must not be called
// during a pass.
void
alia_ui_set_style_var(alia_ui_system* ui, uint8_t index, float value);
```

Each setter compares the new value with the old one, so setting a value that
hasn't changed costs nothing, and callers don't need to know the invalidation
rules. The usual pattern for the palette is copy, modify and set. Note that
palette generation only writes the core slots, so starting from a copy of the
current palette preserves the app's slots:

```c
alia_palette palette = alia_ui_style_environment(ui)->palette;
alia_palette_generate(&palette, &recipe, ALIA_UI_DARK_MODE);
alia_ui_set_palette(ui, &palette);
```

Separate setters were chosen over a single setter for the whole environment
because each one does exactly the invalidation its field needs, and a change
to one var doesn't have to copy and compare the whole environment.
`alia_ui_paint_changed` and `alia_ui_metrics_changed` are gone, since the
setters (and `alia_style_generate_defaults`) do their own invalidation.

`alia_style_generate_defaults(ui, seeds)` still doubles as the seed setter.
Eventually, it should only regenerate the defaults from the current seeds
(e.g., after registering a style slot), and setting seeds should go through a
setter of its own.

The setters assert that no pass is running (the UI system sets a flag while
the controller runs), so changes from inside the UI go through effects. In C++, actions (including `callback`) and signal writes
already run after the pass, so this needs no new machinery. The shape of a C++
wrapper is left for later (see "Open questions").

### Scoped palettes

Within a pass, a palette is pushed and popped like the other ambient style
values (fonts, text colors and spacing). This is meant to be cheap enough to
use for every elevated panel, so it's designed around two goals: pushing a
palette shouldn't copy it, and a derived palette (e.g., an elevated one)
shouldn't be recomputed on every pass.

#### Palette serials

Each palette that's made active gets a **serial**, a `uint64_t` that
identifies its contents. Serials come from a single counter in the UI system,
so two different palettes never share one, no matter where they were made.
Anything that produces a new palette takes the next serial:

- `alia_ui_set_palette`, when the palette actually changes
- a derived palette, when it's recomputed (see "Derived palettes" below)

A serial is just a number, so checking whether the active palette has changed
is a single comparison. It only becomes an `alia_id_view` (e.g.,
`alia_id_view_make_u64(serial)`) where it feeds general change detection,
like the context's paint ID.

The alternatives were rejected for the following reasons:

- A revision counter that's local to each derived palette can collide. If
  `if (x) push(A) else push(B)` is followed by shared content, A and B can
  both be "revision 1" as far as that content is concerned.
- Composing an ID from the parent palette's ID and the parameters of the
  derivation is safe, but it grows with each level of nesting.
- The context's paint ID changes for reasons unrelated to the palette (e.g.,
  text color pushes, once they feed it), so caches that were keyed on it would
  recompute more often than necessary.

#### Separating the palette from the environment

Color programs used to resolve against a whole `alia_style_environment`
(palette, vars and seeds). Now the palette is held separately from the rest of
the environment, and color programs resolve against a palette and the vars:

```c
alia_srgba8
alia_color_program_resolve(
    alia_palette const* palette,
    float const* vars,
    alia_color_program_step const* steps,
    alia_color_program_ref ref);
```

The style context holds the active palette and its serial alongside the
environment (which becomes const and only supplies the vars and seeds):

```c
    // active palette and its serial
    alia_palette const* palette;
    uint64_t palette_serial;
    // style environment for this pass - Note that its palette is the root
    // palette, which isn't necessarily the active one.
    alia_style_environment const* environment;
```

This lets a push swap a pointer instead of copying the environment (about 1
KB, most of which is the palette), and it means that a derived palette doesn't
carry its own copy of the vars, which would go stale when the root vars
changed. The cost is changing every call site that resolves against an
environment. Most of those have a context, so they use
`alia_color_program_resolve_active` and
`alia_responsive_color_program_resolve_active` (in
`alia/abi/ui/styling/context_api.h`), which resolve against the active palette
and the environment's vars. (For the same reason, `alia_style_overlay_alpha`
became `alia_palette_overlay_alpha`, which takes a palette.)

#### Pushing and popping

```c
// Make `palette` the active palette until the matching pop. `serial`
// identifies its contents. The palette isn't copied, so it must remain valid
// until the pop. This also re-resolves the active text and focus colors from
// the new palette.
void
alia_palette_push(
    alia_ui_context* ctx, alia_palette const* palette, uint64_t serial);

// Restore the palette (and the text and focus colors) from the matching push.
void
alia_palette_pop(alia_ui_context* ctx);

// Return the active palette.
alia_palette const*
alia_palette_active(alia_ui_context* ctx);

// Return the serial of the active palette.
uint64_t
alia_palette_active_serial(alia_ui_context* ctx);

// Return a new palette serial. Call this whenever a palette that will be
// pushed changes. (It's normally only called on refresh passes. See "Derived
// palettes" below.)
uint64_t
alia_palette_new_serial(alia_ui_context* ctx);
```

A push costs a pointer swap and the re-resolution of the text and focus
colors. It should also push a paint ID that reflects the serial, so that
memoized components see the change once they exist (see "Context IDs" under
"Open questions").

#### Derived palettes

A derived palette is cached in the substrate and only recomputed when its
inputs change. Storage and caching are kept separate: the storage comes from
the ordinary substrate `use` functions (which provide storage and say whether
it's new, but don't do change detection), and the caching is a comparison of
plain values that the caller does itself. No palette-specific caching
machinery is needed.

The check is only done on refresh passes. Refresh is the pass that observes
state and re-specifies the UI, and the active palette is observed state, so
updating what's derived from it belongs there. Other passes follow what the
last refresh left behind, which matches the rule for substrate lifecycle
decisions (see [substrate.md](substrate.md)). This also means that new serials
are only taken during refreshes, and that non-refresh passes skip the
comparisons entirely. It depends on `alia_ui_set_palette` marking the UI dirty (see
"What depends on what" above), since otherwise a pass that followed a palette
change could push a palette that was derived from the old one.

Updating a cached palette during a refresh doesn't run into the concern about
changing internal state during a refresh (see
[passes_and_effects.md](passes_and_effects.md)). Nothing earlier in the pass
can have observed it, since it's recomputed before the push that exposes it.

An elevated palette looks like this in C:

```c
// elevated palette, cached in the substrate
typedef struct elevated_palette
{
    alia_palette palette;
    // serial of `palette` (0 until it's first computed)
    uint64_t serial;
    // serial of the palette that `palette` was derived from
    uint64_t base_serial;
    // lightness offset that `palette` was derived with
    float delta_l;
} elevated_palette;

alia_substrate_usage_result const r = alia_substrate_use_memory(
    alia_ctx_kernel(ctx), sizeof(elevated_palette), alignof(elevated_palette));
elevated_palette* e = (elevated_palette*) r.ptr;
if (r.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT)
    e->serial = 0;

if (alia_is_refresh_pass(ctx))
{
    uint64_t const base = alia_palette_active_serial(ctx);
    if (e->serial == 0 || e->base_serial != base || e->delta_l != delta_l)
    {
        alia_palette_elevate(&e->palette, alia_palette_active(ctx), delta_l);
        e->serial = alia_palette_new_serial(ctx);
        e->base_serial = base;
        e->delta_l = delta_l;
    }
}
alia_palette_push(ctx, &e->palette, e->serial);
```

The library packages this as `alia_palette_push_elevated(ctx, delta_l)`
(popped with `alia_palette_pop`). The one difference from the sketch above is
that a palette that has never been computed is computed on any pass, since
pushing uninitialized colors would be worse than taking a serial outside of a
refresh. (This shouldn't happen, since substrate storage is created on refresh
passes.) Inverse sections and theme previews follow
the same pattern with their own derivations. The cost is about 768 bytes of
substrate per elevated scope (64 OKLCH colors).

`alia_is_refresh_pass` (in `alia/abi/kernel/events.h`) is a single load. It
reads a refresh flag that the dispatcher caches in the kernel context when it
sets up the pass. Debug builds assert that the flag agrees with the current
event's category.

This is also the hook that the planned per-element CSS `color-scheme` needs on
DOM surfaces (see [roadmap.md](roadmap.md)): a scroll container inside an
inverse section can take its scheme from
`alia_palette_lightness_mode(alia_palette_active(ctx))`.

### Migrating the current call sites

- **Startup** (`examples/hello_world`, `labs/external_smoke`,
  `labs/glfw_gl_embed` and the layout sandbox) sets the palette before running
  the loop, so these just switch to the setter. (Done.)
- **The surfaces lab** applies the palette in the toggle's, buttons' and
  slider's actions, and its dirty flag, the in-pass sync of the controls and
  the comment about defaults are gone. (Done.)
- **The shaders and widgets sandboxes** do the same in place of their dirty
  flags. The widgets sandbox's var sliders already wrote through signals, so
  they only needed to switch to `alia_ui_set_style_var`. (Done.)
- **`with_elevated_palette`** and `raised_panel` (in
  `sandboxes/common/panel.h`) are now built on `alia_palette_push_elevated`
  and `alia_palette_pop`. (Done.)
- **Code that resolves color programs** passes the active palette and the vars
  instead of the environment. (Done.)
- **The shell's foundation underlay** only reads the palette, so it keeps
  working through the const getter.

## Open questions

- **Scoped vars and seeds.** Vars could be pushed the same way as the palette,
  since they only affect color programs. Seeds can't be scoped cheaply,
  because they feed the style defaults and metrics. Nothing needs either yet.
- **Explicit text colors under a palette push.** The push re-resolves the text
  color to the new palette's TEXT color, which overrides a text color that an
  enclosing scope set explicitly. That seems right for inverse sections, but
  it could also be done by recording the text color as a palette slot rather
  than a resolved color.
- **Context IDs.** None of the ambient pushes (fonts, text colors, spacing)
  feed the context's paint or metrics IDs yet. Memoized components (see
  [passes_and_effects.md](passes_and_effects.md)) will need them to, and a
  palette push would follow the same rule, using its serial.
- **A generic keyed cache.** The derived palette pattern (storage from `use`,
  a comparison on refresh passes, and recomputation on a change) is likely to
  recur. If it does, a generic utility might be worth having, especially for
  keys that really are composite (which would need captured ID views).
  Nothing needs it yet.
- **The C++ API.** Neither the C++ form of root changes nor the C++ form of
  scoped palettes has been designed yet. For root changes, the options include
  a plain function called from actions, a `set_style_environment` action, or a
  palette that follows a signal (e.g., derived from a recipe and a lightness
  mode held in state), which the system applies after any pass in which its
  value ID changes.
