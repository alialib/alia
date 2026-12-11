#include <alia/platform/shell.h>

#include <alia/abi/base/geometry/edge_offsets.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/system/api.h>
#include <alia/impl/events.hpp>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace {

// A test rig that runs an app's controller through the shell. The surface is
// 400x300. The UI system is created after the shell is configured and
// destroyed before the shell.
struct shell_test_rig
{
    std::function<void(alia_ui_context*)> app;
    alia_shell* shell = nullptr;
    std::unique_ptr<alia::test::ui_system_rig> rig;

    shell_test_rig(
        alia_shell_config config, std::function<void(alia_ui_context*)> app_fn)
        : app(std::move(app_fn)), shell(alia_shell_create())
    {
        REQUIRE(shell != nullptr);
        alia_shell_set_controller(
            shell,
            alia_ui_controller{.fn = app_thunk, .user_data = this},
            config);
        rig = std::make_unique<alia::test::ui_system_rig>(
            alia_vec2i{400, 300}, [this](alia_ui_context* ctx) {
                alia_ui_controller const outer
                    = alia_shell_ui_controller(shell);
                outer.fn(outer.user_data, ctx);
            });
    }

    ~shell_test_rig()
    {
        rig.reset();
        alia_shell_destroy(shell);
    }

    shell_test_rig(shell_test_rig const&) = delete;
    shell_test_rig&
    operator=(shell_test_rig const&)
        = delete;

    // Run a frame (which places the layout and runs a pass that reads it).
    void
    frame()
    {
        alia_ui_system_update(rig->ui);
        alia_ui_build_display_list(rig->ui, ALIA_OUTPUT_ELEMENTS);
    }

    static void
    app_thunk(void* user_data, alia_ui_context* ctx)
    {
        static_cast<shell_test_rig*>(user_data)->app(ctx);
    }
};

// shell configuration without the underlay or zoom shortcuts, which these
// tests don't need
alia_shell_config
plain_config()
{
    alia_shell_config config = {};
    config.underlay = ALIA_SHELL_OFF;
    config.zoom = ALIA_SHELL_ZOOM_OFF;
    return config;
}

// Emit a leaf of the given size with no spacing, and record its box in `box`.
void
flush_leaf(
    alia_ui_context* ctx,
    alia_vec2f size,
    alia_layout_flags_t flags,
    alia_box* box)
{
    if (alia::is_refresh_event(*ctx))
    {
        alia_layout_leaf_emit(
            ctx, alia_layout_content_metrics_make(size), flags | ALIA_FLUSH);
        return;
    }
    *box = alia_layout_consume_box(ctx);
}

bool
box_is(alia_box const& box, float x, float y, float width, float height)
{
    return box.min.x == doctest::Approx(x) && box.min.y == doctest::Approx(y)
        && box.size.x == doctest::Approx(width)
        && box.size.y == doctest::Approx(height);
}

} // namespace

TEST_CASE("shell: top-level nodes stack at their natural heights")
{
    alia_box first = {};
    alia_box second = {};
    shell_test_rig shell(plain_config(), [&](alia_ui_context* ctx) {
        flush_leaf(ctx, {100.f, 20.f}, ALIA_DEFAULT_LAYOUT, &first);
        flush_leaf(ctx, {100.f, 30.f}, ALIA_DEFAULT_LAYOUT, &second);
    });
    shell.frame();
    CHECK(box_is(first, 0.f, 0.f, 100.f, 20.f));
    CHECK(box_is(second, 0.f, 20.f, 100.f, 30.f));
}

TEST_CASE("shell: a growing top-level node fills the surface")
{
    alia_box box = {};
    shell_test_rig shell(plain_config(), [&](alia_ui_context* ctx) {
        flush_leaf(ctx, {100.f, 20.f}, ALIA_GROW | ALIA_FILL, &box);
    });
    shell.frame();
    CHECK(box_is(box, 0.f, 0.f, 400.f, 300.f));
}

TEST_CASE("shell: the surface padding surrounds the content")
{
    alia_shell_config config = plain_config();
    config.surface_padding = alia_edge_offsets_make_uniform(10.f);
    alia_box box = {};
    shell_test_rig shell(config, [&](alia_ui_context* ctx) {
        flush_leaf(ctx, {100.f, 20.f}, ALIA_GROW | ALIA_FILL, &box);
    });
    shell.frame();
    CHECK(box_is(box, 10.f, 10.f, 380.f, 280.f));
}
