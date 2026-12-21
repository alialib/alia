#include <alia/abi/kernel/events.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/abi/ui/old_styling/palette_generation.h>
#include <alia/abi/ui/old_styling/style_catalog.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/work.h>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

namespace {

bool
same_srgba(alia_srgba8 a, alia_srgba8 b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// Complete the default palette for `mode` into `out`.
void
complete_default_palette(alia_palette* out, alia_ui_lightness_mode mode)
{
    alia_palette_spec spec;
    alia_palette_spec_init(&spec);
    spec.lightness = mode == ALIA_UI_DARK_MODE ? ALIA_LIGHTNESS_HINT_DARK
                                               : ALIA_LIGHTNESS_HINT_LIGHT;
    alia_palette_complete(out, &spec);
}

// Give the root palette of `ui` real colors.
void
generate_root_palette(alia_ui_system* ui, alia_ui_lightness_mode mode)
{
    alia_palette palette = alia_ui_style_environment(ui)->palette;
    complete_default_palette(&palette, mode);
    alia_ui_set_palette(ui, &palette);
}

// style for a third-party test slot
struct test_style
{
    float size;
};

// resolution of `test_style`
struct test_resolved_style
{
    float size;
    alia_srgba8 primary;
    float match_step;
};

void
generate_test_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    (void) seeds;
    (void) emitter;
    static_cast<test_style*>(out)->size = 10.f;
}

// Resolve a `test_style`, counting the calls in `user_data` (an `int`).
void
resolve_test_style(
    void* user_data,
    void* out,
    void const* style,
    alia_palette const* palette,
    float const* vars)
{
    ++*static_cast<int*>(user_data);
    auto* resolved = static_cast<test_resolved_style*>(out);
    resolved->size = static_cast<test_style const*>(style)->size;
    resolved->primary
        = alia_palette_color_srgba(palette, ALIA_STYLE_COLOR_PRIMARY);
    resolved->match_step = vars[ALIA_STYLE_VAR_MATCH_STEP];
}

// Add the test slot to `ui`, with a resolver that counts its calls in
// `resolutions`, and return its ID.
alia_style_slot_id
add_test_slot(alia_ui_system* ui, int* resolutions)
{
    alia_style_slot_id const slot = alia_style_slot_add(
        ui, sizeof(test_style), alignof(test_style), generate_test_style, 0);
    alia_style_slot_set_resolver(
        ui,
        slot,
        sizeof(test_resolved_style),
        alignof(test_resolved_style),
        resolve_test_style,
        resolutions);
    alia_style_generate_defaults(ui, nullptr);
    return slot;
}

test_resolved_style const*
resolved_test_style(alia_ui_context* ctx, alia_style_slot_id slot)
{
    return static_cast<test_resolved_style const*>(
        alia_style_resolved_active(ctx, slot));
}

// Run a pass (of whatever kind the system needs) on `ui`.
void
run_pass(alia_ui_system* ui)
{
    alia_ui_mark_dirty(ui);
    alia_ui_system_update(ui);
}

} // namespace

TEST_CASE("resolved styles are cached for each palette scope")
{
    int resolutions = 0;
    alia_style_slot_id slot = 0;

    alia_palette pushed = {};
    complete_default_palette(&pushed, ALIA_UI_LIGHT_MODE);
    uint64_t pushed_serial = 0x1234;

    // what the most recent pass saw
    struct observation
    {
        test_resolved_style const* root;
        test_resolved_style root_value;
        test_resolved_style const* pushed;
        test_resolved_style pushed_value;
        test_resolved_style const* elevated;
    };
    observation seen = {};
    int passes = 0;

    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* ctx) {
        ++passes;
        seen.root = resolved_test_style(ctx, slot);
        seen.root_value = *seen.root;

        alia_palette_push(ctx, &pushed, pushed_serial);
        seen.pushed = resolved_test_style(ctx, slot);
        seen.pushed_value = *seen.pushed;
        // A second request in the same scope is served from the cache.
        CHECK(resolved_test_style(ctx, slot) == seen.pushed);
        alia_palette_pop(ctx);

        // Popping the scope restores the parent's entries untouched.
        CHECK(resolved_test_style(ctx, slot) == seen.root);

        alia_palette_push_elevated(ctx, 0.1f);
        seen.elevated = resolved_test_style(ctx, slot);
        alia_palette_pop(ctx);
    });
    slot = add_test_slot(rig.ui, &resolutions);
    generate_root_palette(rig.ui, ALIA_UI_DARK_MODE);

    alia_style_environment const* env = alia_ui_style_environment(rig.ui);

    run_pass(rig.ui);
    REQUIRE(passes > 0);
    // Each scope resolved the style. (A new scope can resolve it more than
    // once on its first passes, since substrate discovery gives it a
    // temporary record.)
    CHECK(resolutions >= 3);
    int const baseline = resolutions;
    CHECK(seen.root_value.size == 10.f);
    CHECK(same_srgba(
        seen.root_value.primary,
        alia_palette_color_srgba(&env->palette, ALIA_STYLE_COLOR_PRIMARY)));
    CHECK(same_srgba(
        seen.pushed_value.primary,
        alia_palette_color_srgba(&pushed, ALIA_STYLE_COLOR_PRIMARY)));

    // With nothing changed, later passes reuse the resolutions.
    test_resolved_style const* const root = seen.root;
    test_resolved_style const* const in_pushed = seen.pushed;
    test_resolved_style const* const in_elevated = seen.elevated;
    run_pass(rig.ui);
    run_pass(rig.ui);
    CHECK(resolutions == baseline);
    CHECK(seen.root == root);
    CHECK(seen.pushed == in_pushed);
    CHECK(seen.elevated == in_elevated);

    // A style var affects every scope.
    uint8_t const var = ALIA_STYLE_VAR_MATCH_STEP;
    float const step = env->vars[ALIA_UI_DARK_MODE][var] + 0.01f;
    alia_ui_set_style_var(rig.ui, var, step);
    run_pass(rig.ui);
    CHECK(resolutions == baseline + 3);
    CHECK(seen.root_value.match_step == step);
    CHECK(seen.pushed_value.match_step == step);

    // A new pushed palette only affects its own scope.
    complete_default_palette(&pushed, ALIA_UI_DARK_MODE);
    pushed_serial = 0x5678;
    run_pass(rig.ui);
    CHECK(resolutions == baseline + 4);
    CHECK(same_srgba(
        seen.pushed_value.primary,
        alia_palette_color_srgba(&pushed, ALIA_STYLE_COLOR_PRIMARY)));

    // A new default style affects every scope.
    test_style style
        = *static_cast<test_style const*>(alia_style_default(rig.ui, slot));
    style.size = 20.f;
    alia_style_set_default(rig.ui, slot, &style);
    run_pass(rig.ui);
    CHECK(resolutions == baseline + 7);
    CHECK(seen.root_value.size == 20.f);
    CHECK(seen.pushed_value.size == 20.f);

    // So does a new root palette.
    generate_root_palette(rig.ui, ALIA_UI_LIGHT_MODE);
    run_pass(rig.ui);
    CHECK(resolutions == baseline + 10);
    CHECK(same_srgba(
        seen.root_value.primary,
        alia_palette_color_srgba(&env->palette, ALIA_STYLE_COLOR_PRIMARY)));
}

TEST_CASE("style overrides are cached")
{
    int resolutions = 0;
    alia_style_slot_id slot = 0;

    alia_palette pushed = {};
    complete_default_palette(&pushed, ALIA_UI_LIGHT_MODE);

    test_style override_style = {5.f};
    uint32_t override_revision = 1;

    // what the most recent pass saw
    struct observation
    {
        test_resolved_style const* root;
        test_resolved_style root_value;
        test_resolved_style const* overridden;
        test_resolved_style overridden_value;
        test_resolved_style const* nested;
        test_resolved_style nested_value;
    };
    observation seen = {};
    int passes = 0;

    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* ctx) {
        ++passes;
        void const* const default_style = alia_style_default(rig.ui, slot);
        uint64_t const outside = alia_style_environment_active_serial(ctx);
        seen.root = resolved_test_style(ctx, slot);
        seen.root_value = *seen.root;

        alia_style_override_push(
            ctx,
            alia_style_override_use(ctx),
            slot,
            &override_style,
            alia_id_make_u32(override_revision));
        // The override is part of the environment.
        CHECK(alia_style_environment_active_serial(ctx) != outside);
        CHECK(alia_style_active(ctx, slot) == &override_style);
        seen.overridden = resolved_test_style(ctx, slot);
        seen.overridden_value = *seen.overridden;
        CHECK(resolved_test_style(ctx, slot) == seen.overridden);

        // Within a palette push, the override is resolved for the pushed
        // palette, and the pushed scope's table caches that.
        alia_palette_push(ctx, &pushed, 0x1234);
        seen.nested = resolved_test_style(ctx, slot);
        seen.nested_value = *seen.nested;
        CHECK(resolved_test_style(ctx, slot) == seen.nested);
        alia_palette_pop(ctx);

        CHECK(resolved_test_style(ctx, slot) == seen.overridden);
        alia_style_override_pop(ctx);

        // Popping the override restores the environment, and the cached entry
        // for the slot is untouched by the override.
        CHECK(alia_style_environment_active_serial(ctx) == outside);
        CHECK(alia_style_active(ctx, slot) == default_style);
        CHECK(resolved_test_style(ctx, slot) == seen.root);
    });
    slot = add_test_slot(rig.ui, &resolutions);
    generate_root_palette(rig.ui, ALIA_UI_DARK_MODE);

    alia_style_environment const* env = alia_ui_style_environment(rig.ui);

    run_pass(rig.ui);
    REQUIRE(passes > 0);
    // Each scope resolved the style (perhaps more than once, as above).
    CHECK(resolutions >= 3);
    int const baseline = resolutions;
    CHECK(seen.root_value.size == 10.f);
    CHECK(seen.overridden_value.size == 5.f);
    CHECK(same_srgba(
        seen.overridden_value.primary,
        alia_palette_color_srgba(&env->palette, ALIA_STYLE_COLOR_PRIMARY)));
    CHECK(seen.nested_value.size == 5.f);
    CHECK(same_srgba(
        seen.nested_value.primary,
        alia_palette_color_srgba(&pushed, ALIA_STYLE_COLOR_PRIMARY)));

    // With nothing changed, later passes reuse the resolutions.
    test_resolved_style const* const overridden = seen.overridden;
    test_resolved_style const* const nested = seen.nested;
    run_pass(rig.ui);
    run_pass(rig.ui);
    CHECK(resolutions == baseline);
    CHECK(seen.overridden == overridden);
    CHECK(seen.nested == nested);

    // A new override ID affects the override and the scopes within it,
    // but not the scope around it.
    override_style.size = 6.f;
    override_revision = 2;
    run_pass(rig.ui);
    CHECK(resolutions == baseline + 2);
    CHECK(seen.root_value.size == 10.f);
    CHECK(seen.overridden_value.size == 6.f);
    CHECK(seen.nested_value.size == 6.f);

    // A style var affects all of them.
    uint8_t const var = ALIA_STYLE_VAR_MATCH_STEP;
    float const step = env->vars[ALIA_UI_DARK_MODE][var] + 0.01f;
    alia_ui_set_style_var(rig.ui, var, step);
    run_pass(rig.ui);
    CHECK(resolutions == baseline + 5);
    CHECK(seen.overridden_value.match_step == step);
    CHECK(seen.nested_value.match_step == step);
}

TEST_CASE("built-in widgets have resolvers")
{
    int passes = 0;
    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* ctx) {
        ++passes;
        alia_palette const* palette = alia_palette_active(ctx);
        float const* vars = alia_ctx_style(ctx)->vars;

        alia_checkbox_resolved_style checkbox;
        alia_checkbox_style_resolve(
            &checkbox, alia_checkbox_style_active(ctx), palette, vars);
        alia_checkbox_resolved_style const* cached
            = alia_checkbox_style_resolved_active(ctx);
        CHECK(
            same_srgba(cached->checked.fill.rest, checkbox.checked.fill.rest));
        CHECK(same_srgba(
            cached->checked.fill.disabled, checkbox.checked.fill.disabled));
        CHECK(same_srgba(cached->highlight, checkbox.highlight));
        CHECK(cached->box_size == alia_checkbox_style_active(ctx)->box_size);

        // Each state of a resolved responsive color matches resolving the
        // program for that state.
        alia_button_style const* button = alia_button_style_active(ctx);
        alia_button_resolved_style const* resolved_button
            = alia_button_style_resolved_active(ctx);
        alia_interaction_status_t const statuses[]
            = {0,
               ALIA_INTERACTION_STATUS_HOVERED,
               ALIA_INTERACTION_STATUS_ACTIVE,
               ALIA_INTERACTION_STATUS_DISABLED};
        for (alia_interaction_status_t status : statuses)
        {
            CHECK(same_srgba(
                alia_resolved_responsive_color_pick(
                    &resolved_button->label, status),
                alia_responsive_color_program_resolve(
                    palette, vars, button->steps, &button->label, status)));
            CHECK(same_srgba(
                alia_resolved_responsive_color_pick(
                    &resolved_button->paint.fill, status),
                alia_responsive_color_program_resolve(
                    palette,
                    vars,
                    button->steps,
                    &button->paint.fill,
                    status)));
        }
    });
    generate_root_palette(rig.ui, ALIA_UI_DARK_MODE);
    run_pass(rig.ui);
    CHECK(passes > 0);
}
