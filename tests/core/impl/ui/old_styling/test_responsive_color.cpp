#include <alia/abi/base/arena.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/old_styling/color_program.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/palette_generation.h>
#include <alia/impl/ui/old_styling/color_program.hpp>
#include <alia/ui/old_styling/descriptors_internal.h>

#include <doctest/doctest.h>

#include <cstring>
#include <initializer_list>

using namespace alia::color;

// Complete the palette for `mode` whose primary has the hue `hue` (in
// radians), or the default hue if `hue` is negative.
static void
complete_palette(
    alia_palette* out, alia_ui_lightness_mode mode, float hue = -1.f)
{
    alia_palette_spec spec;
    alia_palette_spec_init(&spec);
    spec.lightness = mode == ALIA_UI_DARK_MODE ? ALIA_LIGHTNESS_HINT_DARK
                                               : ALIA_LIGHTNESS_HINT_LIGHT;
    if (hue >= 0.f)
    {
        alia_oklch primary{};
        primary.h = hue;
        alia_palette_spec_give(
            &spec, ALIA_STYLE_COLOR_PRIMARY, primary, ALIA_PALETTE_GIVEN_H);
    }
    CHECK(alia_palette_complete(out, &spec) == ALIA_PALETTE_PROBLEM_NONE);
}

static alia_style_environment
make_env(alia_palette const& palette)
{
    alia_style_environment env{};
    env.palette = palette;
    alia::style_vars_apply_core_defaults(&env);
    env.seeds = alia_style_seeds_default();
    return env;
}

// Get the style vars that apply to the palette of `env`.
static float const*
vars_of(alia_style_environment const& env)
{
    return alia_style_vars_for_palette(&env, &env.palette);
}

static alia_srgba8
resolve_env(
    alia_palette const& palette,
    alia_color_program_step const* steps,
    alia_color_program_ref ref)
{
    alia_style_environment env = make_env(palette);
    return alia_color_program_resolve(&env.palette, vars_of(env), steps, ref);
}

TEST_CASE("button chrome uses color programs")
{
    alignas(alia_color_program_step) unsigned char storage[4096];
    alia_bump_allocator bump;
    alia_bump_allocator_bind(
        &bump, storage, sizeof(storage), alia_grow_callback_none());
    alia_color_program_emitter emitter
        = alia_color_program_emitter_begin(&bump);

    alia_button_style style;
    alia_button_style_generate(&style, NULL, &emitter);
    CHECK(style.steps != nullptr);

    // The default button is a solid accent fill with a slight gradient
    // (lighter at the top) and a white label, in both modes.
    CHECK(style.paint.gradient);
    CHECK(style.paint.angle == doctest::Approx(90.f));
    CHECK(style.paint.border_width == 0.f);
    alia_color_program_step const* steps = style.steps;
    for (alia_ui_lightness_mode mode : {ALIA_UI_DARK_MODE, ALIA_UI_LIGHT_MODE})
    {
        alia_palette palette = {};
        complete_palette(&palette, mode);
        alia_srgba8 const top
            = resolve_env(palette, steps, style.paint.fill.rest);
        alia_srgba8 const bottom
            = resolve_env(palette, steps, style.paint.fill_end.rest);
        alia_srgba8 const label
            = resolve_env(palette, steps, style.label.rest);
        // The fill is blue.
        CHECK(top.b > top.r + 60);
        CHECK(top.b > top.g + 40);
        // The top is lighter than the bottom, but only slightly.
        int const top_sum = top.r + top.g + top.b;
        int const bottom_sum = bottom.r + bottom.g + bottom.b;
        CHECK(top_sum > bottom_sum);
        CHECK(top_sum - bottom_sum < 30);
        CHECK(label.r == 0xff);
        CHECK(label.g == 0xff);
        CHECK(label.b == 0xff);
    }

    // strengthen continuations expand to GET/LOAD_VAR/LOAD/arith/SET
    CHECK(style.paint.fill.hovered.count == 12);
    CHECK(
        style.steps[style.paint.fill.hovered.offset].op == ALIA_COLOR_OP_GET);
    CHECK(
        style.steps[style.paint.fill.hovered.offset + 1].op
        == ALIA_COLOR_OP_LOAD_VAR);
    CHECK(
        style.steps[style.paint.fill.hovered.offset + 1].u8
        == ALIA_STYLE_VAR_HOVER_STRENGTHEN);
    CHECK(
        style.steps[style.paint.fill.hovered.offset + 11].op
        == ALIA_COLOR_OP_SET);
    CHECK(style.paint.fill.active.count == 12);
    CHECK(
        style.steps[style.paint.fill.active.offset + 1].op
        == ALIA_COLOR_OP_LOAD_VAR);
    CHECK(
        style.steps[style.paint.fill.active.offset + 1].u8
        == ALIA_STYLE_VAR_ACTIVE_STRENGTHEN);
    CHECK(style.paint.fill.disabled.count == 1);
    CHECK(
        style.steps[style.paint.fill.disabled.offset].op
        == ALIA_COLOR_OP_LOAD_COLOR);

    alia_color_program_emitter outline_emitter
        = alia_color_program_emitter_begin(&bump);
    alia_button_recipe outline_recipe = alia_button_recipe_default();
    outline_recipe.chrome = ALIA_BUTTON_CHROME_OUTLINE;
    outline_recipe.hue = alia_style_channel_from_slot(ALIA_STYLE_COLOR_DANGER);
    outline_recipe.chroma
        = alia_style_channel_from_slot(ALIA_STYLE_COLOR_DANGER);
    alia_style_seeds const seeds = alia_style_seeds_default();
    alia_button_style_apply_recipe(
        &style, &outline_recipe, &seeds, &outline_emitter);
    CHECK(
        style.steps[style.paint.fill.rest.offset].u8
        == ALIA_STYLE_COLOR_DANGER);
    CHECK(style.paint.fill.rest.count == 3);
    CHECK(
        style.steps[style.paint.fill.rest.offset + 1].op
        == ALIA_COLOR_OP_IMMEDIATE);
    CHECK(
        style.steps[style.paint.fill.rest.offset + 1].f
        == doctest::Approx(0.f));
    CHECK(
        style.steps[style.paint.fill.rest.offset + 2].op == ALIA_COLOR_OP_SET);
    CHECK(
        style.steps[style.paint.fill.rest.offset + 2].u8
        == (uint8_t) ALIA_COLOR_CHANNEL_A);
    CHECK(style.paint.fill.hovered.count == 2);
    CHECK(
        style.steps[style.paint.fill.hovered.offset].op
        == ALIA_COLOR_OP_IMMEDIATE);
    CHECK(
        style.steps[style.paint.fill.hovered.offset].f
        == doctest::Approx(0x20 / 255.f));
    CHECK(
        style.steps[style.paint.fill.active.offset].f
        == doctest::Approx(0x40 / 255.f));
    CHECK(style.paint.border_width == 1.5f);
}

TEST_CASE("color programs push roles and contrast")
{
    alia_palette palette = {};
    complete_palette(&palette, ALIA_UI_LIGHT_MODE, 4.5f);

    alignas(alia_color_program_step) unsigned char storage[4096];
    alia_bump_allocator bump;
    alia_bump_allocator_bind(
        &bump, storage, sizeof(storage), alia_grow_callback_none());
    alia_color_program_emitter emitter
        = alia_color_program_emitter_begin(&bump);

    alia_color_program_ref const sample_ref
        = emit(&emitter, sample(ALIA_STYLE_COLOR_PRIMARY));
    alia_color_program_ref const contrast = emit(
        &emitter,
        sample(ALIA_STYLE_COLOR_TEXT)
            | ensure_contrast(ALIA_STYLE_COLOR_PRIMARY, 1.f));

    alia_color_program_step const* steps
        = alia_color_program_emitter_steps(&emitter);
    alia_srgba8 const solid = resolve_env(palette, steps, sample_ref);
    alia_srgba8 const on = resolve_env(palette, steps, contrast);
    CHECK(solid.a == 0xff);
    CHECK(on.a == 0xff);
    CHECK((solid.r != on.r || solid.g != on.g || solid.b != on.b));

    alia_color_program_ref const weak_solid = emit(
        &emitter,
        sample(ALIA_STYLE_COLOR_PRIMARY)
            | ensure_contrast(ALIA_STYLE_COLOR_TEXT, 1.f));
    alia_srgba8 const weak = resolve_env(palette, steps, weak_solid);
    CHECK(weak.a == 0xff);

    alia_color_program_ref const washed = emit(
        &emitter, sample(ALIA_STYLE_COLOR_PRIMARY) | set_alpha(0x40 / 255.f));
    alia_srgba8 const wash = resolve_env(palette, steps, washed);
    CHECK(wash.a == 0x40);
    CHECK(wash.r == solid.r);
    CHECK(wash.g == solid.g);
    CHECK(wash.b == solid.b);

    CHECK(alia_color_op_description(ALIA_COLOR_OP_LOAD_COLOR) != nullptr);
}

TEST_CASE("color program set_hue and harmonize_hue")
{
    {
        color_program_expr const set_expr
            = sample(ALIA_STYLE_COLOR_PRIMARY) | set_hue(180.f);
        CHECK(set_expr.steps[1].op == ALIA_COLOR_OP_IMMEDIATE);
        CHECK(
            set_expr.steps[1].f
            == doctest::Approx(alia_color_program_deg_to_rad(180.f)));
        CHECK(set_expr.steps[2].op == ALIA_COLOR_OP_SET);
        CHECK(set_expr.steps[2].u8 == (uint8_t) ALIA_COLOR_CHANNEL_H);

        color_program_expr const shift_expr
            = sample(ALIA_STYLE_COLOR_PRIMARY) | shift_hue(15.f);
        CHECK(shift_expr.steps[1].op == ALIA_COLOR_OP_GET);
        CHECK(shift_expr.steps[2].op == ALIA_COLOR_OP_IMMEDIATE);
        CHECK(
            shift_expr.steps[2].f
            == doctest::Approx(alia_color_program_deg_to_rad(15.f)));
        CHECK(shift_expr.steps[3].op == ALIA_COLOR_OP_ADD);
        CHECK(shift_expr.steps[4].op == ALIA_COLOR_OP_SET);

        color_program_expr const harmonize_expr
            = sample(ALIA_STYLE_COLOR_PRIMARY)
            | harmonize_hue(
                  ALIA_STYLE_COLOR_PRIMARY,
                  ALIA_COLOR_PROGRAM_HARMONIZE_STEP_DEG);
        CHECK(harmonize_expr.steps[1].op == ALIA_COLOR_OP_GET);
        CHECK(harmonize_expr.steps[2].op == ALIA_COLOR_OP_LOAD_COLOR);
        CHECK(harmonize_expr.steps[2].u8 == ALIA_STYLE_COLOR_PRIMARY);
        CHECK(harmonize_expr.steps[5].op == ALIA_COLOR_OP_IMMEDIATE);
        CHECK(
            harmonize_expr.steps[5].f
            == doctest::Approx(alia_color_program_deg_to_rad(
                ALIA_COLOR_PROGRAM_HARMONIZE_STEP_DEG)));
        CHECK(harmonize_expr.steps[6].op == ALIA_COLOR_OP_SNAP);
        CHECK(harmonize_expr.steps[7].op == ALIA_COLOR_OP_SET);
    }

    alia_palette palette;
    std::memset(&palette, 0, sizeof(palette));
    palette.colors[ALIA_STYLE_COLOR_PRIMARY]
        = alia_oklch_make(0.6f, 0.15f, alia_color_program_deg_to_rad(30.f));

    alignas(alia_color_program_step) unsigned char storage[1024];
    alia_bump_allocator bump;
    alia_bump_allocator_bind(
        &bump, storage, sizeof(storage), alia_grow_callback_none());
    alia_color_program_emitter emitter
        = alia_color_program_emitter_begin(&bump);

    alia_color_program_ref const set_blue
        = emit(&emitter, sample(ALIA_STYLE_COLOR_PRIMARY) | set_hue(220.f));
    alia_color_program_ref const harmonized = emit(
        &emitter,
        sample(ALIA_STYLE_COLOR_PRIMARY) | set_hue(40.f)
            | harmonize_hue(
                ALIA_STYLE_COLOR_PRIMARY,
                ALIA_COLOR_PROGRAM_HARMONIZE_STEP_DEG));

    alia_color_program_step const* steps
        = alia_color_program_emitter_steps(&emitter);

    alia_srgba8 const blue = resolve_env(palette, steps, set_blue);
    alia_oklch const blue_oklch
        = alia_oklch_from_srgb8(alia_srgb8_make(blue.r, blue.g, blue.b));
    CHECK(
        blue_oklch.h
        == doctest::Approx(alia_color_program_deg_to_rad(220.f))
               .epsilon(0.05));

    // 40 deg vs primary 30 deg with a 15 deg step snaps to 45 deg.
    alia_srgba8 const snapped = resolve_env(palette, steps, harmonized);
    alia_oklch const snapped_oklch = alia_oklch_from_srgb8(
        alia_srgb8_make(snapped.r, snapped.g, snapped.b));
    CHECK(
        snapped_oklch.h
        == doctest::Approx(alia_color_program_deg_to_rad(45.f)).epsilon(0.05));
}

TEST_CASE("color program lightness delta and strengthen")
{
    alia_palette palette;
    std::memset(&palette, 0, sizeof(palette));
    // Light page: surface high L, text low L, so strengthen darkens.
    palette.colors[ALIA_STYLE_COLOR_SURFACE]
        = alia_oklch_make(0.9f, 0.02f, 0.f);
    palette.colors[ALIA_STYLE_COLOR_TEXT] = alia_oklch_make(0.2f, 0.02f, 0.f);
    palette.colors[ALIA_STYLE_COLOR_PRIMARY]
        = alia_oklch_make(0.55f, 0.12f, 0.f);

    alignas(alia_color_program_step) unsigned char storage[1024];
    alia_bump_allocator bump;
    alia_bump_allocator_bind(
        &bump, storage, sizeof(storage), alia_grow_callback_none());
    alia_color_program_emitter emitter
        = alia_color_program_emitter_begin(&bump);

    alia_color_program_ref const delta_ref = emit(
        &emitter,
        sample(ALIA_STYLE_COLOR_PRIMARY)
            | add_lightness_delta(
                ALIA_STYLE_COLOR_SURFACE, ALIA_STYLE_COLOR_TEXT, 0.2f));

    alia_color_program_step const* steps
        = alia_color_program_emitter_steps(&emitter);
    CHECK(steps[delta_ref.offset].op == ALIA_COLOR_OP_LOAD_COLOR);
    CHECK(steps[delta_ref.offset + 1].op == ALIA_COLOR_OP_GET);
    CHECK(steps[delta_ref.offset + 2].op == ALIA_COLOR_OP_IMMEDIATE);
    CHECK(steps[delta_ref.offset + 2].f == doctest::Approx(0.2f));
    CHECK(steps[delta_ref.offset + 12].op == ALIA_COLOR_OP_SET);

    alia_oklch const before = palette.colors[ALIA_STYLE_COLOR_PRIMARY];
    alia_srgba8 const after_srgb = resolve_env(palette, steps, delta_ref);
    alia_oklch const after = alia_oklch_from_srgb8(
        alia_srgb8_make(after_srgb.r, after_srgb.g, after_srgb.b));
    float const expected_l = before.l + 0.2f * (0.2f - 0.9f);
    CHECK(after.l == doctest::Approx(expected_l).epsilon(0.05));
    CHECK(after.l < before.l);
}

TEST_CASE("highlight alpha follows surface and accent")
{
    alia_palette light = {};
    alia_palette dark = {};
    complete_palette(&light, ALIA_UI_LIGHT_MODE, 4.5f);
    complete_palette(&dark, ALIA_UI_DARK_MODE, 4.5f);
    alia_style_environment light_env = make_env(light);
    alia_style_environment dark_env = make_env(dark);

    float const highlight_l = 0.05f;
    float const light_a = alia_palette_overlay_alpha(
        &light_env.palette, ALIA_STYLE_COLOR_PRIMARY, highlight_l);
    float const dark_a = alia_palette_overlay_alpha(
        &dark_env.palette, ALIA_STYLE_COLOR_PRIMARY, highlight_l);
    CHECK(light_a > 0.f);
    CHECK(dark_a > 0.f);

    alignas(alia_color_program_step) unsigned char storage[256];
    alia_bump_allocator bump;
    alia_bump_allocator_bind(
        &bump, storage, sizeof(storage), alia_grow_callback_none());
    alia_color_program_emitter emitter
        = alia_color_program_emitter_begin(&bump);
    alia_color_program_ref const prog
        = emit(&emitter, highlight(ALIA_STYLE_COLOR_PRIMARY, highlight_l));
    alia_color_program_step const* steps
        = alia_color_program_emitter_steps(&emitter);

    CHECK(
        alia_color_program_resolve(
            &light_env.palette, vars_of(light_env), steps, prog)
            .a
        == (uint8_t) (light_a * 255.f + 0.5f));
    CHECK(
        alia_color_program_resolve(
            &dark_env.palette, vars_of(dark_env), steps, prog)
            .a
        == (uint8_t) (dark_a * 255.f + 0.5f));
}

TEST_CASE("palette overlay alpha caps step to L headroom")
{
    alia_style_environment env{};
    env.palette.colors[ALIA_STYLE_COLOR_SURFACE]
        = alia_oklch_make(0.60f, 0.f, 0.f);
    env.palette.colors[ALIA_STYLE_COLOR_PRIMARY]
        = alia_oklch_make(0.64f, 0.1f, 0.f);

    // Narrow headroom: style policy caps step to half the gap so coverage
    // stays soft instead of clamping opaque.
    float const capped = alia_palette_overlay_alpha(
        &env.palette, ALIA_STYLE_COLOR_PRIMARY, 0.05f);
    CHECK(capped > 0.f);
    CHECK(capped < 200.f / 255.f);
    CHECK(capped < alia_oklch_overlay_alpha(0.60f, 0.64f, 0.05f));
}

TEST_CASE("elevate_palette shifts surface toward text")
{
    alia_palette base = {};
    complete_palette(&base, ALIA_UI_LIGHT_MODE, 4.5f);

    alia_palette raised;
    alia_palette_elevate(&raised, &base, 0.075f);

    float const surface_delta = raised.colors[ALIA_STYLE_COLOR_SURFACE].l
                              - base.colors[ALIA_STYLE_COLOR_SURFACE].l;
    float const well_delta_before = base.colors[ALIA_STYLE_COLOR_WELL].l
                                  - base.colors[ALIA_STYLE_COLOR_SURFACE].l;
    float const well_delta_after = raised.colors[ALIA_STYLE_COLOR_WELL].l
                                 - raised.colors[ALIA_STYLE_COLOR_SURFACE].l;

    // Light mode: raise moves surface down toward text.
    CHECK(surface_delta == doctest::Approx(-0.075f));
    CHECK(well_delta_after == doctest::Approx(well_delta_before));
    CHECK(
        raised.colors[ALIA_STYLE_COLOR_PRIMARY].l
        == doctest::Approx(base.colors[ALIA_STYLE_COLOR_PRIMARY].l));
    CHECK(
        raised.colors[ALIA_STYLE_COLOR_TEXT].l
        == doctest::Approx(base.colors[ALIA_STYLE_COLOR_TEXT].l));
}

TEST_CASE("ensure_contrast respects require and absolute direction")
{
    alia_palette palette;
    std::memset(&palette, 0, sizeof(palette));
    // Mid-light fill that sits near light text. AUTO used to prefer the
    // lighter pole.
    palette.colors[ALIA_STYLE_COLOR_PRIMARY]
        = alia_oklch_make(0.78f, 0.12f, 0.f);
    palette.colors[ALIA_STYLE_COLOR_TEXT] = alia_oklch_make(0.92f, 0.02f, 0.f);
    palette.colors[ALIA_STYLE_COLOR_SURFACE]
        = alia_oklch_make(0.20f, 0.02f, 0.f);

    alignas(alia_color_program_step) unsigned char storage[1024];
    alia_bump_allocator bump;
    alia_bump_allocator_bind(
        &bump, storage, sizeof(storage), alia_grow_callback_none());
    alia_color_program_emitter emitter
        = alia_color_program_emitter_begin(&bump);

    alia_color_program_ref const auto_ink = emit(
        &emitter,
        sample(ALIA_STYLE_COLOR_TEXT)
            | ensure_contrast(ALIA_STYLE_COLOR_PRIMARY, 4.5f));
    alia_color_program_ref const dark_fill = emit(
        &emitter,
        sample(ALIA_STYLE_COLOR_PRIMARY)
            | ensure_contrast_against_white(
                4.5f, ALIA_COLOR_L_DARK, ALIA_COLOR_CONTRAST_REQUIRE));
    // Strong+require from TEXT must stay on the light (text) side of a
    // dark-surface theme, even when prefer would flip for ratio.
    alia_color_program_ref const strong_ink = emit(
        &emitter,
        sample(ALIA_STYLE_COLOR_TEXT)
            | ensure_contrast(
                ALIA_STYLE_COLOR_PRIMARY,
                4.5f,
                ALIA_COLOR_L_STRONG,
                ALIA_COLOR_CONTRAST_REQUIRE));

    alia_color_program_step const* steps
        = alia_color_program_emitter_steps(&emitter);

    alia_srgba8 const auto_srgb = resolve_env(palette, steps, auto_ink);
    alia_oklch const ink = alia_oklch_from_srgb8(
        alia_srgb8_make(auto_srgb.r, auto_srgb.g, auto_srgb.b));
    // Light fill: AUTO prefers the darker ink pole (luminance heuristic).
    CHECK(ink.l < 0.78f);

    alia_srgba8 const dark_srgb = resolve_env(palette, steps, dark_fill);
    alia_oklch const dark = alia_oklch_from_srgb8(
        alia_srgb8_make(dark_srgb.r, dark_srgb.g, dark_srgb.b));
    CHECK(dark.l < palette.colors[ALIA_STYLE_COLOR_PRIMARY].l);

    alia_srgba8 const strong_srgb = resolve_env(palette, steps, strong_ink);
    alia_oklch const strong = alia_oklch_from_srgb8(
        alia_srgb8_make(strong_srgb.r, strong_srgb.g, strong_srgb.b));
    CHECK(strong.l >= palette.colors[ALIA_STYLE_COLOR_TEXT].l);
}

TEST_CASE("match and inverse use palette floats along SURFACE to TEXT")
{
    alia_style_environment dark_env{};
    alia::style_vars_apply_core_defaults(&dark_env);
    alia_palette& dark_page = dark_env.palette;
    dark_page.colors[ALIA_STYLE_COLOR_SURFACE]
        = alia_oklch_make(0.24f, 0.01f, 0.f);
    dark_page.colors[ALIA_STYLE_COLOR_TEXT]
        = alia_oklch_make(0.95f, 0.02f, 0.f);
    dark_page.colors[ALIA_STYLE_COLOR_PRIMARY]
        = alia_oklch_make(0.78f, 0.18f, 4.5f);

    alia_style_environment light_env{};
    alia::style_vars_apply_core_defaults(&light_env);
    alia_palette& light_page = light_env.palette;
    light_page.colors[ALIA_STYLE_COLOR_SURFACE]
        = alia_oklch_make(0.96f, 0.01f, 0.f);
    light_page.colors[ALIA_STYLE_COLOR_TEXT]
        = alia_oklch_make(0.15f, 0.02f, 0.f);
    light_page.colors[ALIA_STYLE_COLOR_PRIMARY]
        = alia_oklch_make(0.50f, 0.18f, 4.5f);

    alignas(alia_color_program_step) unsigned char storage[1024];
    alia_bump_allocator bump;
    alia_bump_allocator_bind(
        &bump, storage, sizeof(storage), alia_grow_callback_none());
    alia_color_program_emitter emitter
        = alia_color_program_emitter_begin(&bump);

    alia_color_program_ref const match = emit(
        &emitter,
        sample(ALIA_STYLE_COLOR_PRIMARY)
            | match_lightness(ALIA_STYLE_COLOR_SURFACE)
            | add_lightness_delta_float(
                ALIA_STYLE_COLOR_SURFACE,
                ALIA_STYLE_COLOR_TEXT,
                ALIA_STYLE_VAR_MATCH_STEP));
    alia_color_program_ref const inverse = emit(
        &emitter,
        sample(ALIA_STYLE_COLOR_PRIMARY)
            | match_lightness(ALIA_STYLE_COLOR_SURFACE)
            | add_lightness_delta_float(
                ALIA_STYLE_COLOR_SURFACE,
                ALIA_STYLE_COLOR_TEXT,
                ALIA_STYLE_VAR_INVERSE_STEP));

    alia_color_program_step const* steps
        = alia_color_program_emitter_steps(&emitter);

    auto l_of = [&](alia_style_environment const& env,
                    alia_color_program_ref ref) {
        alia_srgba8 const rgba = alia_color_program_resolve(
            &env.palette, vars_of(env), steps, ref);
        return alia_oklch_from_srgb8(alia_srgb8_make(rgba.r, rgba.g, rgba.b))
            .l;
    };

    float const match_dark = l_of(dark_env, match);
    float const inv_dark = l_of(dark_env, inverse);
    CHECK(match_dark < 0.5f);
    CHECK(inv_dark > match_dark + 0.2f);

    float const match_light = l_of(light_env, match);
    float const inv_light = l_of(light_env, inverse);
    CHECK(match_light > 0.75f);
    CHECK(match_light > inv_light + 0.2f);

    // Retuning match_step on the environment moves the fill without new steps.
    dark_env.vars[ALIA_UI_DARK_MODE][ALIA_STYLE_VAR_MATCH_STEP] = 0.5f;
    CHECK(l_of(dark_env, match) > match_dark + 0.1f);

    char dump[512];
    int n = alia_color_program_snprint(dump, (int) sizeof(dump), steps, match);
    CHECK(n > 0);
    CHECK(std::strstr(dump, "LOAD_COLOR") != nullptr);
    CHECK(std::strstr(dump, "LOAD_VAR") != nullptr);
}

// Check that `spec` gives all of `role`, and that it gives it as `hex`.
static void
check_guessed(
    alia_palette_spec const& spec, alia_style_color_slot role, char const* hex)
{
    alia_oklch const expected
        = alia_oklch_from_srgb8(alia_srgb8_from_hex(hex));
    CAPTURE(hex);
    CHECK(spec.given[role] == ALIA_PALETTE_GIVEN_ALL);
    CHECK(spec.colors[role].l == expected.l);
    CHECK(spec.colors[role].c == expected.c);
    CHECK(spec.colors[role].h == expected.h);
}

TEST_CASE("guessing roles maps accents and neutrals")
{
    // four accents (a violet, a blue, a cyan and a muted red, from most to
    // least chromatic) and two grays, in no particular order
    alia_srgb8 const colors[] = {
        alia_srgb8_from_hex("08d9d6"),
        alia_srgb8_from_hex("252a34"),
        alia_srgb8_from_hex("b5544a"),
        alia_srgb8_from_hex("8338ec"),
        alia_srgb8_from_hex("eaeaea"),
        alia_srgb8_from_hex("3a86ff"),
    };
    alia_palette_spec spec;
    alia_palette_spec_init(&spec);
    alia_palette_spec_guess_roles(&spec, colors, 6);

    // The accents go to the accent roles in order of chroma. With no hint,
    // the palette is dark, so the darker gray is the page.
    check_guessed(spec, ALIA_STYLE_COLOR_PRIMARY, "8338ec");
    check_guessed(spec, ALIA_STYLE_COLOR_SECONDARY, "3a86ff");
    check_guessed(spec, ALIA_STYLE_COLOR_TERTIARY, "08d9d6");
    check_guessed(spec, ALIA_STYLE_COLOR_DANGER, "b5544a");
    check_guessed(spec, ALIA_STYLE_COLOR_SURFACE, "252a34");
    check_guessed(spec, ALIA_STYLE_COLOR_TEXT, "eaeaea");

    // The guessed primary is a vivid violet with too little contrast against
    // the near-black page, and completion says so. Nothing else is wrong.
    alia_palette pal = {};
    CHECK(
        alia_palette_complete(&pal, &spec)
        == ALIA_PALETTE_PROBLEM_LOW_ACCENT_CONTRAST);

    // With a light hint, the lighter gray is the page.
    alia_palette_spec_init(&spec);
    spec.lightness = ALIA_LIGHTNESS_HINT_LIGHT;
    alia_palette_spec_guess_roles(&spec, colors, 6);
    check_guessed(spec, ALIA_STYLE_COLOR_SURFACE, "eaeaea");
    check_guessed(spec, ALIA_STYLE_COLOR_TEXT, "252a34");
}

TEST_CASE("guessing roles prefers a red DANGER and reads only 8 colors")
{
    // Five accents are read. The fourth by chroma is the cyan, but the fifth
    // is a red, so it becomes DANGER. The ninth color, which would be the
    // primary if it were read, is ignored.
    alia_srgb8 const colors[] = {
        alia_srgb8_from_hex("8338ec"),
        alia_srgb8_from_hex("3a86ff"),
        alia_srgb8_from_hex("f9a826"),
        alia_srgb8_from_hex("08d9d6"),
        alia_srgb8_from_hex("b5544a"),
        alia_srgb8_from_hex("252a34"),
        alia_srgb8_from_hex("808080"),
        alia_srgb8_from_hex("eaeaea"),
        alia_srgb8_from_hex("ff00ff"),
    };
    alia_palette_spec spec;
    alia_palette_spec_init(&spec);
    alia_palette_spec_guess_roles(&spec, colors, 9);
    check_guessed(spec, ALIA_STYLE_COLOR_PRIMARY, "8338ec");
    check_guessed(spec, ALIA_STYLE_COLOR_SECONDARY, "3a86ff");
    check_guessed(spec, ALIA_STYLE_COLOR_TERTIARY, "f9a826");
    check_guessed(spec, ALIA_STYLE_COLOR_DANGER, "b5544a");
    // Of three grays, the darkest and the lightest are the page and the ink.
    check_guessed(spec, ALIA_STYLE_COLOR_SURFACE, "252a34");
    check_guessed(spec, ALIA_STYLE_COLOR_TEXT, "eaeaea");
}

TEST_CASE("guessing roles from grays")
{
    // When everything is gray, the gray closest to mid-gray is a quiet
    // primary, and the darkest and lightest are still the page and the ink.
    // No other accents are given.
    {
        alia_srgb8 const colors[] = {
            alia_srgb8_from_hex("f0f0f0"),
            alia_srgb8_from_hex("808080"),
            alia_srgb8_from_hex("202020"),
        };
        alia_palette_spec spec;
        alia_palette_spec_init(&spec);
        alia_palette_spec_guess_roles(&spec, colors, 3);
        check_guessed(spec, ALIA_STYLE_COLOR_PRIMARY, "808080");
        check_guessed(spec, ALIA_STYLE_COLOR_SURFACE, "202020");
        check_guessed(spec, ALIA_STYLE_COLOR_TEXT, "f0f0f0");
        CHECK(
            spec.given[ALIA_STYLE_COLOR_SECONDARY] == ALIA_PALETTE_GIVEN_NONE);
        CHECK(
            spec.given[ALIA_STYLE_COLOR_TERTIARY] == ALIA_PALETTE_GIVEN_NONE);
        CHECK(spec.given[ALIA_STYLE_COLOR_DANGER] == ALIA_PALETTE_GIVEN_NONE);
    }

    // A single gray is the primary, and it tints the page and the ink. It
    // also sets the page's lightness when it's on the page's side of
    // mid-gray.
    {
        alia_srgb8 const gray = alia_srgb8_from_hex("303438");
        alia_oklch const expected = alia_oklch_from_srgb8(gray);
        alia_palette_channels const tint
            = ALIA_PALETTE_GIVEN_C | ALIA_PALETTE_GIVEN_H;

        alia_palette_spec spec;
        alia_palette_spec_init(&spec);
        alia_palette_spec_guess_roles(&spec, &gray, 1);
        check_guessed(spec, ALIA_STYLE_COLOR_PRIMARY, "303438");
        check_guessed(spec, ALIA_STYLE_COLOR_SURFACE, "303438");
        CHECK(spec.given[ALIA_STYLE_COLOR_TEXT] == tint);
        CHECK(spec.colors[ALIA_STYLE_COLOR_TEXT].c == expected.c);
        CHECK(spec.colors[ALIA_STYLE_COLOR_TEXT].h == expected.h);

        alia_palette_spec_init(&spec);
        spec.lightness = ALIA_LIGHTNESS_HINT_LIGHT;
        alia_palette_spec_guess_roles(&spec, &gray, 1);
        CHECK(spec.given[ALIA_STYLE_COLOR_SURFACE] == tint);
        CHECK(spec.colors[ALIA_STYLE_COLOR_SURFACE].c == expected.c);
        CHECK(spec.colors[ALIA_STYLE_COLOR_SURFACE].h == expected.h);
        CHECK(spec.given[ALIA_STYLE_COLOR_TEXT] == tint);
    }
}

TEST_CASE("solid on-color is white or black vs the fill")
{
    alia_palette palette;
    std::memset(&palette, 0, sizeof(palette));
    palette.colors[ALIA_STYLE_COLOR_SURFACE]
        = alia_oklch_make(0.22f, 0.02f, 0.f);
    palette.colors[ALIA_STYLE_COLOR_TEXT] = alia_oklch_make(0.95f, 0.02f, 0.f);
    palette.colors[ALIA_STYLE_COLOR_PRIMARY]
        = alia_oklch_make(0.78f, 0.18f, 4.5f);

    alignas(alia_color_program_step) unsigned char storage[512];
    alia_bump_allocator bump;
    alia_bump_allocator_bind(
        &bump, storage, sizeof(storage), alia_grow_callback_none());
    alia_color_program_emitter emitter
        = alia_color_program_emitter_begin(&bump);

    alia_color_program_ref const label = emit(
        &emitter,
        role_solid_on_color(ALIA_STYLE_COLOR_PRIMARY, tone::match, 6.75f));

    alia_style_environment env = make_env(palette);
    alia_srgba8 const rgba = alia_color_program_resolve(
        &env.palette,
        vars_of(env),
        alia_color_program_emitter_steps(&emitter),
        label);
    alia_oklch const ink
        = alia_oklch_from_srgb8(alia_srgb8_make(rgba.r, rgba.g, rgba.b));
    CHECK(ink.l > 0.85f);
    CHECK(ink.c < 0.02f);
    palette.colors[ALIA_STYLE_COLOR_SURFACE]
        = alia_oklch_make(0.96f, 0.01f, 0.f);
    palette.colors[ALIA_STYLE_COLOR_TEXT] = alia_oklch_make(0.15f, 0.02f, 0.f);
    env.palette = palette;
    alia_srgba8 const light_rgba = alia_color_program_resolve(
        &env.palette,
        vars_of(env),
        alia_color_program_emitter_steps(&emitter),
        label);
    alia_oklch const light_ink = alia_oklch_from_srgb8(
        alia_srgb8_make(light_rgba.r, light_rgba.g, light_rgba.b));
    CHECK(light_ink.l < 0.05f);
    CHECK(light_ink.c < 0.02f);
}
