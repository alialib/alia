#include <alia/platforms/dom/driver.h>
#include <alia/platforms/dom/text_engine.h>

#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/kernel/ids.h>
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
#include <alia/abi/ui/system/platform.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/events.hpp>
#include <alia/ui/system/object.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// In-memory fake DOM tree mirroring what the JS op-stream applier maintains in
// the browser.
struct fake_dom_node
{
    alia_dom_node_id id = 0;
    alia_dom_node_kind_t kind = 0;
    alia_element_id element_id = ALIA_ELEMENT_ID_NONE;
    alia_instance_id surface_id = ALIA_INSTANCE_ID_NONE;
    alia_dom_node_id parent = UINT32_MAX;
    std::vector<alia_dom_node_id> children;

    alia_box bounds = {};
    int32_t z_index = 0;
    bool has_clip = false;
    alia_box clip = {};
    alia_dom_paint_style paint = {};
    alia_region_flags_t hit_flags = 0;
    uint8_t scrollable_axes = 0;
    alia_vec2f scroll_content_size = {};
    alia_vec2f scroll_offset = {};
    std::string text;
    alia_dom_text_style text_style = {};
};

// result of a hit test in the fake DOM
struct fake_dom_hit
{
    alia_dom_node_id node = 0;
    alia_dom_node_kind_t kind = 0;
    // the point in the coordinates of `node` (for SURFACE nodes)
    alia_vec2f local = {0.f, 0.f};
};

struct fake_dom_document
{
    std::unordered_map<alia_dom_node_id, fake_dom_node> nodes;
    // total number of ops applied so far
    size_t applied_op_count = 0;
    // number of ops applied so far, by kind
    size_t op_counts[16] = {};

    fake_dom_document()
    {
        fake_dom_node root{};
        root.id = ALIA_DOM_ROOT_NODE_ID;
        nodes.emplace(ALIA_DOM_ROOT_NODE_ID, root);
    }

    size_t
    apply(alia_dom_driver* driver)
    {
        size_t count = 0;
        alia_dom_op const* ops = alia_dom_driver_ops(driver, &count);
        for (size_t i = 0; i < count; ++i)
            apply_one(driver, ops[i]);
        alia_dom_driver_clear_ops(driver);
        applied_op_count += count;
        return count;
    }

    void
    apply_one(alia_dom_driver* driver, alia_dom_op const& op)
    {
        if (op.kind < 16)
            ++op_counts[op.kind];
        switch (op.kind)
        {
            case ALIA_DOM_OP_CREATE_NODE: {
                REQUIRE(nodes.find(op.node) == nodes.end());
                fake_dom_node n{};
                n.id = op.node;
                n.kind = op.create.node_kind;
                n.element_id = op.create.element_id;
                n.surface_id = op.create.surface_id;
                nodes.emplace(op.node, n);
                break;
            }
            case ALIA_DOM_OP_REMOVE_NODE: {
                auto it = nodes.find(op.node);
                REQUIRE(it != nodes.end());
                if (it->second.parent != UINT32_MAX)
                {
                    auto pit = nodes.find(it->second.parent);
                    if (pit != nodes.end())
                    {
                        auto& ch = pit->second.children;
                        ch.erase(
                            std::remove(ch.begin(), ch.end(), op.node),
                            ch.end());
                    }
                }
                nodes.erase(it);
                break;
            }
            case ALIA_DOM_OP_PLACE_NODE: {
                auto nit = nodes.find(op.node);
                auto pit = nodes.find(op.place.parent);
                REQUIRE(nit != nodes.end());
                REQUIRE(pit != nodes.end());

                if (nit->second.parent != UINT32_MAX)
                {
                    auto old_p = nodes.find(nit->second.parent);
                    if (old_p != nodes.end())
                    {
                        auto& ch = old_p->second.children;
                        ch.erase(
                            std::remove(ch.begin(), ch.end(), op.node),
                            ch.end());
                    }
                }

                nit->second.parent = op.place.parent;
                auto& ch = pit->second.children;
                if (op.place.before == 0)
                {
                    ch.push_back(op.node);
                }
                else
                {
                    auto pos
                        = std::find(ch.begin(), ch.end(), op.place.before);
                    REQUIRE(pos != ch.end());
                    ch.insert(pos, op.node);
                }
                break;
            }
            case ALIA_DOM_OP_SET_BOUNDS:
                REQUIRE(op.node != ALIA_DOM_ROOT_NODE_ID);
                nodes.at(op.node).bounds = op.bounds;
                break;
            case ALIA_DOM_OP_SET_Z_INDEX:
                nodes.at(op.node).z_index = op.z_index;
                break;
            case ALIA_DOM_OP_SET_CLIP:
                nodes.at(op.node).has_clip = op.clip.has_clip;
                nodes.at(op.node).clip = op.clip.clip;
                break;
            case ALIA_DOM_OP_SET_PAINT_STYLE:
                nodes.at(op.node).paint = op.paint;
                break;
            case ALIA_DOM_OP_SET_HIT_REGION:
                nodes.at(op.node).hit_flags = op.hit_region.flags;
                break;
            case ALIA_DOM_OP_SET_SCROLL_CONFIG:
                nodes.at(op.node).scrollable_axes
                    = op.scroll_config.scrollable_axes;
                nodes.at(op.node).scroll_content_size
                    = op.scroll_config.content_size;
                break;
            case ALIA_DOM_OP_SET_SCROLL_OFFSET:
                nodes.at(op.node).scroll_offset = op.scroll_offset;
                break;
            case ALIA_DOM_OP_SET_TEXT: {
                REQUIRE(nodes.at(op.node).kind == ALIA_DOM_NODE_TEXT);
                size_t length = 0;
                char const* text
                    = alia_dom_driver_op_text(driver, &op, &length);
                nodes.at(op.node).text.assign(text, length);
                break;
            }
            case ALIA_DOM_OP_SET_TEXT_STYLE:
                REQUIRE(nodes.at(op.node).kind == ALIA_DOM_NODE_TEXT);
                nodes.at(op.node).text_style = op.text_style;
                break;
            default:
                FAIL("unknown DOM op kind");
                break;
        }
    }

    // Simulate browser hit-testing on `HIT_REGION` and `SURFACE` nodes in the
    // fake DOM (honoring scroll container viewports and `scroll_offset`).
    fake_dom_hit
    hit_test(float surface_x, float surface_y) const
    {
        fake_dom_hit best;
        int32_t best_z = INT32_MIN;
        hit_test_rec(
            ALIA_DOM_ROOT_NODE_ID, surface_x, surface_y, best, best_z);
        return best;
    }

 private:
    void
    hit_test_rec(
        alia_dom_node_id container_id,
        float local_x,
        float local_y,
        fake_dom_hit& best,
        int32_t& best_z) const
    {
        fake_dom_node const& container = nodes.at(container_id);
        for (alia_dom_node_id const cid : container.children)
        {
            fake_dom_node const& child = nodes.at(cid);
            if (child.has_clip
                && !alia_box_contains(child.clip, {local_x, local_y}))
            {
                continue;
            }

            if (child.kind == ALIA_DOM_NODE_HIT_REGION
                || child.kind == ALIA_DOM_NODE_SURFACE)
            {
                bool const accepts
                    = child.kind == ALIA_DOM_NODE_SURFACE
                   || (child.hit_flags & ALIA_REGION_MOUSE) != 0;
                if (accepts
                    && alia_box_contains(child.bounds, {local_x, local_y})
                    && child.z_index >= best_z)
                {
                    best_z = child.z_index;
                    best.node = cid;
                    best.kind = child.kind;
                    best.local
                        = {local_x - child.bounds.min.x,
                           local_y - child.bounds.min.y};
                }
            }
            else if (child.kind == ALIA_DOM_NODE_SCROLL_VIEW)
            {
                if (!alia_box_contains(child.bounds, {local_x, local_y}))
                    continue;
                float const in_vp_x = local_x - child.bounds.min.x;
                float const in_vp_y = local_y - child.bounds.min.y;
                float const content_x = in_vp_x + child.scroll_offset.x;
                float const content_y = in_vp_y + child.scroll_offset.y;
                for (alia_dom_node_id const sc : child.children)
                    hit_test_rec(sc, content_x, content_y, best, best_z);
            }
            else if (
                child.kind == ALIA_DOM_NODE_CLIP
                || child.kind == ALIA_DOM_NODE_SCROLL_CONTENT)
            {
                if (child.kind == ALIA_DOM_NODE_CLIP
                    && !alia_box_contains(child.bounds, {local_x, local_y}))
                {
                    continue;
                }
                float const nested_x = local_x - child.bounds.min.x;
                float const nested_y = local_y - child.bounds.min.y;
                hit_test_rec(cid, nested_x, nested_y, best, best_z);
            }
        }
    }
};

// The rig plays the part of the web DOM host: it applies the driver's ops to
// the fake DOM and uses the fake DOM to hit-test.
struct dom_test_rig
{
    std::function<void(alia_ui_context*)> fn;
    void* ui_storage = nullptr;
    alia_ui_system* ui = nullptr;
    void* driver_storage = nullptr;
    alia_dom_driver* driver = nullptr;
    fake_dom_document doc;
    alia_cursor_t last_cursor = ALIA_CURSOR_DEFAULT;
    // ops applied before the current frame
    size_t ops_before_frame = 0;

    static void
    controller_thunk(void* user, alia_ui_context* ctx)
    {
        auto* self = static_cast<dom_test_rig*>(user);
        self->fn(ctx);
    }

    static void
    set_cursor_thunk(void* user, alia_cursor_t cursor)
    {
        auto* self = static_cast<dom_test_rig*>(user);
        self->last_cursor = cursor;
    }

    static void
    sync_thunk(void* user, alia_display_list const* list)
    {
        auto* self = static_cast<dom_test_rig*>(user);
        alia_dom_driver_update(self->driver, list);
        self->doc.apply(self->driver);
    }

    static void
    hit_test_thunk(void* user, alia_vec2f point, alia_platform_hit* out)
    {
        auto* self = static_cast<dom_test_rig*>(user);
        self->doc.apply(self->driver);
        *out = {};
        fake_dom_hit const hit = self->doc.hit_test(point.x, point.y);
        if (hit.kind == ALIA_DOM_NODE_HIT_REGION)
        {
            out->kind = ALIA_PLATFORM_HIT_ELEMENT;
            out->element
                = alia_dom_driver_element_for_node(self->driver, hit.node);
        }
        else if (hit.kind == ALIA_DOM_NODE_SURFACE)
        {
            out->kind = ALIA_PLATFORM_HIT_SURFACE;
            out->surface
                = alia_dom_driver_surface_for_node(self->driver, hit.node);
            out->surface_point = hit.local;
        }
    }

    static alia_vec2f
    get_scroll_offset_thunk(void* user, alia_element_id id)
    {
        auto* self = static_cast<dom_test_rig*>(user);
        alia_platform_ops const ops
            = alia_dom_driver_platform_ops(self->driver);
        return ops.get_scroll_offset(ops.user, id);
    }

    static void
    set_scroll_offset_thunk(void* user, alia_element_id id, alia_vec2f offset)
    {
        auto* self = static_cast<dom_test_rig*>(user);
        alia_platform_ops const ops
            = alia_dom_driver_platform_ops(self->driver);
        ops.set_scroll_offset(ops.user, id, offset);
        alia_ui_mark_dirty(self->ui);
    }

    dom_test_rig(
        alia_vec2i size, std::function<void(alia_ui_context*)> controller_fn)
        : fn(std::move(controller_fn))
    {
        ui_storage = alia_object_alloc(alia_ui_system_object_spec());
        REQUIRE(ui_storage != nullptr);
        ui = alia_ui_system_init(
            ui_storage,
            alia_ui_controller{.fn = controller_thunk, .user_data = this},
            size,
            alia_memory_ops_system());
        REQUIRE(ui != nullptr);
        alia_ui_surface_set_dpi(ui, 96.f);

        driver_storage = alia_object_alloc(alia_dom_driver_object_spec());
        REQUIRE(driver_storage != nullptr);
        driver = alia_dom_driver_init(driver_storage);
        REQUIRE(driver != nullptr);
        alia_dom_driver_attach(driver, ui);

        alia_platform_ops ops = alia_dom_driver_platform_ops(driver);
        ops.sync = sync_thunk;
        ops.hit_test = hit_test_thunk;
        ops.set_cursor = set_cursor_thunk;
        ops.get_scrollbar_gutter = nullptr;
        ops.get_scroll_offset = get_scroll_offset_thunk;
        ops.set_scroll_offset = set_scroll_offset_thunk;
        ops.user = this;
        alia_ui_system_set_platform_ops(ui, &ops);
    }

    ~dom_test_rig()
    {
        alia_dom_driver_destroy(driver);
        alia_object_free(driver_storage);
        alia_ui_system_destroy(ui);
        alia_object_free(ui_storage);
    }

    // Run one frame and return the number of DOM ops that it applied.
    size_t
    step_frame()
    {
        alia_ui_system_update(ui);
        alia_ui_render(ui);
        doc.apply(driver);
        size_t const count = doc.applied_op_count - ops_before_frame;
        ops_before_frame = doc.applied_op_count;
        return count;
    }

    void
    pointer_move(float x, float y)
    {
        alia_ui_enqueue_mouse_motion(ui, {x, y});
    }

    void
    pointer_down(float x, float y, alia_button_t button = ALIA_BUTTON_LEFT)
    {
        pointer_move(x, y);
        alia_ui_enqueue_mouse_press(ui, {x, y}, button, 0);
    }

    void
    pointer_up(float x, float y, alia_button_t button = ALIA_BUTTON_LEFT)
    {
        pointer_move(x, y);
        alia_ui_enqueue_mouse_release(ui, {x, y}, button, 0);
    }
};

} // namespace

TEST_CASE(
    "DOM driver reconciles primitives incrementally and removes stale nodes")
{
    bool show_extra = true;
    int clicks = 0;

    dom_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, ALIA_GROW, 8.f);

        if (alia_button_begin(ctx, 0, 0) == ALIA_BUTTON_RESULT_ACTIVATED)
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

        static alia_substrate_block_spec cond_spec = {};
        alia_substrate_anchor* anchor
            = alia_substrate_use_anchor(alia_ctx_kernel(ctx));
        if (show_extra)
        {
            alia_substrate_begin_block(
                alia_ctx_kernel(ctx), anchor, &cond_spec);
            alia_instance_id const box_id
                = alia_substrate_use_id(alia_ctx_kernel(ctx));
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
            cond_spec = alia_substrate_end_block(alia_ctx_kernel(ctx));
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

    rig.pointer_move(cx, cy);
    rig.step_frame();
    CHECK(rig.last_cursor == ALIA_CURSOR_POINTER);

    rig.pointer_down(cx, cy);
    rig.pointer_up(cx, cy);
    rig.step_frame();
    CHECK(clicks == 1);

    // Clicking outside any hit region (e.g. native text / empty background)
    // leaves `hot_element` clear and does not trigger the button.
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
        alia_scroll_view_begin(ctx, ALIA_GROW, ALIA_SCROLL_VIEW_Y);
        alia_layout_column_begin(ctx, ALIA_FILL_X, 0.f);

        // Tall spacer pushing the slider below the 120px viewport (y >= 200).
        alia_separator(ctx, ALIA_FLUSH, {200.f, 200.f});

        alia_double_signal sig = {
            .flags = ALIA_SIGNAL_READABLE | ALIA_SIGNAL_WRITABLE,
            .value = slider_val,
        };
        bottom_slider_id
            = alia_slider(ctx, &sig, 0.0, 100.0, 1.0, ALIA_FILL_X, false);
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
    static alia_substrate_block_spec keyed_specs[2] = {};

    dom_test_rig rig({200, 120}, [&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, ALIA_GROW, 4.f);

        alia_substrate_key_table* table = alia_substrate_use_key_table(
            alia_ctx_kernel(ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL);
        alia_substrate_key_scope* scope
            = alia_substrate_begin_key_scope(alia_ctx_kernel(ctx), table);

        auto emit_box = [&](uint64_t key, alia_srgba8 color) {
            alia_substrate_begin_keyed_block(
                alia_ctx_kernel(ctx),
                scope,
                alia_id_view_make_u64(key),
                &keyed_specs[key]);
            alia_instance_id const box_id
                = alia_substrate_use_id(alia_ctx_kernel(ctx));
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
            keyed_specs[key]
                = alia_substrate_end_keyed_block(alia_ctx_kernel(ctx));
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
    static alia_substrate_block_spec keyed_specs[8] = {};

    dom_test_rig rig({200, 300}, [&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, ALIA_GROW, 4.f);

        alia_substrate_key_table* table = alia_substrate_use_key_table(
            alia_ctx_kernel(ctx), ALIA_SUBSTRATE_KEY_TABLE_NORMAL);
        alia_substrate_key_scope* scope
            = alia_substrate_begin_key_scope(alia_ctx_kernel(ctx), table);
        for (uint64_t const key : keys)
        {
            alia_substrate_begin_keyed_block(
                alia_ctx_kernel(ctx),
                scope,
                alia_id_view_make_u64(key),
                &keyed_specs[key]);
            alia_instance_id const box_id
                = alia_substrate_use_id(alia_ctx_kernel(ctx));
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
            keyed_specs[key]
                = alia_substrate_end_keyed_block(alia_ctx_kernel(ctx));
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
    static alia_substrate_block_spec outer_spec = {};
    static alia_substrate_block_spec inner_spec = {};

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

        box(ctx, alia_substrate_use_id(kernel));

        alia_substrate_anchor* const inserted_anchor
            = alia_substrate_use_anchor(kernel);
        static alia_substrate_block_spec inserted_spec = {};
        if (insert_box)
        {
            alia_substrate_begin_block(
                kernel, inserted_anchor, &inserted_spec);
            box(ctx, alia_substrate_use_id(kernel));
            inserted_spec = alia_substrate_end_block(kernel);
        }

        // The block holds two boxes of its own and one in a nested block.
        alia_substrate_anchor* const outer = alia_substrate_use_anchor(kernel);
        if (!show_block || reactivate_block)
        {
            alia_substrate_deactivate_anchor(
                alia_ctx_substrate_system(kernel), outer);
        }
        if (show_block)
        {
            alia_substrate_begin_block(kernel, outer, &outer_spec);
            box(ctx, alia_substrate_use_id(kernel));
            box(ctx, alia_substrate_use_id(kernel));
            alia_substrate_anchor* const inner
                = alia_substrate_use_anchor(kernel);
            alia_substrate_begin_block(kernel, inner, &inner_spec);
            box(ctx, alia_substrate_use_id(kernel));
            inner_spec = alia_substrate_end_block(kernel);
            outer_spec = alia_substrate_end_block(kernel);
        }

        box(ctx, alia_substrate_use_id(kernel));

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
            = alia_substrate_use_id(alia_ctx_kernel(ctx));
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

namespace {

// A measurer for the DOM text engine in which every byte is half the font
// size wide and the ascender and descender are 80% and 20% of it.
void
fake_font_metrics(
    void*, alia_dom_font const*, float size, alia_font_metrics* out)
{
    *out = alia_font_metrics{
        .em_size = size,
        .line_height = size,
        .ascender = size * 0.8f,
        .descender = -size * 0.2f,
        .underline_y = -1.f,
        .underline_thickness = 1.f,
        .cap_height = size * 0.7f};
}

void
fake_measure(
    void*,
    alia_dom_font const*,
    float size,
    char const*,
    uint32_t const* starts,
    uint32_t const* ends,
    size_t count,
    float* widths)
{
    for (size_t i = 0; i != count; ++i)
        widths[i] = float(ends[i] - starts[i]) * size * 0.5f;
}

} // namespace

TEST_CASE("DOM text engine lays out text as text nodes")
{
    alia_dom_text_engine* engine = alia_dom_text_engine_create(
        {.user = nullptr,
         .font_metrics = fake_font_metrics,
         .measure = fake_measure});
    // The engine must outlive the UI (which releases its blocks), so it's
    // destroyed by a guard that's declared before the rig.
    struct engine_guard
    {
        alia_dom_text_engine* engine;
        ~engine_guard()
        {
            alia_dom_text_engine_destroy(engine);
        }
    } const guard{engine};

    char const* flowed = "Hello wide world\nsecond";
    bool in_flow = true;
    dom_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, 0, 0.f);
        if (in_flow)
        {
            alia_layout_flow_begin(ctx, ALIA_FILL_X, 0.f, 0.f, 0.f);
            alia_text(
                ctx,
                0,
                alia_text_input_signal_make(
                    flowed,
                    ALIA_TEXT_LENGTH_NULL_TERMINATED,
                    alia_id_view_make_u64(1)),
                nullptr);
            alia_layout_flow_end(ctx);
        }
        else
        {
            // Outside of a flow, text is drawn as a single run, so control
            // characters are dropped.
            alia_text(
                ctx,
                0,
                alia_text_input_signal_make(
                    "a\tb c",
                    ALIA_TEXT_LENGTH_NULL_TERMINATED,
                    alia_id_view_make_u64(2)),
                nullptr);
        }
        alia_layout_column_end(ctx);
    });

    alia_typeface_id const typeface = alia_dom_text_engine_add_typeface(
        engine,
        rig.ui,
        alia_dom_font{
            .family = "Test, serif", .weight = 400, .italic = false});
    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_NATIVE, alia_font{typeface, 20.f});

    // Renderers get the typeface's font from the engine.
    alia_dom_font font{};
    REQUIRE(alia_dom_text_engine_typeface_font(engine, typeface, &font));
    CHECK(std::string(font.family) == "Test, serif");
    CHECK(font.src == nullptr);
    CHECK(font.weight == 400);
    CHECK(!font.italic);
    CHECK(font.display == ALIA_DOM_FONT_DISPLAY_AUTO);
    CHECK(!alia_dom_text_engine_typeface_font(
        engine, alia_typeface_id(typeface + 100), &font));

    // The font file and display policy come along with the rest of the font.
    alia_typeface_id const icons = alia_dom_text_engine_add_typeface(
        engine,
        rig.ui,
        alia_dom_font{
            .family = "Icons",
            .src = "fonts/icons.ttf",
            .weight = 400,
            .italic = false,
            .display = ALIA_DOM_FONT_DISPLAY_BLOCK,
            .block_ms = 0});
    REQUIRE(alia_dom_text_engine_typeface_font(engine, icons, &font));
    REQUIRE(font.src);
    CHECK(std::string(font.src) == "fonts/icons.ttf");
    CHECK(font.display == ALIA_DOM_FONT_DISPLAY_BLOCK);

    auto text_nodes = [&] {
        std::vector<fake_dom_node const*> nodes;
        for (auto const& [id, node] : rig.doc.nodes)
        {
            if (node.kind == ALIA_DOM_NODE_TEXT)
                nodes.push_back(&node);
        }
        std::sort(
            nodes.begin(),
            nodes.end(),
            [](fake_dom_node const* a, fake_dom_node const* b) {
                return a->bounds.min.y != b->bounds.min.y
                         ? a->bounds.min.y < b->bounds.min.y
                         : a->bounds.min.x < b->bounds.min.x;
            });
        return nodes;
    };

    rig.step_frame();
    {
        // Each word is its own run, and the hard break starts a new line.
        std::vector<fake_dom_node const*> const nodes = text_nodes();
        REQUIRE(nodes.size() == 4);
        char const* const words[] = {"Hello", "wide", "world", "second"};
        for (size_t i = 0; i != 4; ++i)
        {
            CAPTURE(i);
            CHECK(nodes[i]->text == words[i]);
            CHECK(
                nodes[i]->bounds.size.x
                == doctest::Approx(10.f * float(nodes[i]->text.size())));
            CHECK(nodes[i]->bounds.size.y == doctest::Approx(20.f));
            CHECK(nodes[i]->text_style.typeface == typeface);
            CHECK(nodes[i]->text_style.font_size == doctest::Approx(20.f));
            CHECK(nodes[i]->text_style.baseline == doctest::Approx(16.f));
        }
        // The words on the first line are separated by measured spaces.
        CHECK(
            nodes[1]->bounds.min.x
            == doctest::Approx(nodes[0]->bounds.min.x + 60.f));
        CHECK(
            nodes[0]->bounds.min.y == doctest::Approx(nodes[2]->bounds.min.y));
        CHECK(nodes[3]->bounds.min.y > nodes[0]->bounds.min.y);
    }

    in_flow = false;
    alia_ui_mark_dirty(rig.ui);
    rig.step_frame();
    {
        std::vector<fake_dom_node const*> const nodes = text_nodes();
        REQUIRE(nodes.size() == 1);
        CHECK(nodes[0]->text == "ab c");
        // The run spans all of the measured segments (including the control
        // character, which the measurer still measured).
        CHECK(nodes[0]->bounds.size.x == doctest::Approx(50.f));
    }
}

TEST_CASE("DOM text engine draws icons as square text nodes")
{
    alia_dom_text_engine* engine = alia_dom_text_engine_create(
        {.user = nullptr,
         .font_metrics = fake_font_metrics,
         .measure = fake_measure});
    struct engine_guard
    {
        alia_dom_text_engine* engine;
        ~engine_guard()
        {
            alia_dom_text_engine_destroy(engine);
        }
    } const guard{engine};

    alia_typeface_id icons = ALIA_TYPEFACE_ID_INVALID;
    dom_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const id
            = alia_substrate_use_id(alia_ctx_kernel(ctx));
        if (alia_is_draw_pass(ctx))
        {
            alia_draw_icon(
                ctx,
                alia_draw_id_make(id, 0),
                0,
                alia_icon{.typeface = icons, .codepoint = 0xe5ca},
                {{10.f, 10.f}, {24.f, 24.f}},
                {0, 0, 0, 255});
        }
    });

    icons = alia_dom_text_engine_add_typeface(
        engine,
        rig.ui,
        alia_dom_font{.family = "Icons", .weight = 400, .italic = false});

    rig.step_frame();
    std::vector<fake_dom_node const*> nodes;
    for (auto const& [id, node] : rig.doc.nodes)
    {
        if (node.kind == ALIA_DOM_NODE_TEXT)
            nodes.push_back(&node);
    }
    REQUIRE(nodes.size() == 1);
    fake_dom_node const& node = *nodes[0];

    // The node is the square, with the glyph's UTF-8 as its text and the
    // square's side as its font size.
    CHECK(node.text == "\xee\x97\x8a");
    CHECK(node.bounds.min.x == doctest::Approx(10.f));
    CHECK(node.bounds.min.y == doctest::Approx(10.f));
    CHECK(node.bounds.size.x == doctest::Approx(24.f));
    CHECK(node.bounds.size.y == doctest::Approx(24.f));
    CHECK(node.text_style.typeface == icons);
    CHECK(node.text_style.font_size == doctest::Approx(24.f));
    // The ascender and descender (80% and 20% of the font size) are centered
    // in the square, which here means that they exactly fill it.
    CHECK(node.text_style.baseline == doctest::Approx(24.f * 0.8f));
}

TEST_CASE("DOM driver stress: 1000-row scroll_view unchanged frame is zero-op")
{
    // 1000 rows keeps the test fast while still exercising the O(N) cursor
    // fast path on a large container.
    constexpr int k_rows = 1000;

    dom_test_rig rig({240, 320}, [&](alia_ui_context* ctx) {
        alia_scroll_view_begin(ctx, ALIA_GROW, ALIA_SCROLL_VIEW_Y);
        alia_layout_column_begin(ctx, ALIA_FILL_X, 0.f);
        for (int i = 0; i < k_rows; ++i)
        {
            alia_instance_id const box_id
                = alia_substrate_use_id(alia_ctx_kernel(ctx));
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
            = alia_substrate_use_id(alia_ctx_kernel(ctx));
        scroll_id = alia_element_id_make(base, 0, 0);
        target = alia_element_id_make(base, 1, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        bool const native = (alia_geometry_get_surface_caps(ctx)
                             & ALIA_SURFACE_CAP_NATIVE_SCROLL)
                         != 0;
        alia_platform_ops const* platform
            = alia_ui_system_get_platform_ops(alia_ctx_system(ctx));
        alia_vec2f const offset
            = platform->get_scroll_offset(platform->user, scroll_id);
        alia_geometry_push_scroll(
            ctx,
            scroll_id,
            {{20.f, 20.f}, {200.f, 100.f}},
            {200.f, 500.f},
            offset,
            2,
            native);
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
        alia_geometry_pop_scroll(ctx);
    });

    rig.step_frame();

    fake_dom_node const* scroll
        = find_single_node(rig.doc, ALIA_DOM_NODE_SCROLL_VIEW);
    REQUIRE(scroll != nullptr);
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
    CHECK(alia_element_id_equal(rig.ui->input.hot_element, target));

    // The core's own view of the element agrees with the DOM.
    alia_platform_ops core_only = alia_dom_driver_platform_ops(rig.driver);
    core_only.sync = nullptr;
    alia_ui_system_set_platform_ops(rig.ui, &core_only);
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    alia_mouse_hit_test_result result{};
    alia_ui_mouse_hit_test(rig.ui, 40.f, 95.f, &result);
    CHECK(alia_element_id_equal(result.target.id, target));
}

TEST_CASE("DOM driver embeds GPU surfaces and the core hit-tests them")
{
    alia_instance_id surface_id = ALIA_INSTANCE_ID_NONE;
    alia_element_id gpu_target = ALIA_ELEMENT_ID_NONE;
    alia_element_id dom_target = ALIA_ELEMENT_ID_NONE;

    dom_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx));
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

    // Pointing into the surface goes through the platform (which finds the
    // surface) and then the core (which finds the element).
    rig.pointer_move(165.f, 135.f);
    rig.step_frame();
    CHECK(alia_element_id_equal(rig.ui->input.hot_element, gpu_target));

    rig.pointer_move(20.f, 20.f);
    rig.step_frame();
    CHECK(alia_element_id_equal(rig.ui->input.hot_element, dom_target));

    // This is over the surface, but not over anything in it.
    rig.pointer_move(280.f, 230.f);
    rig.step_frame();
    CHECK(!alia_element_id_is_valid(rig.ui->input.hot_element));
}

TEST_CASE("DOM driver places overlays in the root container")
{
    alia_element_id scroll_id = ALIA_ELEMENT_ID_NONE;
    alia_element_id popup = ALIA_ELEMENT_ID_NONE;

    dom_test_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx));
        scroll_id = alia_element_id_make(base, 0, 0);
        popup = alia_element_id_make(base, 1, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        alia_geometry_push_scroll(
            ctx,
            scroll_id,
            {{20.f, 20.f}, {100.f, 50.f}},
            {100.f, 300.f},
            {0.f, 0.f},
            2,
            true);
        alia_box const bounds = alia_geometry_push_overlay(ctx);
        dom_leaf(
            ctx,
            popup,
            {{bounds.min.x + 150.f, bounds.min.y + 100.f}, {60.f, 40.f}});
        alia_geometry_pop_overlay(ctx);
        alia_geometry_pop_scroll(ctx);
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
    CHECK(alia_element_id_equal(rig.ui->input.hot_element, popup));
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
        CHECK(alia_element_id_equal(rig.ui->input.hot_element, point));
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
            = alia_substrate_use_id(alia_ctx_kernel(ctx));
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
