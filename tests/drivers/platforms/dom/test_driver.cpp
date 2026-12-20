#include <alia/platforms/dom/driver.h>
#include <alia/platforms/dom/text_engine.h>

#include <alia/abi/base/ids.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/drawing/text_runs.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/input_processing.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/events.hpp>
#include <alia/test/ui/scroll_scope.hpp>
#include <alia/ui/system/object.h>

#include "dom_test_rig.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

using namespace alia::test;

namespace {

// scrollbar colors for scroll containers that are scrolled natively
alia_scrollbar_colors const k_native_scrollbars
    = {.thumb = {10, 20, 30, 255}, .track = {40, 50, 60, 128}};

} // namespace

TEST_CASE(
    "DOM driver reconciles primitives incrementally and removes stale nodes")
{
    bool show_extra = true;
    int clicks = 0;

    dom_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, ALIA_GROW, 8.f);

        if (alia_button_begin(ctx, 0, 0, nullptr))
            ++clicks;
        if (alia::is_refresh_event(*ctx))
        {
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics{.size = {80.f, 24.f}}, 0);
        }
        else
        {
            (void) alia_layout_consume_box(ctx);
        }
        alia_button_end(ctx);

        static alia_substrate_block_type_slot cond_slot = {};
        alia_substrate_mount_point* mount = alia_substrate_use_mount_point(
            alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        if (show_extra)
        {
            alia_substrate_begin_block(
                alia_ctx_kernel(ctx),
                mount,
                &cond_slot,
                alia_substrate_site{});
            alia_instance_id const box_id = alia_substrate_use_id(
                alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
            if (alia::is_refresh_event(*ctx))
            {
                alia_layout_leaf_emit(
                    ctx, alia_layout_content_metrics{.size = {60.f, 20.f}}, 0);
            }
            else
            {
                alia_box const b = alia_layout_consume_box(ctx);
                if (alia_is_draw_pass(ctx))
                {
                    alia_draw_rounded_box(
                        ctx,
                        {box_id, 0},
                        alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                        b,
                        {40, 120, 220, 255},
                        6.f);
                }
            }
            alia_substrate_end_block(alia_ctx_kernel(ctx));
        }

        alia_layout_column_end(ctx);
    });

    // Frame 1: creates button paint + button hit region + extra rounded box.
    size_t const ops_frame1 = rig.step_frame();
    CHECK(ops_frame1 > 0);
    size_t const node_count_frame1 = rig.doc.nodes.size();
    // Root + button paint + extra paint + button hit region = 4 nodes.
    CHECK(node_count_frame1 == 4);

    // Frame 2 with identical state: zero DOM mutations!
    size_t const ops_frame2 = rig.step_frame();
    CHECK(ops_frame2 == 0);

    // Hide the conditional block: removes exactly 1 paint node.
    show_extra = false;
    alia_ui_mark_dirty(rig.ui);
    size_t const ops_frame3 = rig.step_frame();
    CHECK(ops_frame3 == 1);
    CHECK(rig.doc.nodes.size() == 3);

    // Hover and click the button through the fake DOM hit-tester.
    fake_dom_node const* btn_hit = nullptr;
    for (auto const& [id, n] : rig.doc.nodes)
    {
        if (n.kind == ALIA_DOM_NODE_HIT_REGION)
            btn_hit = &n;
    }
    REQUIRE(btn_hit != nullptr);
    float const cx = btn_hit->bounds.min.x + btn_hit->bounds.size.x * 0.5f;
    float const cy = btn_hit->bounds.min.y + btn_hit->bounds.size.y * 0.5f;

    // Buttons keep the default cursor.
    rig.pointer_move(cx, cy);
    rig.step_frame();
    CHECK(rig.last_cursor == ALIA_CURSOR_DEFAULT);

    rig.pointer_down(cx, cy);
    rig.pointer_up(cx, cy);
    rig.step_frame();
    CHECK(clicks == 1);

    // Clicking outside any hit region (e.g. native text / empty background)
    // leaves `element_under_pointer` clear and does not trigger the button.
    rig.pointer_down(380.f, 280.f);
    rig.pointer_up(380.f, 280.f);
    rig.step_frame();
    CHECK(clicks == 1);
    CHECK(rig.last_cursor == ALIA_CURSOR_DEFAULT);

    // Each queued pointer event is hit-tested at its own position, even if the
    // pointer has moved elsewhere by the time the events are processed.
    rig.pointer_down(cx, cy);
    rig.pointer_up(cx, cy);
    rig.pointer_move(380.f, 280.f);
    rig.step_frame();
    CHECK(clicks == 2);

    // Releasing away from the button after pressing it doesn't click.
    rig.pointer_down(cx, cy);
    rig.pointer_move(380.f, 280.f);
    rig.pointer_up(380.f, 280.f);
    rig.step_frame();
    CHECK(clicks == 2);
}

TEST_CASE(
    "DOM driver delegates scroll_view natively and resolves slider drag "
    "inside scrolled content")
{
    double slider_val = 0.0;
    alia_element_id bottom_slider_id = ALIA_ELEMENT_ID_NONE;

    dom_test_rig rig({240, 120}, [&](alia_ui_context* ctx) {
        alia_scroll_view_begin(
            ctx,
            alia_scroll_view_use(ctx),
            ALIA_GROW,
            ALIA_SCROLL_VIEW_Y,
            nullptr);
        alia_layout_column_begin(ctx, ALIA_FILL_X, 0.f);

        // Tall spacer pushing the slider below the 120px viewport (y >= 200).
        alia_separator(ctx, ALIA_FLUSH, {200.f, 200.f}, nullptr);

        alia_double_signal sig = {
            .flags = ALIA_SIGNAL_READABLE | ALIA_SIGNAL_WRITABLE,
            .value = slider_val,
        };
        bottom_slider_id = alia_slider(
            ctx, &sig, 0.0, 100.0, 1.0, ALIA_FILL_X, false, nullptr);
        if ((sig.flags & ALIA_SIGNAL_WRITTEN) != 0)
            slider_val = sig.value;

        alia_layout_column_end(ctx);
        alia_scroll_view_end(ctx);
    });

    rig.step_frame();

    // Locate the native scroll container in the fake DOM.
    fake_dom_node* scroll_dom = nullptr;
    for (auto& [id, n] : rig.doc.nodes)
    {
        if (n.kind == ALIA_DOM_NODE_SCROLL_VIEW)
            scroll_dom = &n;
    }
    REQUIRE(scroll_dom != nullptr);
    CHECK(scroll_dom->bounds.size.x == doctest::Approx(240.f));
    CHECK(scroll_dom->bounds.size.y == doctest::Approx(120.f));
    CHECK(scroll_dom->scroll_content_size.y > 200.f);

    // Ensure custom GPU scrollbar parts were NOT emitted into the DOM.
    REQUIRE(scroll_dom->children.size() == 1);
    fake_dom_node const& content_dom
        = rig.doc.nodes.at(scroll_dom->children[0]);
    CHECK(content_dom.kind == ALIA_DOM_NODE_SCROLL_CONTENT);

    // Before scrolling, the slider at y ~ 200 is outside the 120px viewport so
    // DOM hit-testing at (120, 60) should not hit the slider.
    CHECK(rig.doc.hit_test(120.f, 60.f).node == 0);

    // Programmatic `alia_ui_scroll_into_view` updates the DOM scroll offset!
    REQUIRE(alia_element_id_is_valid(bottom_slider_id));
    CHECK(alia_ui_scroll_into_view(rig.ui, bottom_slider_id));
    rig.step_frame();
    CHECK(scroll_dom->scroll_offset.y > 100.f);

    // Simulate the browser further adjusting scrollTop passively to 160px.
    scroll_dom->scroll_offset = {0.f, 160.f};
    CHECK(alia_dom_driver_notify_scroll(
        rig.driver, scroll_dom->id, {0.f, 160.f}));

    // Find the slider track's local content box inside `content_dom`.
    alia_dom_node_id const track_dom_id
        = alia_dom_driver_node_for_element(rig.driver, bottom_slider_id);
    REQUIRE(track_dom_id != 0);
    fake_dom_node const& track_dom = rig.doc.nodes.at(track_dom_id);
    CHECK(track_dom.parent == content_dom.id);
    // Child coordinates inside `content_dom` stay un-scrolled (>= 200px).
    CHECK(track_dom.bounds.min.y >= 200.f);

    // Visible screen Y of the slider center when scrolled by 160px:
    float const screen_y
        = scroll_dom->bounds.min.y
        + (track_dom.bounds.min.y + track_dom.bounds.size.y * 0.5f) - 160.f;
    REQUIRE(screen_y > 0.f);
    REQUIRE(screen_y < 120.f);

    // Press near 75% across the slider track and drag to near the right end.
    float const x_75
        = track_dom.bounds.min.x + track_dom.bounds.size.x * 0.75f;
    float const x_95
        = track_dom.bounds.min.x + track_dom.bounds.size.x * 0.95f;

    rig.pointer_down(x_75, screen_y);
    rig.step_frame();
    CHECK(slider_val > 60.0);
    CHECK(slider_val < 90.0);

    // Drag outside the track bounds vertically while captured: capture keeps
    // updating `slider_val` smoothly toward 100.
    rig.pointer_move(x_95, 5.f);
    rig.pointer_up(x_95, 5.f);
    rig.step_frame();
    CHECK(slider_val > 90.0);
}

TEST_CASE("DOM driver reorders stable paint nodes with PLACE ops")
{
    // There are two keyed boxes. Flipping `order` swaps their declaration
    // order, so the driver must move the existing nodes rather than recreate
    // them.
    bool order = true;
    static alia_substrate_block_type_slot keyed_slot = {};

    dom_test_rig rig({200, 120}, [&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, ALIA_GROW, 4.f);

        alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
            alia_ctx_kernel(ctx),
            ALIA_INSTANCE_ID_NONE,
            ALIA_SUBSTRATE_RETAIN_NONE,
            ALIA_SITE(nullptr));

        auto emit_box = [&](uint64_t key, alia_srgba8 color) {
            alia_substrate_begin_keyed_block(
                alia_ctx_kernel(ctx),
                scope,
                alia_id_make_u64(key),
                &keyed_slot,
                ALIA_SITE("box"));
            alia_instance_id const box_id = alia_substrate_use_id(
                alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
            if (alia::is_refresh_event(*ctx))
            {
                alia_layout_leaf_emit(
                    ctx, alia_layout_content_metrics{.size = {40.f, 20.f}}, 0);
            }
            else
            {
                alia_box const b = alia_layout_consume_box(ctx);
                if (alia_is_draw_pass(ctx))
                {
                    alia_draw_rounded_box(
                        ctx,
                        {box_id, 0},
                        alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                        b,
                        color,
                        2.f);
                }
            }
            alia_substrate_end_keyed_block(alia_ctx_kernel(ctx));
        };

        if (order)
        {
            emit_box(0, {200, 40, 40, 255});
            emit_box(1, {40, 200, 40, 255});
        }
        else
        {
            emit_box(1, {40, 200, 40, 255});
            emit_box(0, {200, 40, 40, 255});
        }

        alia_substrate_end_key_scope(alia_ctx_kernel(ctx), scope);
        alia_layout_column_end(ctx);
    });

    size_t const ops_frame1 = rig.step_frame();
    CHECK(ops_frame1 > 0);

    size_t paint_count = 0;
    for (auto const& [id, n] : rig.doc.nodes)
    {
        if (n.kind == ALIA_DOM_NODE_PAINT)
            ++paint_count;
    }
    CHECK(paint_count == 2);

    // Unchanged frame: zero ops.
    CHECK(rig.step_frame() == 0);

    // Capture paint node IDs before the reorder.
    std::vector<alia_dom_node_id> paints_before;
    for (alia_dom_node_id const cid :
         rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children)
    {
        if (rig.doc.nodes.at(cid).kind == ALIA_DOM_NODE_PAINT)
            paints_before.push_back(cid);
    }
    REQUIRE(paints_before.size() == 2);

    order = false;
    alia_ui_mark_dirty(rig.ui);
    size_t const ops_reorder = rig.step_frame();
    CHECK(ops_reorder > 0);

    // Same two paint nodes should still exist (moved, not recreated).
    std::vector<alia_dom_node_id> paints_after;
    for (alia_dom_node_id const cid :
         rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children)
    {
        if (rig.doc.nodes.at(cid).kind == ALIA_DOM_NODE_PAINT)
            paints_after.push_back(cid);
    }
    REQUIRE(paints_after.size() == 2);
    CHECK(
        std::is_permutation(
            paints_before.begin(), paints_before.end(), paints_after.begin()));
    CHECK(paints_before != paints_after);

    // No CREATE/REMOVE for the reorder - only PLACE (and possibly bounds).
    size_t creates = 0;
    size_t removes = 0;
    size_t places = 0;
    {
        order = true;
        alia_ui_mark_dirty(rig.ui);
        rig.step_frame();

        size_t const creates_before
            = rig.doc.op_counts[ALIA_DOM_OP_CREATE_NODE];
        size_t const removes_before
            = rig.doc.op_counts[ALIA_DOM_OP_REMOVE_NODE];
        size_t const places_before = rig.doc.op_counts[ALIA_DOM_OP_PLACE_NODE];
        order = false;
        alia_ui_mark_dirty(rig.ui);
        rig.step_frame();
        creates = rig.doc.op_counts[ALIA_DOM_OP_CREATE_NODE] - creates_before;
        removes = rig.doc.op_counts[ALIA_DOM_OP_REMOVE_NODE] - removes_before;
        places = rig.doc.op_counts[ALIA_DOM_OP_PLACE_NODE] - places_before;
    }
    CHECK(creates == 0);
    CHECK(removes == 0);
    CHECK(places >= 1);
}

TEST_CASE("DOM driver inserts and removes children without moving others")
{
    // The boxes are keyed, so each one keeps its identity as others come and
    // go around it.
    std::vector<uint64_t> keys = {0, 1, 2, 3};
    static alia_substrate_block_type_slot keyed_slot = {};

    dom_test_rig rig({200, 300}, [&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, ALIA_GROW, 4.f);

        alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
            alia_ctx_kernel(ctx),
            ALIA_INSTANCE_ID_NONE,
            ALIA_SUBSTRATE_RETAIN_NONE,
            ALIA_SITE(nullptr));
        for (uint64_t const key : keys)
        {
            alia_substrate_begin_keyed_block(
                alia_ctx_kernel(ctx),
                scope,
                alia_id_make_u64(key),
                &keyed_slot,
                ALIA_SITE("box"));
            alia_instance_id const box_id = alia_substrate_use_id(
                alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
            if (alia::is_refresh_event(*ctx))
            {
                alia_layout_leaf_emit(
                    ctx, alia_layout_content_metrics{.size = {40.f, 20.f}}, 0);
            }
            else
            {
                alia_box const b = alia_layout_consume_box(ctx);
                if (alia_is_draw_pass(ctx))
                {
                    alia_draw_rounded_box(
                        ctx,
                        {box_id, 0},
                        alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                        b,
                        {40, 40, 200, 255},
                        2.f);
                }
            }
            alia_substrate_end_keyed_block(alia_ctx_kernel(ctx));
        }
        alia_substrate_end_key_scope(alia_ctx_kernel(ctx), scope);

        alia_layout_column_end(ctx);
    });

    rig.step_frame();
    std::vector<alia_dom_node_id> const original
        = rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children;
    REQUIRE(original.size() == 4);

    auto count_ops = [&](alia_dom_op_kind_t kind, auto&& change) {
        size_t const before = rig.doc.op_counts[kind];
        change();
        alia_ui_mark_dirty(rig.ui);
        rig.step_frame();
        return rig.doc.op_counts[kind] - before;
    };

    SUBCASE("inserting a child in the middle")
    {
        size_t const creates_before
            = rig.doc.op_counts[ALIA_DOM_OP_CREATE_NODE];
        size_t const removes_before
            = rig.doc.op_counts[ALIA_DOM_OP_REMOVE_NODE];
        size_t const places = count_ops(
            ALIA_DOM_OP_PLACE_NODE, [&] { keys = {0, 1, 5, 2, 3}; });
        // Only the new node is placed.
        CHECK(places == 1);
        CHECK(
            rig.doc.op_counts[ALIA_DOM_OP_CREATE_NODE] - creates_before == 1);
        CHECK(
            rig.doc.op_counts[ALIA_DOM_OP_REMOVE_NODE] - removes_before == 0);

        std::vector<alia_dom_node_id> const after
            = rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children;
        REQUIRE(after.size() == 5);
        CHECK(after[0] == original[0]);
        CHECK(after[1] == original[1]);
        CHECK(after[3] == original[2]);
        CHECK(after[4] == original[3]);
    }

    SUBCASE("removing a child from the middle")
    {
        size_t const places_before = rig.doc.op_counts[ALIA_DOM_OP_PLACE_NODE];
        size_t const removes
            = count_ops(ALIA_DOM_OP_REMOVE_NODE, [&] { keys = {0, 2, 3}; });
        CHECK(removes == 1);
        CHECK(rig.doc.op_counts[ALIA_DOM_OP_PLACE_NODE] - places_before == 0);

        std::vector<alia_dom_node_id> const after
            = rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children;
        CHECK(
            after
            == std::vector<alia_dom_node_id>{
                original[0], original[2], original[3]});
    }

    SUBCASE("appending and dropping the last child")
    {
        size_t const places = count_ops(
            ALIA_DOM_OP_PLACE_NODE, [&] { keys = {0, 1, 2, 3, 6}; });
        CHECK(places == 1);
        size_t const removes
            = count_ops(ALIA_DOM_OP_REMOVE_NODE, [&] { keys = {0, 1, 2, 3}; });
        CHECK(removes == 1);
        CHECK(rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children == original);
    }
}

TEST_CASE("DOM driver discards content from deactivated blocks incrementally")
{
    bool show_block = true;
    bool insert_box = false;
    // When this is set, the block is deactivated and then traversed anyway,
    // so its deactivation is logged and then retracted.
    bool reactivate_block = false;
    static alia_substrate_block_type_slot outer_slot = {};
    static alia_substrate_block_type_slot inner_slot = {};

    auto box = [](alia_ui_context* ctx, alia_instance_id id) {
        if (alia::is_refresh_event(*ctx))
        {
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics{.size = {40.f, 20.f}}, 0);
        }
        else
        {
            alia_box const b = alia_layout_consume_box(ctx);
            if (alia_is_draw_pass(ctx))
            {
                alia_draw_rounded_box(
                    ctx,
                    {id, 0},
                    alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                    b,
                    {40, 40, 200, 255},
                    2.f);
            }
        }
    };

    dom_test_rig rig({200, 300}, [&](alia_ui_context* ctx) {
        alia_kernel_context* const kernel = alia_ctx_kernel(ctx);
        alia_layout_column_begin(ctx, ALIA_GROW, 4.f);

        box(ctx, alia_substrate_use_id(kernel, ALIA_SITE(nullptr)));

        alia_substrate_mount_point* const inserted_mount
            = alia_substrate_use_mount_point(kernel, ALIA_SITE(nullptr));
        static alia_substrate_block_type_slot inserted_slot = {};
        if (insert_box)
        {
            alia_substrate_begin_block(
                kernel, inserted_mount, &inserted_slot, alia_substrate_site{});
            box(ctx, alia_substrate_use_id(kernel, ALIA_SITE(nullptr)));
            alia_substrate_end_block(kernel);
        }

        // The block holds two boxes of its own and one in a nested block.
        alia_substrate_mount_point* const outer
            = alia_substrate_use_mount_point(kernel, ALIA_SITE(nullptr));
        // As with `if_block`, only refresh passes deactivate.
        if ((!show_block || reactivate_block) && alia::is_refresh_event(*ctx))
        {
            alia_substrate_deactivate_mount_point(
                alia_ctx_substrate_system(kernel), outer);
        }
        if (show_block)
        {
            alia_substrate_begin_block(
                kernel, outer, &outer_slot, alia_substrate_site{});
            box(ctx, alia_substrate_use_id(kernel, ALIA_SITE(nullptr)));
            box(ctx, alia_substrate_use_id(kernel, ALIA_SITE(nullptr)));
            alia_substrate_mount_point* const inner
                = alia_substrate_use_mount_point(kernel, ALIA_SITE(nullptr));
            alia_substrate_begin_block(
                kernel, inner, &inner_slot, alia_substrate_site{});
            box(ctx, alia_substrate_use_id(kernel, ALIA_SITE(nullptr)));
            alia_substrate_end_block(kernel);
            alia_substrate_end_block(kernel);
        }

        box(ctx, alia_substrate_use_id(kernel, ALIA_SITE(nullptr)));

        alia_layout_column_end(ctx);
    });

    rig.step_frame();
    std::vector<alia_dom_node_id> const original
        = rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children;
    REQUIRE(original.size() == 5);

    auto op_count
        = [&](alia_dom_op_kind_t kind) { return rig.doc.op_counts[kind]; };
    auto step = [&] {
        alia_ui_mark_dirty(rig.ui);
        rig.step_frame();
    };

    SUBCASE("hiding and showing a block")
    {
        size_t const removes_before = op_count(ALIA_DOM_OP_REMOVE_NODE);
        size_t const places_before = op_count(ALIA_DOM_OP_PLACE_NODE);
        show_block = false;
        step();
        CHECK(op_count(ALIA_DOM_OP_REMOVE_NODE) - removes_before == 3);
        CHECK(op_count(ALIA_DOM_OP_PLACE_NODE) - places_before == 0);
        CHECK(alia_dom_driver_last_slow_path_count(rig.driver) == 0);
        CHECK(
            rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children
            == std::vector<alia_dom_node_id>{original[0], original[4]});

        size_t const creates_before = op_count(ALIA_DOM_OP_CREATE_NODE);
        show_block = true;
        step();
        CHECK(op_count(ALIA_DOM_OP_CREATE_NODE) - creates_before == 3);
        CHECK(alia_dom_driver_last_slow_path_count(rig.driver) == 0);
        std::vector<alia_dom_node_id> const after
            = rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children;
        REQUIRE(after.size() == 5);
        CHECK(after[0] == original[0]);
        CHECK(after[4] == original[4]);
    }

    SUBCASE("content from a reactivated block survives")
    {
        size_t const removes_before = op_count(ALIA_DOM_OP_REMOVE_NODE);
        size_t const creates_before = op_count(ALIA_DOM_OP_CREATE_NODE);
        insert_box = true;
        reactivate_block = true;
        step();
        CHECK(op_count(ALIA_DOM_OP_REMOVE_NODE) - removes_before == 0);
        CHECK(op_count(ALIA_DOM_OP_CREATE_NODE) - creates_before == 1);
        CHECK(alia_dom_driver_last_slow_path_count(rig.driver) == 0);
        std::vector<alia_dom_node_id> const after
            = rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children;
        REQUIRE(after.size() == 6);
        CHECK(after[0] == original[0]);
        CHECK(after[2] == original[1]);
        CHECK(after[3] == original[2]);
        CHECK(after[4] == original[3]);
        CHECK(after[5] == original[4]);
    }
}

TEST_CASE("DOM driver realizes text runs as text nodes")
{
    // the runs to draw - Each one is drawn with its index as its part, so a
    // run keeps its identity when the runs before it change.
    std::vector<std::string> runs = {"hello", "world"};
    std::vector<bool> shown = {true, true};
    alia_srgba8 color = {10, 20, 30, 255};

    dom_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const id
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        if (!alia_is_draw_pass(ctx))
            return;
        for (uint32_t i = 0; i != runs.size(); ++i)
        {
            if (!shown[i])
                continue;
            alia_text_run_desc const run = {
                .text = runs[i].data(),
                .length = runs[i].size(),
                .typeface = 7,
                .font_size = 20.f,
                .color = color,
                .direction = ALIA_TEXT_DIRECTION_LTR,
                .baseline_origin = {10.f, 30.f + 30.f * float(i)},
                .advance_width = 10.f * float(runs[i].size()),
                .ascender = 16.f,
                .descender = 4.f,
            };
            alia_draw_text_run(
                ctx,
                alia_draw_id_make(id, i),
                alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                &run);
        }
    });

    auto text_nodes = [&] {
        std::vector<fake_dom_node const*> nodes;
        for (alia_dom_node_id const child :
             rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).children)
        {
            fake_dom_node const& node = rig.doc.nodes.at(child);
            if (node.kind == ALIA_DOM_NODE_TEXT)
                nodes.push_back(&node);
        }
        return nodes;
    };
    auto step = [&] {
        alia_ui_mark_dirty(rig.ui);
        return rig.step_frame();
    };

    rig.step_frame();
    {
        std::vector<fake_dom_node const*> const nodes = text_nodes();
        REQUIRE(nodes.size() == 2);
        CHECK(nodes[0]->text == "hello");
        CHECK(nodes[1]->text == "world");
        alia_dom_text_style const& style = nodes[0]->text_style;
        CHECK(style.typeface == 7);
        CHECK(style.font_size == doctest::Approx(20.f));
        CHECK(style.color.r == 10);
        CHECK(style.baseline == doctest::Approx(16.f));
        CHECK(style.direction == ALIA_TEXT_DIRECTION_LTR);
        CHECK(nodes[0]->bounds.min.x == doctest::Approx(10.f));
        CHECK(nodes[0]->bounds.min.y == doctest::Approx(14.f));
        CHECK(nodes[0]->bounds.size.x == doctest::Approx(50.f));
        CHECK(nodes[0]->bounds.size.y == doctest::Approx(20.f));
        CHECK(nodes[1]->bounds.min.y == doctest::Approx(44.f));
    }

    // Nothing changes when nothing is different.
    CHECK(step() == 0);

    // Changing one run's text only updates that node's text.
    alia_dom_node_id const first = text_nodes()[0]->id;
    size_t const sets_before = rig.doc.op_counts[ALIA_DOM_OP_SET_TEXT];
    size_t const creates_before = rig.doc.op_counts[ALIA_DOM_OP_CREATE_NODE];
    runs[1] = "there";
    step();
    CHECK(rig.doc.op_counts[ALIA_DOM_OP_SET_TEXT] - sets_before == 1);
    CHECK(rig.doc.op_counts[ALIA_DOM_OP_CREATE_NODE] == creates_before);
    CHECK(text_nodes()[1]->text == "there");

    // Changing the style only updates the style.
    size_t const styles_before = rig.doc.op_counts[ALIA_DOM_OP_SET_TEXT_STYLE];
    color = {200, 20, 30, 255};
    step();
    CHECK(rig.doc.op_counts[ALIA_DOM_OP_SET_TEXT_STYLE] - styles_before == 2);
    CHECK(text_nodes()[0]->text_style.color.r == 200);

    // Hiding the second run removes its node and leaves the first alone.
    size_t const removes_before = rig.doc.op_counts[ALIA_DOM_OP_REMOVE_NODE];
    shown[1] = false;
    step();
    CHECK(rig.doc.op_counts[ALIA_DOM_OP_REMOVE_NODE] - removes_before == 1);
    REQUIRE(text_nodes().size() == 1);
    CHECK(text_nodes()[0]->id == first);
}

TEST_CASE("DOM driver stress: 1000-row scroll_view unchanged frame is zero-op")
{
    // 1000 rows keeps the test fast while still exercising the O(N) cursor
    // fast path on a large container.
    constexpr int k_rows = 1000;

    dom_test_rig rig({240, 320}, [&](alia_ui_context* ctx) {
        alia_scroll_view_begin(
            ctx,
            alia_scroll_view_use(ctx),
            ALIA_GROW,
            ALIA_SCROLL_VIEW_Y,
            nullptr);
        alia_layout_column_begin(ctx, ALIA_FILL_X, 0.f);
        for (int i = 0; i < k_rows; ++i)
        {
            alia_instance_id const box_id = alia_substrate_use_id(
                alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
            if (alia::is_refresh_event(*ctx))
            {
                alia_layout_leaf_emit(
                    ctx,
                    alia_layout_content_metrics{.size = {200.f, 16.f}},
                    0);
            }
            else
            {
                alia_box const b = alia_layout_consume_box(ctx);
                if (alia_is_draw_pass(ctx))
                {
                    alia_draw_rounded_box(
                        ctx,
                        {box_id, 0},
                        alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                        b,
                        {30, 30, 30, 255},
                        0.f);
                }
            }
        }
        alia_layout_column_end(ctx);
        alia_scroll_view_end(ctx);
    });

    auto const t0 = std::chrono::steady_clock::now();
    size_t const ops_frame1 = rig.step_frame();
    auto const t1 = std::chrono::steady_clock::now();
    CHECK(ops_frame1 > 0);

    auto const t2 = std::chrono::steady_clock::now();
    size_t const ops_frame2 = rig.step_frame();
    auto const t3 = std::chrono::steady_clock::now();
    CHECK(ops_frame2 == 0);

    double const ms1
        = std::chrono::duration<double, std::milli>(t1 - t0).count();
    double const ms2
        = std::chrono::duration<double, std::milli>(t3 - t2).count();
    // Sanity: the unchanged frame should not be dramatically slower than the
    // first (which does all the creates). Allow generous headroom for CI.
    CHECK(ms2 < ms1 * 4.0 + 50.0);
    CHECK(ms2 < 2000.0);

    size_t paint_count = 0;
    for (auto const& [id, n] : rig.doc.nodes)
    {
        if (n.kind == ALIA_DOM_NODE_PAINT)
            ++paint_count;
    }
    CHECK(paint_count == static_cast<size_t>(k_rows));
}

namespace {

// Find the only node of `kind` in the fake DOM.
fake_dom_node const*
find_single_node(fake_dom_document const& doc, alia_dom_node_kind_t kind)
{
    fake_dom_node const* found = nullptr;
    for (auto const& [id, n] : doc.nodes)
    {
        if (n.kind == kind)
        {
            REQUIRE(found == nullptr);
            found = &n;
        }
    }
    return found;
}

// Record an element for `box` (and draw it).
void
dom_leaf(alia_ui_context* ctx, alia_element_id id, alia_box box)
{
    alia_element_box_region(
        ctx, id, &box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
    if (alia_is_draw_pass(ctx))
    {
        alia_draw_rounded_box(
            ctx,
            {id.instance, id.part},
            alia_z(ctx, ALIA_Z_PLANE_CONTENT),
            box,
            {90, 90, 90, 255},
            0.f);
    }
}

} // namespace

TEST_CASE(
    "DOM driver places translated and clipped content inside native scroll "
    "containers")
{
    // This mimics an animating collapsible inside a scroll view: the content
    // is translated and clipped within the scrolled content.
    alia_element_id scroll_id = ALIA_ELEMENT_ID_NONE;
    alia_element_id target = ALIA_ELEMENT_ID_NONE;

    dom_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        scroll_id = alia_element_id_make(base, 0, 0);
        target = alia_element_id_make(base, 1, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        bool const native = (alia_geometry_get_surface_caps(ctx)
                             & ALIA_SURFACE_CAP_NATIVE_SCROLL)
                         != 0;
        alia_native_ops const* native_ops
            = alia_ui_system_get_native_ops(alia_ctx_system(ctx));
        alia_vec2f const offset
            = native_ops->get_scroll_offset(native_ops->user, scroll_id);
        alia::test::push_scroll_scope(
            ctx,
            scroll_id,
            {{20.f, 20.f}, {200.f, 100.f}},
            {200.f, 500.f},
            offset,
            2,
            &k_native_scrollbars);
        // Clip to the top 150 pixels of the content, and then shift down by
        // 40.
        alia_box const clip = alia_box_translate(
            {{0.f, 0.f}, {200.f, 150.f}}, alia_ctx_geometry(ctx)->offset);
        alia_geometry_push_clip_box(
            ctx, alia_draw_id_make(target.instance, 1), clip);
        alia_geometry_push_translation(ctx, {0.f, 40.f});
        dom_leaf(ctx, target, {{10.f, 60.f}, {50.f, 20.f}});
        alia_geometry_pop_translation(ctx);
        alia_geometry_pop_clip_box(ctx);
        alia::test::pop_scroll_scope(ctx);
    });

    rig.step_frame();

    fake_dom_node const* scroll
        = find_single_node(rig.doc, ALIA_DOM_NODE_SCROLL_VIEW);
    REQUIRE(scroll != nullptr);
    // The scrollbar colors are passed through to the DOM.
    CHECK(scroll->scrollbar_colors.thumb.b == 30);
    CHECK(scroll->scrollbar_colors.track.a == 128);
    alia_dom_node_id const hit_node
        = alia_dom_driver_node_for_element(rig.driver, target);
    REQUIRE(hit_node != 0);
    fake_dom_node const& hit = rig.doc.nodes.at(hit_node);
    // The hit region lives inside the scroll content (possibly under a clip
    // container), in unscrolled content coordinates.
    fake_dom_node const* container = &rig.doc.nodes.at(hit.parent);
    float container_y = 0.f;
    while (container->kind == ALIA_DOM_NODE_CLIP)
    {
        container_y += container->bounds.min.y;
        container = &rig.doc.nodes.at(container->parent);
    }
    CHECK(container->kind == ALIA_DOM_NODE_SCROLL_CONTENT);
    CHECK(container_y + hit.bounds.min.y == doctest::Approx(100.f));

    // Scroll the content by 30 pixels and point at where the element now
    // appears: 20 (viewport) + 100 (content) - 30 (scroll) = 90.
    rig.doc.nodes.at(scroll->id).scroll_offset = {0.f, 30.f};
    CHECK(alia_dom_driver_notify_scroll(rig.driver, scroll->id, {0.f, 30.f}));
    rig.pointer_move(40.f, 95.f);
    rig.step_frame();
    CHECK(alia_element_id_equal(rig.ui->input.element_under_pointer, target));

    // The core's own view of the element agrees with the DOM.
    alia_native_ops core_only = alia_dom_driver_native_ops(rig.driver);
    core_only.sync = nullptr;
    alia_ui_system_set_native_ops(rig.ui, &core_only);
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    alia_mouse_hit_test_result result{};
    alia_ui_mouse_hit_test(rig.ui, 40.f, 95.f, &result);
    CHECK(alia_element_id_equal(result.target.id, target));
}

TEST_CASE("DOM driver restores the offset of a retained scroll view")
{
    // Hiding a scroll view removes its DOM node. If the view is retained, it
    // keeps its element ID, and the new node has to start where the old one
    // was.
    bool shown = true;
    alia_substrate_block_type_slot slot = {};
    dom_test_rig rig({240, 120}, [&](alia_ui_context* ctx) {
        alia_kernel_context* kernel = alia_ctx_kernel(ctx);
        alia_instance_id const base
            = alia_substrate_use_id(kernel, ALIA_SITE(nullptr));
        alia_substrate_conditional conditional;
        alia_substrate_begin_conditional(
            kernel,
            &conditional,
            ALIA_SUBSTRATE_RETAIN_MODIFIED,
            ALIA_SITE(nullptr));
        // These swap places whenever the view is shown or hidden, which makes
        // the driver reconcile the whole container. It creates the new node
        // well before it places it in that case.
        if (!alia::is_refresh_event(*ctx))
        {
            dom_leaf(
                ctx,
                alia_element_id_make(base, shown ? 0 : 1, 0),
                {{0.f, 0.f}, {10.f, 10.f}});
            dom_leaf(
                ctx,
                alia_element_id_make(base, shown ? 1 : 0, 0),
                {{20.f, 0.f}, {10.f, 10.f}});
        }
        if (shown)
        {
            alia_substrate_take_branch(
                kernel, &conditional, 0, &slot, ALIA_SITE(nullptr));
            alia_scroll_view_begin(
                ctx,
                alia_scroll_view_use(ctx),
                ALIA_GROW,
                ALIA_SCROLL_VIEW_Y,
                nullptr);
            alia_separator(ctx, ALIA_FLUSH, {200.f, 400.f}, nullptr);
            alia_scroll_view_end(ctx);
        }
        alia_substrate_end_conditional(kernel, &conditional);
    });
    rig.step_frame();

    // Scroll as the browser would.
    fake_dom_node const* scroll
        = find_single_node(rig.doc, ALIA_DOM_NODE_SCROLL_VIEW);
    REQUIRE(scroll != nullptr);
    rig.doc.nodes.at(scroll->id).scroll_offset = {0.f, 30.f};
    CHECK(alia_dom_driver_notify_scroll(rig.driver, scroll->id, {0.f, 30.f}));
    alia_ui_mark_dirty(rig.ui);
    rig.step_frame();

    shown = false;
    alia_ui_mark_dirty(rig.ui);
    rig.step_frame();
    CHECK(find_single_node(rig.doc, ALIA_DOM_NODE_SCROLL_VIEW) == nullptr);

    shown = true;
    alia_ui_mark_dirty(rig.ui);
    rig.step_frame();
    scroll = find_single_node(rig.doc, ALIA_DOM_NODE_SCROLL_VIEW);
    REQUIRE(scroll != nullptr);
    CHECK(scroll->scroll_offset.y == doctest::Approx(30.f));

    // Once it's restored, there's nothing left to do.
    CHECK(rig.step_frame() == 0);
}

TEST_CASE("DOM driver makes room for native scrollbars")
{
    // The viewport of a scroll container excludes its scrollbars, but the
    // browser draws them inside the container, so the container must extend
    // past the viewport by the gutter of each scrollbar that shows.
    alia_element_id scroll_id = ALIA_ELEMENT_ID_NONE;
    alia_vec2f content_size = {};

    dom_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        scroll_id = alia_element_id_make(base, 0, 0);
        if (alia::is_refresh_event(*ctx))
            return;
        alia::test::push_scroll_scope(
            ctx,
            scroll_id,
            {{20.f, 20.f}, {200.f, 100.f}},
            content_size,
            {0.f, 0.f},
            3,
            &k_native_scrollbars);
        alia::test::pop_scroll_scope(ctx);
    });
    alia_dom_driver_set_scrollbar_gutter(rig.driver, 0, 12.f);
    alia_dom_driver_set_scrollbar_gutter(rig.driver, 1, 15.f);

    // The content fits, so there are no scrollbars.
    content_size = {200.f, 100.f};
    rig.step_frame();
    fake_dom_node const* scroll
        = find_single_node(rig.doc, ALIA_DOM_NODE_SCROLL_VIEW);
    REQUIRE(scroll != nullptr);
    CHECK(scroll->bounds.size.x == doctest::Approx(200.f));
    CHECK(scroll->bounds.size.y == doctest::Approx(100.f));

    // The content overflows vertically, so there's a vertical scrollbar.
    content_size = {200.f, 500.f};
    rig.step_frame();
    scroll = find_single_node(rig.doc, ALIA_DOM_NODE_SCROLL_VIEW);
    REQUIRE(scroll != nullptr);
    CHECK(scroll->bounds.size.x == doctest::Approx(215.f));
    CHECK(scroll->bounds.size.y == doctest::Approx(100.f));

    // The content overflows both ways, so there are both scrollbars.
    content_size = {400.f, 500.f};
    rig.step_frame();
    scroll = find_single_node(rig.doc, ALIA_DOM_NODE_SCROLL_VIEW);
    REQUIRE(scroll != nullptr);
    CHECK(scroll->bounds.size.x == doctest::Approx(215.f));
    CHECK(scroll->bounds.size.y == doctest::Approx(112.f));
}

TEST_CASE("DOM driver embeds GPU surfaces and the core hit-tests them")
{
    alia_instance_id surface_id = ALIA_INSTANCE_ID_NONE;
    alia_element_id gpu_target = ALIA_ELEMENT_ID_NONE;
    alia_element_id dom_target = ALIA_ELEMENT_ID_NONE;

    dom_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        surface_id = base;
        gpu_target = alia_element_id_make(base, 1, 0);
        dom_target = alia_element_id_make(base, 2, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        dom_leaf(ctx, dom_target, {{10.f, 10.f}, {60.f, 30.f}});
        alia_geometry_push_surface(
            ctx,
            surface_id,
            {{100.f, 100.f}, {200.f, 150.f}},
            ALIA_SURFACE_KIND_GPU);
        dom_leaf(ctx, gpu_target, {{150.f, 120.f}, {40.f, 40.f}});
        alia_geometry_pop_surface(ctx);
    });

    int gpu_renders = 0;
    alia_renderer_ops gpu{};
    gpu.render = [](void* user,
                    alia_display_list const* list,
                    alia_surface_index surface) {
        CHECK(surface == 1);
        CHECK(list->surfaces[surface].kind == ALIA_SURFACE_KIND_GPU);
        ++*static_cast<int*>(user);
    };
    gpu.user = &gpu_renders;
    alia_ui_system_set_renderer(rig.ui, ALIA_SURFACE_KIND_GPU, &gpu);

    rig.step_frame();
    CHECK(gpu_renders == 1);

    // The GPU surface becomes a single placeholder node. Its content isn't in
    // the DOM.
    fake_dom_node const* surface
        = find_single_node(rig.doc, ALIA_DOM_NODE_SURFACE);
    REQUIRE(surface != nullptr);
    CHECK(alia_instance_id_equal(surface->surface_id, surface_id));
    CHECK(surface->bounds.min.x == doctest::Approx(100.f));
    CHECK(surface->bounds.size.y == doctest::Approx(150.f));
    CHECK(alia_dom_driver_node_for_element(rig.driver, gpu_target) == 0);
    CHECK(alia_dom_driver_node_for_element(rig.driver, dom_target) != 0);

    // Pointing into the surface goes through the native layer (which finds the
    // surface) and then the core (which finds the element).
    rig.pointer_move(165.f, 135.f);
    rig.step_frame();
    CHECK(alia_element_id_equal(
        rig.ui->input.element_under_pointer, gpu_target));

    rig.pointer_move(20.f, 20.f);
    rig.step_frame();
    CHECK(alia_element_id_equal(
        rig.ui->input.element_under_pointer, dom_target));

    // This is over the surface, but not over anything in it.
    rig.pointer_move(280.f, 230.f);
    rig.step_frame();
    CHECK(!alia_element_id_is_valid(rig.ui->input.element_under_pointer));
}

TEST_CASE("DOM driver places overlays in the root container")
{
    alia_element_id scroll_id = ALIA_ELEMENT_ID_NONE;
    alia_element_id popup = ALIA_ELEMENT_ID_NONE;

    dom_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        scroll_id = alia_element_id_make(base, 0, 0);
        popup = alia_element_id_make(base, 1, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        alia::test::push_scroll_scope(
            ctx,
            scroll_id,
            {{20.f, 20.f}, {100.f, 50.f}},
            {100.f, 300.f},
            {0.f, 0.f},
            2,
            &k_native_scrollbars);
        alia_box const bounds = alia_geometry_push_overlay(ctx);
        dom_leaf(
            ctx,
            popup,
            {{bounds.min.x + 150.f, bounds.min.y + 100.f}, {60.f, 40.f}});
        alia_geometry_pop_overlay(ctx);
        alia::test::pop_scroll_scope(ctx);
    });

    rig.step_frame();

    alia_dom_node_id const node
        = alia_dom_driver_node_for_element(rig.driver, popup);
    REQUIRE(node != 0);
    fake_dom_node const& hit = rig.doc.nodes.at(node);
    CHECK(hit.parent == ALIA_DOM_ROOT_NODE_ID);
    CHECK(hit.bounds.min.x == doctest::Approx(150.f));
    CHECK(hit.bounds.min.y == doctest::Approx(100.f));

    rig.pointer_move(170.f, 110.f);
    rig.step_frame();
    CHECK(alia_element_id_equal(rig.ui->input.element_under_pointer, popup));
}

TEST_CASE("DOM driver gives each part of an instance its own hit node")
{
    // These stand in for the data points of a chart, which share one instance
    // ID and are numbered by part.
    alia_element_id chart = ALIA_ELEMENT_ID_NONE;
    auto point_box = [](uint32_t i) -> alia_box {
        return {{10.f + 30.f * float(i), 10.f}, {20.f, 20.f}};
    };

    dom_test_rig rig({200, 100}, [&](alia_ui_context* ctx) {
        chart = alia_element_use_id(alia_ctx_kernel(ctx));
        if (alia::is_refresh_event(*ctx))
            return;
        for (uint32_t i = 0; i != 3; ++i)
            dom_leaf(ctx, alia_element_id_with_part(chart, i), point_box(i));
    });

    rig.step_frame();

    std::vector<alia_dom_node_id> nodes;
    for (uint32_t i = 0; i != 3; ++i)
    {
        CAPTURE(i);
        alia_element_id const point = alia_element_id_with_part(chart, i);
        alia_dom_node_id const node
            = alia_dom_driver_node_for_element(rig.driver, point);
        REQUIRE(node != 0);
        CHECK(std::find(nodes.begin(), nodes.end(), node) == nodes.end());
        nodes.push_back(node);
        CHECK(alia_element_id_equal(
            alia_dom_driver_element_for_node(rig.driver, node), point));

        alia_box const box = point_box(i);
        rig.pointer_move(
            box.min.x + box.size.x * 0.5f, box.min.y + box.size.y * 0.5f);
        rig.step_frame();
        CHECK(
            alia_element_id_equal(rig.ui->input.element_under_pointer, point));
    }
}

TEST_CASE("DOM driver moves nodes out of clip containers that go away")
{
    // This is what happens when a collapsible finishes animating: while it
    // animates, its content is clipped (so it gets a clip container), and
    // when it's done, the clip no longer cuts into anything (so the container
    // goes away and the content moves to the parent container).
    bool clipped = true;
    alia_element_id target = ALIA_ELEMENT_ID_NONE;

    dom_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        target = alia_element_id_make(base, 0, 0);
        if (alia::is_refresh_event(*ctx))
            return;
        alia_box const clip = clipped ? alia_box{{0.f, 0.f}, {300.f, 60.f}}
                                      : alia_box{{0.f, 0.f}, {300.f, 200.f}};
        alia_geometry_push_clip_box(
            ctx, alia_draw_id_make(target.instance, 1), clip);
        dom_leaf(ctx, target, {{20.f, 20.f}, {80.f, 30.f}});
        alia_geometry_pop_clip_box(ctx);
    });

    rig.step_frame();
    alia_dom_node_id const node_before
        = alia_dom_driver_node_for_element(rig.driver, target);
    REQUIRE(node_before != 0);
    CHECK(
        rig.doc.nodes.at(rig.doc.nodes.at(node_before).parent).kind
        == ALIA_DOM_NODE_CLIP);

    // The fake DOM would fail if any op referred to a stale node, and the root
    // must never be targeted by a node op.
    clipped = false;
    alia_ui_mark_dirty(rig.ui);
    rig.step_frame();
    alia_dom_node_id const node_after
        = alia_dom_driver_node_for_element(rig.driver, target);
    REQUIRE(node_after != 0);
    CHECK(node_after == node_before);
    CHECK(rig.doc.nodes.at(node_after).parent == ALIA_DOM_ROOT_NODE_ID);
    CHECK(rig.doc.nodes.at(ALIA_DOM_ROOT_NODE_ID).bounds.size.x == 0.f);
    CHECK(find_single_node(rig.doc, ALIA_DOM_NODE_CLIP) == nullptr);

    // Going back works too.
    clipped = true;
    alia_ui_mark_dirty(rig.ui);
    rig.step_frame();
    CHECK(
        rig.doc.nodes
            .at(rig.doc.nodes
                    .at(alia_dom_driver_node_for_element(rig.driver, target))
                    .parent)
            .kind
        == ALIA_DOM_NODE_CLIP);
}

// Check how a container is stacked when a component draws a box and has an
// interaction region of its own, emits the container on top of it, and then
// draws an accent over the container. `content_plane` is the plane that the
// container's content draws on.
static void
check_container_stacking(bool scroll, alia_z_index content_plane)
{
    CAPTURE(scroll);
    CAPTURE(content_plane);

    alia_element_id panel = ALIA_ELEMENT_ID_NONE;
    alia_element_id target = ALIA_ELEMENT_ID_NONE;
    alia_element_id popup = ALIA_ELEMENT_ID_NONE;
    alia_srgba8 const box_color = {1, 0, 0, 255};
    alia_srgba8 const content_color = {2, 0, 0, 255};
    alia_srgba8 const accent_color = {3, 0, 0, 255};
    alia_srgba8 const popup_color = {4, 0, 0, 255};

    dom_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        panel = alia_element_id_make(base, 0, 0);
        target = alia_element_id_make(base, 1, 0);
        popup = alia_element_id_make(base, 2, 0);
        alia_element_id const scroll_id = alia_element_id_make(base, 3, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        bool const draw = alia_is_draw_pass(ctx);
        alia_box const panel_box = {{10.f, 10.f}, {200.f, 150.f}};
        alia_box const viewport = {{20.f, 20.f}, {180.f, 100.f}};
        alia_element_box_region(
            ctx, panel, &panel_box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
        if (draw)
        {
            alia_draw_rounded_box(
                ctx,
                {base, 10},
                alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                panel_box,
                box_color,
                0.f);
        }

        if (scroll)
        {
            alia::test::push_scroll_scope(
                ctx,
                scroll_id,
                viewport,
                {180.f, 400.f},
                {0.f, 0.f},
                2,
                &k_native_scrollbars);
        }
        else
        {
            alia_geometry_push_clip_box(
                ctx, alia_draw_id_make(base, 11), viewport);
            alia_geometry_push_translation(ctx, viewport.min);
        }
        alia_box const target_box = {{0.f, 0.f}, {60.f, 60.f}};
        alia_element_box_region(
            ctx, target, &target_box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
        if (draw)
        {
            alia_draw_rounded_box(
                ctx,
                {base, 12},
                alia_z(ctx, content_plane),
                target_box,
                content_color,
                0.f);
        }
        if (scroll)
        {
            alia::test::pop_scroll_scope(ctx);
        }
        else
        {
            alia_geometry_pop_translation(ctx);
            alia_geometry_pop_clip_box(ctx);
        }

        if (draw)
        {
            alia_draw_rounded_box(
                ctx,
                {base, 13},
                alia_z(ctx, ALIA_Z_PLANE_ACCENT),
                {{20.f, 20.f}, {20.f, 20.f}},
                accent_color,
                0.f);
        }

        alia_geometry_push_overlay(ctx);
        alia_geometry_push_z_offset(ctx, ALIA_Z_LAYER_SPACING);
        alia_box const popup_box = {{60.f, 20.f}, {20.f, 20.f}};
        alia_element_box_region(
            ctx, popup, &popup_box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
        if (draw)
        {
            alia_draw_rounded_box(
                ctx,
                {base, 14},
                alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                popup_box,
                popup_color,
                0.f);
        }
        alia_geometry_pop_z(ctx);
        alia_geometry_pop_overlay(ctx);
    });
    rig.step_frame();

    // Get the red channel of the frontmost paint node at a point.
    auto front_color = [&](float x, float y) {
        for (fake_dom_hit const& hit : rig.doc.nodes_at(x, y))
        {
            if (hit.kind == ALIA_DOM_NODE_PAINT)
                return int(rig.doc.nodes.at(hit.node).paint.fill_color.r);
        }
        return 0;
    };
    CHECK(front_color(15.f, 15.f) == 1);
    CHECK(front_color(50.f, 50.f) == 2);
    CHECK(front_color(25.f, 25.f) == 3);
    CHECK(front_color(65.f, 25.f) == 4);

    auto element_at = [&](float x, float y) {
        rig.pointer_move(x, y);
        rig.step_frame();
        return rig.ui->input.element_under_pointer;
    };
    CHECK(alia_element_id_equal(element_at(50.f, 50.f), target));
    // An accent doesn't block input.
    CHECK(alia_element_id_equal(element_at(25.f, 25.f), target));
    CHECK(alia_element_id_equal(element_at(65.f, 25.f), popup));
    // This is over the container, but not over anything in it.
    CHECK(alia_element_id_equal(element_at(150.f, 90.f), panel));

    // In front of the box, the browser must find the scroll container before
    // the panel, or it wouldn't scroll it there.
    if (scroll)
    {
        auto const hits = rig.doc.nodes_at(150.f, 90.f);
        REQUIRE(!hits.empty());
        CHECK(hits.front().kind == ALIA_DOM_NODE_SCROLL_VIEW);
    }
}

TEST_CASE("DOM driver stacks scroll containers over the boxes around them")
{
    // Whatever plane the content is on, it must stay in front of the box.
    check_container_stacking(true, ALIA_Z_PLANE_SHADOW);
    check_container_stacking(true, ALIA_Z_PLANE_BACKGROUND);
    check_container_stacking(true, ALIA_Z_PLANE_CONTENT);
}

TEST_CASE("DOM driver stacks clipped content among the content outside it")
{
    // Clipped content is stacked by its own Z indices (as it is on a GPU
    // surface), so a shadow in it would go under the box.
    check_container_stacking(false, ALIA_Z_PLANE_BACKGROUND);
    check_container_stacking(false, ALIA_Z_PLANE_CONTENT);
}

TEST_CASE("DOM driver stacks popups over embedded GPU surfaces")
{
    dom_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        if (alia::is_refresh_event(*ctx))
            return;
        alia_geometry_push_surface(
            ctx, base, {{10.f, 10.f}, {200.f, 150.f}}, ALIA_SURFACE_KIND_GPU);
        alia_geometry_pop_surface(ctx);
        alia_geometry_push_overlay(ctx);
        alia_geometry_push_z_offset(ctx, ALIA_Z_LAYER_SPACING);
        if (alia_is_draw_pass(ctx))
        {
            alia_draw_rounded_box(
                ctx,
                {base, 1},
                alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                {{20.f, 20.f}, {50.f, 50.f}},
                {1, 0, 0, 255},
                0.f);
        }
        alia_geometry_pop_z(ctx);
        alia_geometry_pop_overlay(ctx);
    });
    rig.step_frame();

    auto const hits = rig.doc.nodes_at(30.f, 30.f);
    REQUIRE(hits.size() == 2);
    CHECK(hits[0].kind == ALIA_DOM_NODE_PAINT);
    CHECK(hits[1].kind == ALIA_DOM_NODE_SURFACE);
}
