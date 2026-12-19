#include <alia/abi/base/object.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/layout/detached.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/input_processing.h>
#include <alia/abi/ui/system/work.h>
#include <alia/impl/events.hpp>
#include <alia/ui/system/object.h>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

#include <chrono>
#include <functional>
#include <thread>

namespace {

// A test rig for scroll views on a GPU surface. It doesn't render anything.
// By default, it only builds element display lists, which is enough for input
// to be routed and for scroll offsets to be observed. Tests that need to see
// what scrollbars would paint can ask for draw commands too.
struct scroll_test_rig : alia::test::ui_system_rig
{
    alia_output_flags_t outputs = ALIA_OUTPUT_ELEMENTS;

    scroll_test_rig(
        alia_vec2i size, std::function<void(alia_ui_context*)> controller_fn)
        : ui_system_rig(size, std::move(controller_fn))
    {
        frame();
    }

    void
    frame()
    {
        alia_ui_system_update(ui);
        alia_ui_build_display_list(ui, outputs);
    }

    // Get the scroll offset of the only scroll container.
    alia_vec2f
    offset() const
    {
        alia_display_list const* list
            = alia_ui_latest_display_list(ui, ALIA_OUTPUT_ELEMENTS);
        REQUIRE(list != nullptr);
        REQUIRE(list->scroll_count == 1);
        return list->scrolls[0].offset;
    }

    // Click at (`x`, `y`) and run a frame.
    void
    click(float x, float y)
    {
        pointer_down(x, y);
        pointer_up(x, y);
        frame();
    }

    // Drag from (`x0`, `y0`) to (`x1`, `y1`), running a frame at each step.
    void
    drag(float x0, float y0, float x1, float y1)
    {
        pointer_down(x0, y0);
        frame();
        pointer_move(x1, y1);
        frame();
        pointer_up(x1, y1);
        frame();
    }
};

// Emit a leaf of the given size.
void
fixed_leaf(alia_ui_context* ctx, alia_vec2f size)
{
    alia_element_use_id(alia_ctx_kernel(ctx));
    if (alia::is_refresh_event(*ctx))
    {
        alia_layout_leaf_emit(
            ctx, alia_layout_content_metrics_make(size), ALIA_FILL_X);
        return;
    }
    alia_layout_consume_box(ctx);
}

// The views in these tests are 300x200 with a 1000-pixel leaf, which has the
// default margin of 10 pixels on each side, so there are 1020 pixels of
// content. With the default style, the vertical scrollbar is in a 12-pixel
// gutter on the right, the content can scroll by 820 pixels, and the thumb is
// about 39.2 pixels long with about 160.8 pixels of travel.
void
tall_view(alia_ui_context* ctx)
{
    alia_scroll_view_begin(
        ctx,
        alia_scroll_view_use(ctx),
        ALIA_GROW,
        ALIA_SCROLL_VIEW_Y,
        nullptr);
    fixed_leaf(ctx, {100.f, 1000.f});
    alia_scroll_view_end(ctx);
}

} // namespace

TEST_CASE("scroll view: scroll input moves the content")
{
    scroll_test_rig rig({300, 200}, tall_view);
    CHECK(rig.offset().y == doctest::Approx(0.f));

    alia_ui_enqueue_mouse_motion(rig.ui, {100.f, 100.f});
    alia_ui_enqueue_scroll(rig.ui, {100.f, 100.f}, {0.f, 50.f});
    rig.frame();
    CHECK(rig.offset().y == doctest::Approx(50.f));

    // The offset is clamped to the content.
    alia_ui_enqueue_scroll(rig.ui, {100.f, 100.f}, {0.f, 5000.f});
    rig.frame();
    CHECK(rig.offset().y == doctest::Approx(820.f));
}

TEST_CASE("scroll view: a scrolled view is modified state")
{
    // The view is in a conditional that only retains modified content.
    bool shown = true;
    alia_substrate_block_type_slot slot = {};
    scroll_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_kernel_context* kernel = alia_ctx_kernel(ctx);
        alia_substrate_conditional conditional;
        alia_substrate_begin_conditional(
            kernel,
            &conditional,
            ALIA_SUBSTRATE_RETAIN_MODIFIED,
            ALIA_SITE(nullptr));
        if (shown)
        {
            alia_substrate_take_branch(
                kernel, &conditional, 0, &slot, ALIA_SITE(nullptr));
            tall_view(ctx);
        }
        alia_substrate_end_conditional(kernel, &conditional);
    });
    rig.frame();

    // Hide the view and show it again.
    auto toggle = [&] {
        for (bool value : {false, true})
        {
            shown = value;
            alia_ui_mark_dirty(rig.ui);
            rig.frame();
        }
        rig.frame();
    };
    // Get the ID of the view, which only stays the same if the view is
    // retained.
    auto view_id = [&] {
        alia_display_list const* list
            = alia_ui_latest_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
        REQUIRE(list != nullptr);
        REQUIRE(list->scroll_count == 1);
        return list->scrolls[0].id.instance;
    };

    // A view that was never scrolled isn't retained.
    alia_instance_id const original = view_id();
    toggle();
    alia_instance_id const recreated = view_id();
    CHECK_FALSE(alia_instance_id_equal(original, recreated));

    // A scrolled view is retained, and it comes back where it was.
    alia_ui_enqueue_mouse_motion(rig.ui, {100.f, 100.f});
    alia_ui_enqueue_scroll(rig.ui, {100.f, 100.f}, {0.f, 50.f});
    rig.frame();
    CHECK(rig.offset().y == doctest::Approx(50.f));
    toggle();
    CHECK(alia_instance_id_equal(view_id(), recreated));
    CHECK(rig.offset().y == doctest::Approx(50.f));

    // Scrolling back to the start makes it unmodified again.
    alia_ui_enqueue_scroll(rig.ui, {100.f, 100.f}, {0.f, -50.f});
    rig.frame();
    toggle();
    CHECK_FALSE(alia_instance_id_equal(view_id(), recreated));
}

TEST_CASE("scroll view: it can come and go around its content")
{
    // The container's fields are in a conditional block that ends before the
    // content, so the content stays in the surrounding block (and keeps its
    // state) whether or not there's a container around it.
    bool with_scrollbars = false;
    SUBCASE("as a region alone")
    {
    }
    SUBCASE("as a whole view")
    {
        with_scrollbars = true;
    }

    static constexpr alia_substrate_field_type content_state_type
        = ALIA_FIELD_TYPE(
            int,
            nullptr,
            "content_state",
            ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_STATE);

    bool scrollable = true;
    int* content_state = nullptr;
    alia_substrate_block_type_slot slot = {};
    scroll_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_kernel_context* kernel = alia_ctx_kernel(ctx);
        alia_scroll_region_handle region = {};
        alia_scroll_view_handle view = {};
        alia_substrate_conditional conditional;
        alia_substrate_begin_conditional(
            kernel,
            &conditional,
            ALIA_SUBSTRATE_RETAIN_ALL,
            ALIA_SITE(nullptr));
        if (scrollable)
        {
            alia_substrate_take_branch(
                kernel, &conditional, 0, &slot, ALIA_SITE(nullptr));
            if (with_scrollbars)
                view = alia_scroll_view_use(ctx);
            else
                region = alia_scroll_region_use(ctx);
        }
        alia_substrate_end_conditional(kernel, &conditional);

        if (scrollable && with_scrollbars)
        {
            alia_scroll_view_begin(
                ctx, view, ALIA_GROW, ALIA_SCROLL_VIEW_Y, nullptr);
        }
        else if (scrollable)
        {
            alia_scroll_region_config const config
                = {.flags = ALIA_SCROLL_VIEW_Y,
                   .gutter = 0.f,
                   .minimum_length = 20.f,
                   .line_size = 40.f,
                   .scroll_sensitivity = 1.f,
                   .native_scrollbars = nullptr};
            alia_scroll_region_begin(ctx, region, ALIA_GROW, &config);
        }
        content_state = static_cast<int*>(
            alia_substrate_use(kernel, &content_state_type, ALIA_SITE(nullptr))
                .ptr);
        fixed_leaf(ctx, {100.f, 1000.f});
        if (scrollable && with_scrollbars)
            alia_scroll_view_end(ctx);
        else if (scrollable)
            alia_scroll_region_end(ctx);
    });
    auto set_scrollable = [&](bool value) {
        scrollable = value;
        alia_ui_mark_dirty(rig.ui);
        rig.frame();
        rig.frame();
    };
    rig.frame();

    *content_state = 12;
    int* const original = content_state;
    alia_ui_enqueue_mouse_motion(rig.ui, {100.f, 100.f});
    alia_ui_enqueue_scroll(rig.ui, {100.f, 100.f}, {0.f, 50.f});
    rig.frame();
    CHECK(rig.offset().y == doctest::Approx(50.f));

    set_scrollable(false);
    alia_display_list const* list
        = alia_ui_latest_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    REQUIRE(list != nullptr);
    CHECK(list->scroll_count == 0);
    CHECK(content_state == original);
    CHECK(*content_state == 12);

    // The container comes back with its offset, and it still works.
    set_scrollable(true);
    CHECK(content_state == original);
    CHECK(*content_state == 12);
    CHECK(rig.offset().y == doctest::Approx(50.f));
    alia_ui_enqueue_scroll(rig.ui, {100.f, 100.f}, {0.f, 10.f});
    rig.frame();
    CHECK(rig.offset().y == doctest::Approx(60.f));
}

TEST_CASE("scroll view: clicking the track pages")
{
    scroll_test_rig rig({300, 200}, tall_view);

    // Below the thumb, so it pages down by the height of the view.
    rig.click(292.f, 150.f);
    CHECK(rig.offset().y == doctest::Approx(200.f));

    // The thumb is now at 40-80, so clicking above it pages back up.
    rig.click(292.f, 20.f);
    CHECK(rig.offset().y == doctest::Approx(0.f));
}

TEST_CASE("scroll view: dragging the thumb scrolls proportionally")
{
    scroll_test_rig rig({300, 200}, tall_view);

    // Moving the thumb by 80 pixels scrolls by 80 pixels' share of its travel.
    float const travel = 200.f - 200.f * 200.f / 1020.f;
    rig.drag(292.f, 10.f, 292.f, 90.f);
    CHECK(rig.offset().y == doctest::Approx(80.f * 820.f / travel));

    // The thumb stops at the end of its travel.
    rig.drag(292.f, 100.f, 292.f, 500.f);
    CHECK(rig.offset().y == doctest::Approx(820.f));
}

TEST_CASE("scroll view: a scrollbar can come before its region")
{
    // Anything that has the region's handle can scroll it, so a scrollbar
    // along the left edge can come before the region that it scrolls.
    alia_scrollbar_config const config = {
        .button_length = 0.f, .minimum_thumb_length = 20.f, .line_size = 40.f};
    scroll_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_scroll_region_handle const region = alia_scroll_region_use(ctx);
        alia_scrollbar scrollbar;
        alia_scrollbar_do(
            ctx,
            alia_scrollbar_use(ctx),
            region,
            1,
            {{0.f, 0.f}, {15.f, 200.f}},
            &config,
            &scrollbar);
        alia_scroll_region_config const region_config
            = {.flags = ALIA_SCROLL_VIEW_Y,
               .gutter = 0.f,
               .minimum_length = 20.f,
               .line_size = 40.f,
               .scroll_sensitivity = 1.f,
               .native_scrollbars = nullptr};
        alia_scroll_region_begin(ctx, region, ALIA_GROW, &region_config);
        fixed_leaf(ctx, {100.f, 1000.f});
        alia_scroll_region_end(ctx);
    });
    // The scrollbar only knows the content once the region has been placed.
    rig.frame();

    // There's no gutter, so the view is 200 pixels tall with the same thumb
    // as in the other tests.
    float const travel = 200.f - 200.f * 200.f / 1020.f;
    rig.drag(7.f, 10.f, 7.f, 90.f);
    CHECK(rig.offset().y == doctest::Approx(80.f * 820.f / travel));
}

TEST_CASE("scroll view: arrow buttons scroll by lines")
{
    // This uses the separate parts so that it can turn on the buttons, which
    // are 15 pixels long at each end of the gutter.
    alia_scrollbar_config const config
        = {.button_length = 15.f,
           .minimum_thumb_length = 20.f,
           .line_size = 40.f};
    scroll_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_scroll_region_config const region_config
            = {.flags = ALIA_SCROLL_VIEW_Y,
               .gutter = 15.f,
               .minimum_length = 20.f,
               .line_size = 40.f,
               .scroll_sensitivity = 1.f,
               .native_scrollbars = nullptr};
        alia_scroll_region_handle const region = alia_scroll_region_use(ctx);
        alia_scroll_region_begin(ctx, region, ALIA_GROW, &region_config);
        fixed_leaf(ctx, {100.f, 1000.f});
        alia_scroll_region_end(ctx);
        alia_scrollbar scrollbar;
        alia_scrollbar_do(
            ctx,
            alia_scrollbar_use(ctx),
            region,
            1,
            alia_scroll_gutter_box(region, 1),
            &config,
            &scrollbar);
    });

    rig.click(292.f, 192.f);
    CHECK(rig.offset().y == doctest::Approx(40.f));
    rig.click(292.f, 192.f);
    CHECK(rig.offset().y == doctest::Approx(80.f));
    rig.click(292.f, 7.f);
    CHECK(rig.offset().y == doctest::Approx(40.f));

    // The buttons take their room from the track, so the thumb (which is now
    // at the top of its travel) starts below the top button.
    rig.click(292.f, 7.f);
    rig.drag(292.f, 20.f, 292.f, 60.f);
    float const track = 200.f - 2 * 15.f;
    float const travel = track - 200.f * track / 1020.f;
    CHECK(rig.offset().y == doctest::Approx(40.f * 820.f / travel));
}

TEST_CASE("scroll view: overlay scrollbars cover the content")
{
    scroll_test_rig rig({300, 200}, tall_view);
    alia_scrollbar_style style = *alia_scrollbar_style_default(rig.ui);
    style.overlay = true;
    alia_style_set_default(rig.ui, ALIA_STYLE_SCROLLBAR, &style);
    rig.frame();

    // The scrollbar is over the right edge of the view and takes input ahead
    // of the content.
    rig.click(295.f, 150.f);
    CHECK(rig.offset().y == doctest::Approx(200.f));

    // There's no gutter, so the content is as wide as the view.
    alia_display_list const* list
        = alia_ui_latest_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    CHECK(list->scrolls[0].viewport.size.x == doctest::Approx(300.f));
}

TEST_CASE("scroll view: scrollbars can hide while idle")
{
    // The scrollbar hides after it's been idle for 100 ms, with no
    // transitions. (Note that a smoothed value still lags its target by one
    // pass.)
    auto const idle_delay = std::chrono::milliseconds(100);
    alia_scrollbar_config const config
        = {.button_length = 0.f,
           .minimum_thumb_length = 20.f,
           .line_size = 40.f,
           .overlay = true,
           .auto_hide = true,
           .idle_delay = std::chrono::nanoseconds(idle_delay).count(),
           .transition = {alia_linear_curve, 0}};
    alia_scrollbar latest = {};
    bool has_scrollbar = true;
    scroll_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_scroll_region_config const region_config
            = {.flags = ALIA_SCROLL_VIEW_Y,
               .gutter = 0.f,
               .minimum_length = 20.f,
               .line_size = 40.f,
               .scroll_sensitivity = 1.f,
               .native_scrollbars = nullptr};
        alia_scroll_region_handle const region = alia_scroll_region_use(ctx);
        alia_scroll_region_begin(ctx, region, ALIA_GROW, &region_config);
        fixed_leaf(ctx, {100.f, 1000.f});
        alia_scroll_region_end(ctx);
        alia_scrollbar_handle const handle = alia_scrollbar_use(ctx);
        alia_scrollbar scrollbar;
        if (has_scrollbar
            && alia_scrollbar_do(
                ctx,
                handle,
                region,
                1,
                alia_scroll_overlay_box(region, 1, 12.f),
                &config,
                &scrollbar))
        {
            latest = scrollbar;
        }
    });
    rig.outputs = ALIA_OUTPUT_DRAW;
    auto settle = [&] {
        rig.frame();
        rig.frame();
    };
    // Process any pending input, then wait for the scrollbar to go idle.
    auto wait_until_idle = [&] {
        settle();
        std::this_thread::sleep_for(idle_delay * 2);
        settle();
    };
    settle();
    CHECK(latest.visibility == doctest::Approx(0.f));

    // While it's hidden, hovering it doesn't show it, and clicking it doesn't
    // page.
    alia_ui_enqueue_mouse_motion(rig.ui, {295.f, 150.f});
    wait_until_idle();
    CHECK(latest.status == 0);
    CHECK(latest.visibility == doctest::Approx(0.f));
    rig.click(295.f, 150.f);
    settle();
    CHECK(rig.offset().y == doctest::Approx(0.f));
    CHECK(latest.visibility == doctest::Approx(0.f));

    // Scrolling shows it, and it hides again once it's idle.
    alia_ui_enqueue_mouse_motion(rig.ui, {100.f, 100.f});
    alia_ui_enqueue_scroll(rig.ui, {100.f, 100.f}, {0.f, 50.f});
    rig.frame();
    rig.frame();
    CHECK(latest.visibility == doctest::Approx(1.f));
    wait_until_idle();
    CHECK(latest.visibility == doctest::Approx(0.f));

    // Once it's showing, hovering it expands it and keeps it showing. (After
    // scrolling by 60 pixels, the thumb is at about 12-51.)
    alia_ui_enqueue_scroll(rig.ui, {100.f, 100.f}, {0.f, 10.f});
    settle();
    alia_ui_enqueue_mouse_motion(rig.ui, {295.f, 30.f});
    wait_until_idle();
    CHECK(latest.status == ALIA_INTERACTION_STATUS_HOVERED);
    CHECK(latest.visibility == doctest::Approx(1.f));
    CHECK(latest.expansion == doctest::Approx(1.f));

    alia_ui_enqueue_mouse_motion(rig.ui, {100.f, 100.f});
    wait_until_idle();
    CHECK(latest.status == 0);
    CHECK(latest.visibility == doctest::Approx(0.f));
    CHECK(latest.expansion == doctest::Approx(0.f));

    // It still hides if the app wasn't doing it when its time ran out (so it
    // missed its timer event).
    alia_ui_enqueue_scroll(rig.ui, {100.f, 100.f}, {0.f, 10.f});
    settle();
    CHECK(latest.visibility == doctest::Approx(1.f));
    has_scrollbar = false;
    alia_ui_mark_dirty(rig.ui);
    wait_until_idle();
    has_scrollbar = true;
    alia_ui_mark_dirty(rig.ui);
    settle();
    CHECK(latest.visibility == doctest::Approx(0.f));
}

// The views in the next test are 300x200 with a single leaf that's 100x20,
// with an ascent of 16 and a descent of 4. With its default margin of 10
// pixels, its ascent is 26 and its descent is 14, so it's 40 tall and the
// region's content is as tall as the view (200).
TEST_CASE("scroll view: its content gets a baseline of its own")
{
    auto box_in_view = [](alia_layout_flags_t layout_flags) {
        alia_box box{};
        scroll_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
            alia_scroll_view_begin(
                ctx,
                alia_scroll_view_use(ctx),
                layout_flags,
                ALIA_SCROLL_VIEW_Y,
                nullptr);
            alia_layout_leaf(
                ctx,
                {.size = {100.f, 20.f}, .ascent = 16.f, .descent = 4.f},
                ALIA_BASELINE_Y | ALIA_ALIGN_LEFT,
                &box);
            alia_scroll_view_end(ctx);
        });
        return box;
    };

    // By default, the baseline group is centered in the content, as it is in
    // a row, which puts the baseline at y=106 and the leaf at y=90.
    alia_box const centered = box_in_view(ALIA_GROW);
    CHECK(centered.min.y == doctest::Approx(90.f));

    // The region's baseline group flags move it, which puts the baseline at
    // y=26 and the leaf at y=10.
    alia_box const top
        = box_in_view(ALIA_GROW | ALIA_BASELINE_GROUP_ALIGN_TOP);
    CHECK(top.min.y == doctest::Approx(10.f));
}

TEST_CASE(
    "scroll region: without growth, it's as tall as its content or the "
    "space that's left")
{
    alia_box inside;
    alia_box next;
    auto const run = [&](int height, float content_height) {
        scroll_test_rig rig({300, height}, [&](alia_ui_context* ctx) {
            alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
            alia_scroll_region_config const config
                = {.flags = ALIA_SCROLL_VIEW_Y,
                   .gutter = 10.f,
                   .minimum_length = 20.f,
                   .line_size = 40.f,
                   .scroll_sensitivity = 1.f,
                   .native_scrollbars = nullptr};
            alia_scroll_region_begin(
                ctx,
                alia_scroll_region_use(ctx),
                ALIA_DEFAULT_LAYOUT,
                &config);
            alia_layout_leaf(
                ctx,
                alia_layout_content_metrics_make({100.f, content_height}),
                ALIA_FILL | ALIA_FLUSH,
                &inside);
            alia_scroll_region_end(ctx);
            alia_layout_leaf(
                ctx,
                alia_layout_content_metrics_make({100.f, 50.f}),
                ALIA_FLUSH,
                &next);
            alia_layout_column_end(ctx);
        });
        rig.frame();
        rig.frame();
    };
    // The content fits, so there's no scrollbar either.
    run(200, 80.f);
    CHECK(inside.size.y == doctest::Approx(80.f));
    CHECK(inside.size.x == doctest::Approx(300.f));
    CHECK(next.min.y == doctest::Approx(80.f));
    // The content keeps its height and scrolls in what's left.
    run(200, 1000.f);
    CHECK(inside.size.y == doctest::Approx(1000.f));
    CHECK(inside.size.x == doctest::Approx(290.f));
    CHECK(next.min.y == doctest::Approx(150.f));
    // It doesn't get smaller than its minimum.
    run(60, 1000.f);
    CHECK(next.min.y == doctest::Approx(20.f));
}

TEST_CASE("scroll region: in a detached tree, it asks for its content's size")
{
    alia_layout_detached detached = {};
    alia_vec2f natural;
    alia_vec2f limited;
    alia_vec2f minimum;
    scroll_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        if (!alia_is_refresh_pass(alia_ctx_kernel(ctx)))
        {
            natural = alia_layout_detached_measure(
                ctx, &detached, {10000.f, 10000.f});
            limited
                = alia_layout_detached_measure(ctx, &detached, {300.f, 200.f});
            minimum
                = alia_layout_detached_measure(ctx, &detached, {10.f, 10.f});
            alia_layout_detached_assign(ctx, &detached, limited);
        }
        alia_layout_detached_begin(ctx, &detached);
        alia_scroll_region_config const config
            = {.flags = ALIA_SCROLL_VIEW_Y,
               .gutter = 10.f,
               .minimum_length = 20.f,
               .line_size = 40.f,
               .scroll_sensitivity = 1.f,
               .native_scrollbars = nullptr};
        alia_scroll_region_begin(
            ctx, alia_scroll_region_use(ctx), ALIA_DEFAULT_LAYOUT, &config);
        alia_box box;
        alia_layout_leaf(
            ctx,
            alia_layout_content_metrics_make({100.f, 1000.f}),
            ALIA_FLUSH,
            &box);
        alia_scroll_region_end(ctx);
        alia_layout_detached_end(ctx);
    });
    rig.frame();
    CHECK(natural.x == doctest::Approx(100.f));
    CHECK(natural.y == doctest::Approx(1000.f));
    CHECK(limited.x == doctest::Approx(100.f));
    CHECK(limited.y == doctest::Approx(200.f));
    CHECK(minimum.x == doctest::Approx(100.f));
    CHECK(minimum.y == doctest::Approx(20.f));
}
