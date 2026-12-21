# The Style Environment

Status: implemented, except for a setter of its own for the seeds and the C++
API (see "Open questions"). [style_model.md](style_model.md) proposes
replacing all of it.

The style environment (`alia_style_environment`) holds the palette (OkLCh
colors that color programs sample), the style vars (scalars that programs
read) and the style seeds (generation-time geometry inputs). This covers
setting it for the whole UI between passes and pushing palettes for part of a
UI within a pass. Root setters are in `alia/abi/ui/system/api.h`, and palette
pushes are in `alia/abi/ui/old_styling/context_api.h`. Caching resolved styles
on top of this is in [resolved_styles.md](resolved_styles.md), and the goals of
the style system as a whole are in [styling.md](styling.md).

## Decisions

### Root setters

- **The system's environment is read-only from outside, and each field has
  its own setter** (`alia_ui_set_palette` and `alia_ui_set_style_var`). Each
  setter compares the new value with the old one and does exactly the
  invalidation its field needs, so callers don't need to know the rules.
  There's no whole-environment setter, since changing one var shouldn't copy
  and compare about 1.3 KB.
- **Setters mark the UI dirty** (as well as taking new serial numbers and
  bumping the paint revision). In either state tracking mode, the update loop
  then refreshes before the next input event or draw, so no pass runs against
  the old environment. A setter never runs a refresh itself. Environment
  changes are rare (e.g., switching themes), so the extra refresh doesn't
  matter.
- **Setters assert that no pass is running.** Changes from inside the UI go
  through effects. In C++, actions and signal writes already run after the
  pass.
- **The palette update pattern is copy, modify and set.** Completion only
  writes the core roles, so starting from a copy preserves the app's roles.
- **`alia_style_generate_defaults` still doubles as the seed setter.** It
  should eventually only regenerate the defaults from the current seeds (e.g.,
  after registering a style slot), with seeds set through their own setter
  (tracked in the roadmap).

### Palette specs

The palette is described in stages, from what's known down to one widget:

1. **Palette spec** (`alia_palette_spec`) - what the app (or an embedder,
   through `alia_app`) says: any subset of the roles, each given whole or
   channel by channel (lightness, chroma and hue), and a lightness hint
   (light, dark or none). An empty spec means "make this look good."
2. **Completion** (`alia_palette_complete`) - fills in every role that the
   spec doesn't give.
3. **Palette** - every role filled in.
4. **Derived palettes** - a palette changed for a region (e.g., elevated or
   inverse).
5. **Treatments** (proposed in [styling.md](styling.md)) - named ways of
   applying colors with their states.
6. **Component styles** - each kind of component's defaults.
7. **Overrides** - for a region, a kind of component or one instance.

Each palette entry (SURFACE, TEXT, PRIMARY and so on) is a *role*. (The code
still calls them color slots, as in `alia_style_color_slot`.)

- **There's one way to describe a palette, at any level of detail.** The
  default palette, a brand hue, a brand color, an embedder's colors, a row of
  colors from a palette tool and a complete palette are all specs with more or
  less given.
- **Given colors are kept exactly.** Completion derives the rest from them.
  The accent's hue and chroma come from PRIMARY (262 and 0.125 by default).
  The grays (SURFACE, WELL, NEUTRAL and TEXT) share SURFACE's tint if it's
  given, and otherwise 8% of the accent's chroma at its hue. Every other
  role that Alia defines starts at a fixed fraction of the way from SURFACE
  to TEXT, and the accents can move from there (below). The fractions for
  WELL and NEUTRAL are the same in both modes, and the accents' differ by
  mode.
- **The other accents and DANGER follow fixed rules.** SECONDARY and TERTIARY
  are turned 35 degrees from PRIMARY's hue (one each way), with 65% and 70%
  of its chroma. DANGER is a red (hue 25 degrees) with at least 0.18 chroma,
  or PRIMARY's chroma if that's more. FOCUS copies PRIMARY (after the move
  below), except for the channels that are given for it. These are constants
  in `palette.cpp`, not knobs.
- **Completion moves an accent toward the text when it has less than 3:1
  contrast against the page.** This applies to PRIMARY, SECONDARY, TERTIARY
  and DANGER when their lightness isn't given. The move targets 3:1 plus a
  small margin (0.01), and an accent stops at the text's lightness if even
  that doesn't reach it. The default positions already have that contrast
  for the default hue and chroma, but not for every hue and chroma. An
  accent whose lightness is given keeps it. So only given colors can cause
  the problems below.
- **The lightness mode comes from the colors when it can.** If the spec
  gives the lightness of SURFACE and TEXT, the lighter one decides. If it
  gives only one, its side of mid-gray decides. Otherwise, the hint decides,
  and without a hint, it's dark. "Follow the system" isn't a value here. It's
  the policy of the app layer (`alia_app`), which copies the host's
  preference into the hint (see "Colors" in [platform.md](platform.md)).
- **Completion always fills in every role, and it reports problems**
  (`alia_palette_problems`): given colors that contradict the hint
  (`INVERTED`), text with less than 4.5:1 contrast against the page and a
  primary with less than 3:1. These are WCAG's minimums for body text and for
  the parts of controls that identify them, including focus indicators (which
  use FOCUS, which follows PRIMARY). Only the given colors can cause these.
  The check on PRIMARY is a proxy, since widgets transform it (e.g., with
  tones). Checking what components actually draw belongs with treatments.
- **The default light-mode primary sits 0.46 of the way from the page to the
  text**, which gives it 3.09:1 against the default page.
- **A build step that bakes palettes should treat any problem as an
  error.**
- **The poles are defaults, not formulas.** With nothing given, the page
  sits 0.92 of the way from mid-gray to a pole for the mode (0.98 in light
  mode and 0.23 in dark mode), and the text sits 0.85 of the way from the page
  to its own pole (0.12 and 0.96). An app or embedder that wants a different
  page gives SURFACE, so per-mode choices are just different specs.
- **Specs and completion only cover the roles that Alia defines.** An app
  sets its own roles on the palette itself (usually after completion, since
  they're often derived from the core roles). Completion doesn't read `out`,
  so the result doesn't depend on what it held. Letting app roles take part
  would need a default derivation that each one declares (tracked in the
  roadmap). Giving them channels that completion merged with whatever `out`
  held was rejected, since the result depended on the previous palette.
- **Colors whose roles aren't known can be guessed into a spec**
  (`alia_palette_spec_guess_roles`): the most chromatic colors become the
  accents, a fourth accent becomes DANGER (preferring one within 35 degrees
  of DANGER's red if there's more than one), and near-grays become SURFACE
  and TEXT (with the hint deciding which is which). This is a front end to the
  spec, not a generator of its own.

Rejected:

- **The palette recipe** (hue, chroma, page lightness toward the mode's pole,
  ink separation and accent hue spacing, plus a mode) - Its knobs were
  abstract and only meant something through the generator's formulas, it
  hard-coded the poles, and it needed the mode as a parameter. Its hue and
  chroma are now PRIMARY's channels, its page lightness is SURFACE's and its
  ink separation is roughly TEXT's. The hue spacing became a fixed rule.
- **Swatch import as a separate generator** (`alia_palette_from_swatches`) -
  It was a second way to make a palette, with its own fix-ups after
  generation. Guessing roles into a spec keeps one path.
- **A lightness mode parameter for completion** - The given colors can
  contradict it, and a palette's mode already comes from its colors
  (`alia_palette_lightness_mode`).

### Style vars

- **Each var holds a value for each lightness mode**
  (`alia_style_environment::vars[mode][index]`). A palette is resolved with
  the values for its own mode, which the style context keeps in `vars` (set
  at the start of a pass and on each palette push and pop). So a pushed
  palette of the opposite mode (e.g., an inverse section) gets the right
  values.
- **`alia_ui_set_style_var` sets both modes**, and
  `alia_ui_set_style_var_for_mode` sets one.
- **The var defaults for both modes are applied at initialization**, from
  each var's light and dark defaults.

Rejected:

- **One value for each var, swapped when the mode changes** (the shell used
  to do this, but only for vars that were still at the other mode's default)
  - It was a continual source of trouble, and it was wrong for pushed
  palettes of the opposite mode. The long-term direction is that no var needs
  per-mode values at all (see "Formulas that don't depend on the mode" in
  [styling.md](styling.md)).

### The initial environment

- **The system starts with the default palette in dark mode**
  (`alia_palette_complete` with an empty spec), completed in
  `alia_ui_system_init`. The core already generates the default styles there,
  and they hold color programs, which resolve to nothing visible against an
  empty palette. An application that never sets a palette still gets a usable
  UI.
- **The mode is a fixed choice**, since the core can't see the system's
  light/dark preference. Following that preference is the platform's job (see
  "Colors" in [platform.md](platform.md)).
- **The default accent is a fairly vivid blue** (hue 262 and chroma 0.125 for
  PRIMARY). It was picked along with the default button (below), in an
  interactive comparison. The default used to be hue 210 at chroma 0.20,
  which gave a strong sky blue accent and, more noticeably, a teal cast to
  the near-gray page and text. After that it was a softer blue (hue 256 at
  chroma 0.10), which made the default button look bland.
- **The default button is a solid accent fill with a white label.** It uses
  the dark tone, whose lightness is 0.51 in light mode and 0.485 in dark mode
  (`DARK_L`), at the accent's full chroma (`ABSOLUTE_CHROMA` of 1). The fill
  runs from 0.0075 lighter at the top to 0.0075 darker at the bottom, which is
  barely visible but keeps it from looking flat. This is meant to be the look
  of "this button runs an action", which many demos will show.
  - Rejected: The match tone as the default (a fill a small step from the page
    toward the text, at reduced chroma). It suits quiet controls, but in dark
    mode it came out as a dim slate, and in light mode as a pale chip with dark
    text.
  - Rejected: Requiring 1.5 times the contrast target for button labels
    (6.75:1 by default). Only fairly dark fills can meet that with white
    text, so a vivid blue would get a black label. The solid button's label
    needs the standard target (4.5:1). (The outline button's label, which is
    an accent color on the page, still asks for 1.5 times the target.)
- **Corners are square by default** (`roundness` is 0 in both modes). This
  applies to buttons, checkboxes and scrollbar thumbs, all of which scale
  their corners by `roundness`. Toggle switch tracks are always pill-shaped,
  since a square track with a round knob looked wrong. Square corners match the
  Alia blog's insets and code blocks, and they're a reasonable default for a
  library whose look is still being defined.
  - Rejected: Square buttons alone (a button corner radius that ignores
    `roundness`). Every control should follow the same corner language.
- **The grays carry a faint tint of the accent's hue.** The page, the well,
  the neutral and the text all have 8% of the accent's chroma (0.010 by
  default), so the page reads as a slightly cool gray rather than a flat one.
  At 4%, the default page was nearly pure gray and looked dull next to a page
  with even a little color in its grays. The neutral used to have 6%, which
  made neutral controls look grayer than the page around them, since a given
  chroma looks less colorful at a higher lightness.
- **The default page sits a little below the page around it when embedded,
  in both modes.**
  The default page sits 0.92 of the way from mid-gray (0.5 in OkLCh
  lightness) toward a pole for the mode, which is 0.98 in light mode and 0.23
  in dark mode. That puts the page at 0.942 in light mode and 0.252 in dark
  mode. On the Alia blog (0.98 in light
  mode and 0.28 in dark mode), an embedded app then reads as a slightly inset
  panel in either mode. The dark pole used to be 0.20, which put the default
  page at 0.224. That's close to dark desktop editors, but it looked much
  deeper than the page around it when embedded on the web. A pole of 0.26
  (a page at 0.279, against a blog at 0.31) made both the blog and the app
  look washed out.
  - This was once tuned by moving the poles, which changed every app's
    default. With palette specs, an app or embedder that wants a deeper (or
    lighter) page gives SURFACE instead. The blog gives its demos' colors
    through the embedding protocol, so it can retune them without rebuilding
    them.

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
  becomes an ID view where it feeds general change detection. Serial numbers
  have a wider scope than counts kept by each palette (see "Value IDs" in
  [ids_and_routing.md](ids_and_routing.md)), since content picks up the
  active palette from the context, where nothing tags which push it came
  from.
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
| vars    | color programs (with the values for the active palette's mode) | a new environment serial number, a new paint revision and a dirty mark |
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
