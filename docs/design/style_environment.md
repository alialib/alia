# The Style Environment

Status: proposal. This covers how the style environment (palette, style vars
and style seeds) is set for a whole UI and overridden for part of one. Nothing
here is implemented yet.

## Current state

`alia_style_environment` holds three things:

- **the palette** - the OKLCH colors that color programs sample (LOAD_COLOR)
- **style vars** - the named scalars that color programs read (LOAD_VAR)
- **style seeds** - generation-time geometry inputs (spacing, scale,
  roundness and outline width)

The UI system owns a single environment. At the start of each pass, dispatch
resolves the context's text and focus colors from its palette, applies its
seeds to the context (spacing and the focus ring), and points
`alia_ctx_style(ctx)->environment` at it. That pointer isn't const.

There's no API for changing the environment other than seeds (which go through
`alia_style_generate_defaults`). Instead, code writes into it directly, either
through `alia_ui_style_environment(ui)` or by reaching into
`ui->styling.environment`, and then calls `alia_ui_paint_changed`. That leads
to the following problems:

- **Writes happen during passes.** The surfaces lab and the shaders sandbox
  regenerate the palette from a dirty flag at the top of the controller, and
  the widgets sandbox does the same from `theme_dirty`. By then, dispatch has
  already resolved the text and focus colors from the old palette, so the pass
  mixes the two. This breaks the rule that passes are mutation-free (see
  [passes_and_effects.md](passes_and_effects.md)), and it's the reason for the
  comment in the surfaces lab about style defaults only being safe to
  regenerate while the system is idle.
- **Scoped overrides mutate the root.** `with_elevated_palette` in the widgets
  sandbox writes an elevated palette through the context's environment
  pointer, runs its content, and then restores the original. Everything that
  holds the environment pointer sees the elevated palette in the meantime, the
  text and focus colors aren't re-resolved, and an early exit would leave it
  elevated.
- **Callers have to know the invalidation rules.** Palette and var changes only
  need a repaint. Seed changes need the style defaults to be regenerated and
  the metrics revision to be bumped (since they also feed spacing and the
  focus ring). Each call site gets this right or wrong on its own.

## What depends on what

| Field   | Read by                                                                                          | A change requires                                         |
| ------- | ------------------------------------------------------------------------------------------------ | --------------------------------------------------------- |
| palette | color programs (resolved at draw time), the text and focus colors at pass start, the shell's foundation underlay | a new paint revision                                      |
| vars    | color programs                                                                                   | a new paint revision                                      |
| seeds   | style generators (via the style defaults), spacing and the focus ring at pass start             | regenerating the style defaults and a new metrics revision |

Note that the style defaults hold color *programs*, not resolved colors, so a
palette change takes effect without regenerating them. This is what makes a
scoped palette cheap.

## Proposal

There are two separate needs:

1. replacing the environment for the whole UI, which happens between passes
2. overriding the palette for part of the UI (elevated panels, inverse
   sections, previews of other themes), which happens within a pass

### Replacing the root environment

The system's environment becomes read-only from the outside and is replaced
through a setter:

```c
// Get the style environment of `ui`.
alia_style_environment const*
alia_ui_style_environment(alia_ui_system const* ui);

// Replace the style environment of `ui` with a copy of `env`. This does
// whatever invalidation the change requires: a new paint revision if the
// palette or vars changed, and regenerated style defaults and a new metrics
// revision if the seeds changed. It must not be called during a pass.
void
alia_ui_set_style_environment(
    alia_ui_system* ui, alia_style_environment const* env);
```

The usual pattern is copy, modify and set:

```c
alia_style_environment env = *alia_ui_style_environment(ui);
alia_palette_generate(&env.palette, &recipe, ALIA_UI_DARK_MODE);
alia_ui_set_style_environment(ui, &env);
```

The environment is about 1.8 KB, so copying it is cheap at the rate themes
change. Comparing the old and new fields decides the invalidation, so callers
don't need to know the rules.

`alia_style_generate_defaults(ui, seeds)` currently doubles as the seed
setter. With this, it would only regenerate the defaults from the current
seeds (e.g., after registering a style slot), and setting seeds would go
through the setter.

Since the setter asserts that no pass is running, changes from inside the UI
go through effects. In C++, actions (including `callback`) and signal writes
already run after the pass, so this needs no new machinery:

```cpp
button(ctx, "Dark", callback([&] {
    alia_style_environment env = *alia_ui_style_environment(app.ui);
    alia_palette_generate(&env.palette, &app.recipe, ALIA_UI_DARK_MODE);
    alia_ui_set_style_environment(app.ui, &env);
}));
```

The C++ API would wrap this, but the shape of that wrapper (e.g., a
`set_palette` action, or a palette that follows a signal) is an open question
below.

### Scoped palettes

Within a pass, a palette is pushed and popped like the other ambient style
values (fonts, text colors and spacing):

```c
// Make `palette` the active palette until the matching pop. The palette is
// copied, so it doesn't need to outlive the call. This also re-resolves the
// active text and focus colors from the new palette.
void
alia_palette_push(alia_ui_context* ctx, alia_palette const* palette);

// Restore the palette (and the text and focus colors) from the matching push.
void
alia_palette_pop(alia_ui_context* ctx);

// Return the active palette.
alia_palette const*
alia_palette_active(alia_ui_context* ctx);
```

The push copies the active environment into the pass's scratch arena with the
new palette in it and points the context at the copy. The vars and seeds are
inherited unchanged. The context's environment pointer becomes const, so the
only ways to change what a pass sees are pushes.

The elevated panel from the widgets sandbox then becomes:

```cpp
template<class Content>
void
with_elevated_palette(ui_context ctx, float delta_l, Content&& content)
{
    alia_palette elevated;
    alia_palette_elevate(&elevated, alia_palette_active(ctx), delta_l);
    with_palette(ctx, elevated, std::forward<Content>(content));
}
```

where `with_palette` is the C++ scoped form of the push and pop.

This is also the hook that the planned per-element CSS `color-scheme` needs on
DOM surfaces (see [roadmap.md](roadmap.md)): a scroll container inside an
inverse section can take its scheme from
`alia_palette_lightness_mode(alia_palette_active(ctx))`.

### Migrating the current call sites

- **Startup** (`examples/hello_world`, `labs/external_smoke`,
  `labs/glfw_gl_embed` and the layout sandbox) sets the environment before
  running the loop, so these just switch to the setter.
- **The surfaces lab** applies the palette in the toggle's and buttons'
  actions, and its dirty flag, the render-time sync of the dark mode toggle
  and the comment about defaults go away.
- **The shaders and widgets sandboxes** do the same with their dirty flags.
  The widgets sandbox's var sliders already write through signals, so they
  only need to switch to the setter.
- **`with_elevated_palette`** becomes a push, as above.
- **The shell's foundation underlay** only reads the palette, so it keeps
  working through the const getter.

## Open questions

- **One setter or one per field?** A single setter that compares fields keeps
  the API small and gets the invalidation right in one place. Separate
  setters (`alia_ui_set_palette` and so on) avoid copying and comparing the
  whole environment for a single-field change, but each caller has to pick
  the right one. The proposal above assumes the single setter.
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
  palette push would follow the same rule.
- **The C++ form of root changes.** Options include a plain function called
  from actions, a `set_style_environment` action, or a palette that follows a
  signal (e.g., derived from a recipe and a lightness mode held in state),
  which the system applies after any pass in which its value ID changes.
