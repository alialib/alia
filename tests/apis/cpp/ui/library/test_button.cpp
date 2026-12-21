#include <alia/kernel/signals/adaptors.hpp>
#include <alia/test/ui/ui_system_rig.hpp>
#include <alia/ui/library/button.hpp>

#include <alia/abi/ui/library.h>
#include <alia/abi/ui/old_styling/style_catalog.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/work.h>

#include <doctest/doctest.h>

using namespace alia;

namespace {

// Run a pass (of whatever kind the system needs) on `ui`.
void
run_pass(alia_ui_system* ui)
{
    alia_ui_mark_dirty(ui);
    alia_ui_system_update(ui);
}

// what the most recent pass saw inside `with_button_variant`
struct observation
{
    alia_button_style const* style = nullptr;
    alia_button_style style_value{};
    alia_button_resolved_style const* resolved = nullptr;
    bool inside = false;
};

} // namespace

TEST_CASE("with_button_variant caches its resolution for each variant")
{
    button_variant variant{.chrome = button_chrome::filled};
    unsigned revision = 0;
    observation seen;

    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* raw) {
        ui_context ctx(raw);
        seen = observation{};
        // The variant's value ID is `revision`, so changes to `variant` are
        // only seen when `revision` changes.
        with_button_variant(ctx, ref_with_revision(variant, revision), [&] {
            seen.inside = true;
            seen.style = alia_button_style_active(ctx);
            seen.style_value = *seen.style;
            seen.resolved = alia_button_style_resolved_active(ctx);
        });
    });

    run_pass(rig.ui);
    REQUIRE(seen.inside);
    alia_button_resolved_style const* const resolved = seen.resolved;
    CHECK(resolved->paint.border_width == 0.f);

    // With nothing changed, later passes reuse the resolution.
    run_pass(rig.ui);
    CHECK(seen.resolved == resolved);

    // A change that the value ID doesn't reflect isn't resolved. (The style
    // itself is made again on every pass, so it does reflect the change.)
    variant.chrome = button_chrome::outline;
    run_pass(rig.ui);
    CHECK(seen.style_value.paint.border_width > 0.f);
    CHECK(seen.resolved->paint.border_width == 0.f);

    // Once the value ID changes, the style is resolved again.
    ++revision;
    run_pass(rig.ui);
    CHECK(seen.resolved->paint.border_width > 0.f);
}

TEST_CASE("with_button_variant follows the style environment")
{
    observation seen;

    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* raw) {
        ui_context ctx(raw);
        seen = observation{};
        with_button_variant(ctx, {.chrome = button_chrome::outline}, [&] {
            seen.inside = true;
            seen.resolved = alia_button_style_resolved_active(ctx);
        });
    });

    run_pass(rig.ui);
    REQUIRE(seen.inside);

    // The variant keeps the geometry of the active style, so a new default
    // shows up in its resolution.
    alia_button_style style = *static_cast<alia_button_style const*>(
        alia_style_default(rig.ui, ALIA_STYLE_BUTTON));
    style.padding_x += 5.f;
    alia_style_set_default(rig.ui, ALIA_STYLE_BUTTON, &style);
    run_pass(rig.ui);
    CHECK(seen.resolved->padding_x == style.padding_x);
    CHECK(seen.resolved->paint.border_width > 0.f);
}

TEST_CASE("with_button_variant without a value leaves the style alone")
{
    bool has_variant = false;
    observation seen;

    alia::test::ui_system_rig rig({100, 100}, [&](alia_ui_context* raw) {
        ui_context ctx(raw);
        seen = observation{};
        auto variant = mask(
            value(button_variant{.chrome = button_chrome::outline}),
            has_variant);
        with_button_variant(ctx, variant, [&] {
            seen.inside = true;
            seen.style = alia_button_style_active(ctx);
            seen.resolved = alia_button_style_resolved_active(ctx);
        });
    });

    run_pass(rig.ui);
    REQUIRE(seen.inside);
    CHECK(
        static_cast<void const*>(seen.style)
        == alia_style_default(rig.ui, ALIA_STYLE_BUTTON));
    CHECK(seen.resolved->paint.border_width == 0.f);

    // The variant can come and go.
    has_variant = true;
    run_pass(rig.ui);
    CHECK(seen.resolved->paint.border_width > 0.f);
    has_variant = false;
    run_pass(rig.ui);
    CHECK(
        static_cast<void const*>(seen.style)
        == alia_style_default(rig.ui, ALIA_STYLE_BUTTON));
    CHECK(seen.resolved->paint.border_width == 0.f);
}
