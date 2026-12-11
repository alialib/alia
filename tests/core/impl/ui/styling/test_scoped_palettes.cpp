#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/ids.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/palette_generation.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/work.h>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

#include <cstring>
#include <vector>

namespace {

bool
same_colors(alia_palette const& a, alia_palette const& b)
{
    return std::memcmp(a.colors, b.colors, sizeof(a.colors)) == 0;
}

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

// Give the root palette of `ui` real colors (so that elevating it changes
// something).
void
generate_root_palette(alia_ui_system* ui, alia_ui_lightness_mode mode)
{
    alia_palette palette = alia_ui_style_environment(ui)->palette;
    complete_default_palette(&palette, mode);
    alia_ui_set_palette(ui, &palette);
}

// what one pass saw inside an elevated scope
struct elevated_observation
{
    bool refresh;
    uint64_t root_serial;
    uint64_t serial;
    alia_palette colors;
};

} // namespace

TEST_CASE("the root palette starts as the default dark palette")
{
    alia::test::ui_system_rig rig({100, 100}, [](alia_ui_context*) {});
    // Completion only writes the core roles, and the rest start out zeroed.
    alia_palette expected = {};
    complete_default_palette(&expected, ALIA_UI_DARK_MODE);
    CHECK(same_colors(alia_ui_style_environment(rig.ui)->palette, expected));
}

TEST_CASE("palette push and pop")
{
    alia_palette pushed = {};
    complete_default_palette(&pushed, ALIA_UI_LIGHT_MODE);
    uint64_t const pushed_serial = 0x1234;

    int passes = 0;
    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* ctx) {
        ++passes;
        alia_style_context const* style = alia_ctx_style(ctx);

        // The root palette starts out active.
        alia_palette const* root = alia_palette_active(ctx);
        CHECK(root == &style->environment->palette);
        uint64_t const root_serial = alia_palette_active_serial(ctx);
        CHECK(root_serial != 0);
        alia_srgba8 const root_text = alia_text_color_active(ctx);
        alia_srgba8 const root_focus = alia_focus_color_active(ctx);
        // The root palette is dark, so it gets the dark vars.
        CHECK(style->vars == style->environment->vars[ALIA_UI_DARK_MODE]);

        alia_palette_push(ctx, &pushed, pushed_serial);
        CHECK(alia_palette_active(ctx) == &pushed);
        CHECK(alia_palette_active_serial(ctx) == pushed_serial);
        // The pushed palette is light, so it gets the light vars.
        CHECK(style->vars == style->environment->vars[ALIA_UI_LIGHT_MODE]);
        // The text and focus colors follow the pushed palette.
        CHECK(same_srgba(
            alia_text_color_active(ctx),
            alia_palette_color_srgba(&pushed, ALIA_STYLE_COLOR_TEXT)));
        CHECK(same_srgba(
            alia_focus_color_active(ctx),
            alia_palette_color_srgba(&pushed, ALIA_STYLE_COLOR_FOCUS)));
        alia_palette_pop(ctx);

        CHECK(alia_palette_active(ctx) == root);
        CHECK(alia_palette_active_serial(ctx) == root_serial);
        CHECK(style->vars == style->environment->vars[ALIA_UI_DARK_MODE]);
        CHECK(same_srgba(alia_text_color_active(ctx), root_text));
        CHECK(same_srgba(alia_focus_color_active(ctx), root_focus));
    });
    generate_root_palette(rig.ui, ALIA_UI_DARK_MODE);
    alia_ui_system_update(rig.ui);
    CHECK(passes > 0);
}

TEST_CASE("elevated palettes are cached until their inputs change")
{
    float delta_l = 0.075f;
    std::vector<elevated_observation> outer;
    std::vector<elevated_observation> inner;

    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* ctx) {
        bool const refresh = alia_is_refresh_pass(alia_ctx_kernel(ctx));
        uint64_t const root_serial = alia_palette_active_serial(ctx);

        alia_palette_push_elevated(ctx, delta_l);
        uint64_t const outer_serial = alia_palette_active_serial(ctx);
        outer.push_back(
            {refresh, root_serial, outer_serial, *alia_palette_active(ctx)});

        // A nested elevation derives from the outer one.
        alia_palette_push_elevated(ctx, delta_l);
        inner.push_back(
            {refresh,
             outer_serial,
             alia_palette_active_serial(ctx),
             *alia_palette_active(ctx)});
        alia_palette_pop(ctx);

        alia_palette_pop(ctx);
    });
    generate_root_palette(rig.ui, ALIA_UI_DARK_MODE);

    alia_palette const& root = alia_ui_style_environment(rig.ui)->palette;
    auto check_contents = [&](float delta) {
        alia_palette expected_outer;
        alia_palette_elevate(&expected_outer, &root, delta);
        alia_palette expected_inner;
        alia_palette_elevate(&expected_inner, &expected_outer, delta);
        CHECK(same_colors(outer.back().colors, expected_outer));
        CHECK(same_colors(inner.back().colors, expected_inner));
        CHECK(!same_colors(outer.back().colors, root));
    };

    alia_ui_system_update(rig.ui);
    REQUIRE(!outer.empty());
    check_contents(delta_l);
    uint64_t const first_outer = outer.back().serial;
    uint64_t const first_inner = inner.back().serial;
    // Each palette has its own serial number.
    CHECK(first_outer != outer.back().root_serial);
    CHECK(first_inner != first_outer);

    // With nothing changed, later passes (refresh or not) reuse the cached
    // palettes.
    size_t const seen = outer.size();
    alia_ui_system_update(rig.ui);
    alia_ui_system_update(rig.ui);
    REQUIRE(outer.size() > seen);
    for (size_t i = seen; i < outer.size(); ++i)
    {
        CHECK(outer[i].serial == first_outer);
        CHECK(inner[i].serial == first_inner);
    }

    // Changing the derivation recomputes both palettes on the next refresh.
    delta_l = 0.15f;
    alia_ui_mark_dirty(rig.ui);
    alia_ui_system_update(rig.ui);
    check_contents(delta_l);
    uint64_t const second_outer = outer.back().serial;
    uint64_t const second_inner = inner.back().serial;
    CHECK(second_outer != first_outer);
    CHECK(second_inner != first_inner);

    // Changing the root palette does the same.
    generate_root_palette(rig.ui, ALIA_UI_LIGHT_MODE);
    alia_ui_system_update(rig.ui);
    check_contents(delta_l);
    CHECK(outer.back().serial != second_outer);
    CHECK(inner.back().serial != second_inner);
    CHECK(outer.back().root_serial != outer[seen].root_serial);
}

TEST_CASE("elevated palettes only update on refresh passes")
{
    float delta_l = 0.075f;
    std::vector<elevated_observation> seen;

    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* ctx) {
        bool const refresh = alia_is_refresh_pass(alia_ctx_kernel(ctx));
        alia_palette_push_elevated(ctx, delta_l);
        seen.push_back(
            {refresh,
             0,
             alia_palette_active_serial(ctx),
             *alia_palette_active(ctx)});
        alia_palette_pop(ctx);
    });
    generate_root_palette(rig.ui, ALIA_UI_DARK_MODE);
    alia_ui_system_update(rig.ui);
    REQUIRE(!seen.empty());
    uint64_t const before = seen.back().serial;

    // A non-refresh pass after the derivation changes keeps the old palette.
    delta_l = 0.15f;
    seen.clear();
    rig.pointer_move(10.f, 10.f);
    alia_ui_set_state_tracking(rig.ui, ALIA_UI_STATE_TRACKED);
    alia_ui_system_update(rig.ui);
    bool saw_non_refresh = false;
    for (auto const& o : seen)
    {
        if (o.refresh)
            break;
        saw_non_refresh = true;
        CHECK(o.serial == before);
    }
    CHECK(saw_non_refresh);
}

TEST_CASE("root style setters")
{
    // what each pass saw
    struct observation
    {
        uint64_t palette_serial;
        alia_id_view paint;
        alia_srgba8 text;
    };
    std::vector<observation> seen;

    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* ctx) {
        seen.push_back(
            {alia_palette_active_serial(ctx),
             ctx->id.paint,
             alia_text_color_active(ctx)});
    });
    alia_ui_set_state_tracking(rig.ui, ALIA_UI_STATE_TRACKED);
    generate_root_palette(rig.ui, ALIA_UI_DARK_MODE);
    alia_ui_system_update(rig.ui);
    REQUIRE(!seen.empty());
    observation const first = seen.back();
    CHECK(!alia_ui_needs_tick(rig.ui));

    // Setting the palette to what it already is changes nothing.
    alia_palette same = alia_ui_style_environment(rig.ui)->palette;
    alia_ui_set_palette(rig.ui, &same);
    CHECK(!alia_ui_needs_tick(rig.ui));

    // Setting a different palette takes a new serial number and a new paint
    // ID, and the next refresh sees it.
    generate_root_palette(rig.ui, ALIA_UI_LIGHT_MODE);
    CHECK(alia_ui_needs_tick(rig.ui));
    seen.clear();
    alia_ui_system_update(rig.ui);
    REQUIRE(!seen.empty());
    observation const second = seen.back();
    CHECK(second.palette_serial != first.palette_serial);
    CHECK(!alia_id_view_equal(second.paint, first.paint));
    CHECK(same_srgba(
        second.text,
        alia_palette_color_srgba(
            &alia_ui_style_environment(rig.ui)->palette,
            ALIA_STYLE_COLOR_TEXT)));
    CHECK(!same_srgba(second.text, first.text));

    // Setting a var to its current value changes nothing.
    uint8_t const var = ALIA_STYLE_VAR_MATCH_STEP;
    float const value
        = alia_ui_style_environment(rig.ui)->vars[ALIA_UI_DARK_MODE][var];
    alia_ui_set_style_var_for_mode(rig.ui, ALIA_UI_DARK_MODE, var, value);
    CHECK(!alia_ui_needs_tick(rig.ui));

    // Changing a var takes a new paint ID but leaves the palette alone.
    alia_ui_set_style_var(rig.ui, var, value + 0.01f);
    CHECK(
        alia_ui_style_environment(rig.ui)->vars[ALIA_UI_DARK_MODE][var]
        == value + 0.01f);
    CHECK(alia_ui_needs_tick(rig.ui));
    seen.clear();
    alia_ui_system_update(rig.ui);
    REQUIRE(!seen.empty());
    CHECK(seen.back().palette_serial == second.palette_serial);
    CHECK(!alia_id_view_equal(seen.back().paint, second.paint));
}
