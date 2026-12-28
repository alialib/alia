#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/batching.h>
#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/drawing/shader.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/input/pointer.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/input_processing.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>
#include <alia/impl/events.hpp>
#include <alia/ui/system/object.h>

#include <alia/test/ui/scroll_scope.hpp>
#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

namespace {

// scrollbar colors for scroll containers that are scrolled natively
alia_scrollbar_colors const k_native_scrollbars
    = {.thumb = {10, 20, 30, 255}, .track = {40, 50, 60, 128}};

// captured observation of one draw command
struct observed_command
{
    alia_draw_id draw_id = ALIA_DRAW_ID_NONE;
    alia_box resolved_box = {};
};

// captured observation of one batch
struct observed_batch
{
    alia_draw_target_id target = ALIA_DRAW_TARGET_PRIMARY;
    alia_z_index z_index = 0;
    alia_box clip = {};
    alia_draw_material_id material = ALIA_PRIMITIVE_MATERIAL_ID;
    std::vector<observed_command> commands;
};

// GPU renderer that records what it's asked to draw
struct spy_renderer
{
    // batching scratch - This is sized exactly by
    // `alia_draw_batch_scratch_size` and can't grow, so an underestimate of
    // that function fails the test.
    std::vector<uint64_t> scratch;
    alia_draw_target_id current_target = ALIA_DRAW_TARGET_PRIMARY;
    std::vector<observed_batch> batches;
    // surfaces that were rendered, in order
    std::vector<alia_surface_index> rendered_surfaces;

    void
    clear()
    {
        current_target = ALIA_DRAW_TARGET_PRIMARY;
        batches.clear();
        rendered_surfaces.clear();
    }

    static void
    begin_target(void* user, alia_draw_target_id target)
    {
        static_cast<spy_renderer*>(user)->current_target = target;
    }

    static void
    draw_batch(
        void* user,
        alia_draw_execution_context const* exec,
        alia_draw_batch const* draw_batch)
    {
        auto* self = static_cast<spy_renderer*>(user);
        if (draw_batch->count == 0)
            return;

        observed_batch batch{};
        batch.target = self->current_target;
        batch.z_index = draw_batch->z_index;
        batch.material = draw_batch->material_id;
        batch.clip = draw_batch->clip;
        for (uint32_t i = 0; i != draw_batch->count; ++i)
        {
            alia_draw_command_header const* header
                = &exec->list->headers[draw_batch->command_indices[i]];
            observed_command oc{};
            oc.draw_id = alia_draw_header_id(header);
            if (draw_batch->material_id == ALIA_PRIMITIVE_MATERIAL_ID)
            {
                auto const* prim
                    = static_cast<alia_draw_primitive_command const*>(
                        alia_draw_command_payload(exec, header));
                oc.resolved_box
                    = alia_draw_resolve_box(exec, header->scope, prim->box);
            }
            batch.commands.push_back(oc);
        }
        self->batches.push_back(batch);
    }

    static void
    render(
        void* user, alia_display_list const* list, alia_surface_index surface)
    {
        auto* self = static_cast<spy_renderer*>(user);
        self->rendered_surfaces.push_back(surface);
        alia_draw_batch_ops const ops = {
            .begin_target = begin_target,
            .draw_batch = draw_batch,
            .user = self,
        };
        size_t const scratch_size
            = alia_draw_batch_scratch_size(list, surface);
        self->scratch.assign(scratch_size / sizeof(uint64_t), 0);
        alia_bump_allocator alloc;
        alia_bump_allocator_bind(
            &alloc,
            self->scratch.data(),
            scratch_size,
            alia_grow_callback_none());
        alia_draw_batch_stats const stats
            = alia_draw_batch_surface(list, surface, &alloc, &ops);
        REQUIRE(alloc.offset <= scratch_size);
        REQUIRE(stats.batch_count <= stats.command_count);
    }

    alia_renderer_ops
    ops()
    {
        alia_renderer_ops ops{};
        ops.render = render;
        ops.user = this;
        return ops;
    }
};

// a UI system with a GPU root surface that's rendered by a spy renderer
struct display_test_rig : alia::test::ui_system_rig
{
    spy_renderer gpu;

    display_test_rig(
        alia_vec2i size,
        std::function<void(alia_ui_context*)> controller_fn,
        alia_memory_ops memory_ops = alia_memory_ops_system())
        : ui_system_rig(size, std::move(controller_fn), memory_ops)
    {
        alia_renderer_ops const ops = gpu.ops();
        alia_ui_system_set_renderer(ui, ALIA_SURFACE_KIND_GPU, &ops);
    }

    // Make the root surface native (with the given capabilities) and leave
    // hit testing to the core.
    void
    use_native_root(alia_surface_caps_t caps)
    {
        alia_native_ops ops = alia_native_ops_default();
        ops.root_surface_kind = ALIA_SURFACE_KIND_NATIVE;
        ops.native_surface_caps = caps;
        alia_ui_system_set_native_ops(ui, &ops);
    }

    void
    update_and_render()
    {
        gpu.clear();
        alia_ui_system_update(ui);
        alia_ui_render(ui);
    }

    alia_display_list const&
    drawn() const
    {
        alia_display_list const* list
            = alia_ui_latest_display_list(ui, ALIA_OUTPUT_DRAW);
        REQUIRE(list != nullptr);
        return *list;
    }

    alia_element_id
    hit(alia_vec2f p) const
    {
        alia_mouse_hit_test_result result{};
        alia_ui_mouse_hit_test(ui, p.x, p.y, &result);
        return result.target.id;
    }

    observed_command const*
    find_command(alia_draw_id id) const
    {
        for (auto const& batch : gpu.batches)
            for (auto const& cmd : batch.commands)
                if (alia_draw_id_equal(cmd.draw_id, id))
                    return &cmd;
        return nullptr;
    }

    observed_batch const*
    find_batch_containing(alia_draw_id id) const
    {
        for (auto const& batch : gpu.batches)
            for (auto const& cmd : batch.commands)
                if (alia_draw_id_equal(cmd.draw_id, id))
                    return &batch;
        return nullptr;
    }
};

alia_vec2f
center_of(alia_box const& box)
{
    return {box.min.x + box.size.x * 0.5f, box.min.y + box.size.y * 0.5f};
}

bool
same_box(alia_box const& a, alia_box const& b)
{
    return a.min.x == b.min.x && a.min.y == b.min.y && a.size.x == b.size.x
        && a.size.y == b.size.y;
}

// Find the element whose ID is `id`.
alia_display_element const*
find_element(alia_display_list const& list, alia_element_id id)
{
    for (alia_element_index i = 0; i != list.element_count; ++i)
    {
        if (alia_element_id_equal(list.elements[i].element_id, id))
            return &list.elements[i];
    }
    return nullptr;
}

// Get the items of `scope`, in order.
std::vector<alia_display_scope_item>
items_of(alia_display_list const& list, alia_scope_index scope)
{
    std::vector<alia_display_scope_item> items;
    for (alia_scope_item_index i = list.scopes[scope].first_item;
         i != ALIA_SCOPE_ITEM_INDEX_NONE;
         i = list.scope_items[i].next)
    {
        items.push_back(list.scope_items[i]);
    }
    return items;
}

// Get the child scopes of `scope`, in order.
std::vector<alia_scope_index>
children_of(alia_display_list const& list, alia_scope_index scope)
{
    std::vector<alia_scope_index> children;
    for (alia_display_scope_item const& item : items_of(list, scope))
    {
        if (item.child != ALIA_SCOPE_INDEX_NONE)
            children.push_back(item.child);
    }
    return children;
}

// Draw a box and record an element for it.
void
leaf(
    alia_ui_context* ctx,
    alia_element_id id,
    alia_box box,
    alia_z_index plane = ALIA_Z_PLANE_CONTENT)
{
    alia_element_box_region(ctx, id, &box, plane, ALIA_REGION_MOUSE);
    if (alia_is_draw_pass(ctx))
    {
        alia_draw_rounded_box(
            ctx,
            {id.instance, id.part},
            alia_z(ctx, plane),
            box,
            {100, 100, 100, 255},
            0.f);
    }
}

} // namespace

TEST_CASE("display list: z-order, clip nesting, and translation")
{
    // These are captured during the output pass, so hit-test points are
    // derived from the same boxes that the UI actually used.
    alia_box box_a = {};
    alia_box box_b = {};
    alia_box box_clipped_full = {};
    alia_box box_clipped_inner = {};
    alia_box box_translated = {};
    bool captured = false;

    alia_element_id hit_a = ALIA_ELEMENT_ID_NONE;
    alia_element_id hit_b = ALIA_ELEMENT_ID_NONE;
    alia_element_id hit_clipped = ALIA_ELEMENT_ID_NONE;
    alia_element_id hit_translated = ALIA_ELEMENT_ID_NONE;

    alia_draw_id draw_bg = ALIA_DRAW_ID_NONE;
    alia_draw_id draw_fg = ALIA_DRAW_ID_NONE;
    alia_draw_id draw_clipped = ALIA_DRAW_ID_NONE;
    alia_draw_id draw_translated = ALIA_DRAW_ID_NONE;

    display_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        draw_bg = alia_draw_id_make(base, 0);
        draw_fg = alia_draw_id_make(base, 1);
        draw_clipped = alia_draw_id_make(base, 2);
        draw_translated = alia_draw_id_make(base, 3);
        hit_a = alia_element_id_make(base, 4, 0);
        hit_b = alia_element_id_make(base, 5, 0);
        hit_clipped = alia_element_id_make(base, 6, 0);
        hit_translated = alia_element_id_make(base, 7, 0);

        if (alia::is_refresh_event(*ctx))
        {
            alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 8.f);
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics{.size = {80.f, 40.f}}, 0);
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics{.size = {80.f, 40.f}}, 0);
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics{.size = {80.f, 40.f}}, 0);
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics{.size = {40.f, 40.f}}, 0);
            alia_layout_column_end(ctx);
            return;
        }

        alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 8.f);

        // Background-plane leaf.
        {
            alia_box const box = alia_layout_consume_box(ctx);
            box_a = box;
            alia_element_box_region(
                ctx, hit_a, &box, ALIA_Z_PLANE_BACKGROUND, ALIA_REGION_MOUSE);
            if (alia_is_draw_pass(ctx))
            {
                alia_draw_rounded_box(
                    ctx,
                    draw_bg,
                    alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                    box,
                    {40, 40, 200, 255},
                    0.f);
            }
        }

        // Content-plane leaf (higher z than background).
        {
            alia_box const box = alia_layout_consume_box(ctx);
            box_b = box;
            alia_element_box_region(
                ctx, hit_b, &box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
            if (alia_is_draw_pass(ctx))
            {
                alia_draw_rounded_box(
                    ctx,
                    draw_fg,
                    alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                    box,
                    {200, 40, 40, 255},
                    0.f);
            }
        }

        // Clipped leaf - The clip is a strict inset of the leaf box, so points
        // near the leaf edge miss while the center still hits.
        {
            alia_box const box = alia_layout_consume_box(ctx);
            box_clipped_full = box;
            alia_box const inner
                = {{box.min.x + 10.f, box.min.y + 10.f},
                   {box.size.x - 20.f, box.size.y - 20.f}};
            box_clipped_inner = inner;
            alia_geometry_push_clip_box(
                ctx, alia_draw_id_make(hit_clipped.instance, 1), inner);
            alia_element_box_region(
                ctx,
                hit_clipped,
                &box,
                ALIA_Z_PLANE_CONTENT,
                ALIA_REGION_MOUSE);
            if (alia_is_draw_pass(ctx))
            {
                alia_draw_rounded_box(
                    ctx,
                    draw_clipped,
                    alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                    box,
                    {40, 200, 40, 255},
                    0.f);
            }
            alia_geometry_pop_clip_box(ctx);
        }

        // Translated leaf - The translation shifts both the draw commands and
        // the elements by +20 in X.
        {
            alia_geometry_push_translation(ctx, {20.f, 0.f});
            alia_box const box = alia_layout_consume_box(ctx);
            box_translated = alia_box_translate(box, {20.f, 0.f});
            alia_element_box_region(
                ctx,
                hit_translated,
                &box,
                ALIA_Z_PLANE_CONTENT,
                ALIA_REGION_MOUSE);
            if (alia_is_draw_pass(ctx))
            {
                alia_draw_rounded_box(
                    ctx,
                    draw_translated,
                    alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                    box,
                    {200, 200, 40, 255},
                    0.f);
            }
            alia_geometry_pop_translation(ctx);
        }

        alia_layout_column_end(ctx);
        captured = true;
    });

    rig.update_and_render();
    REQUIRE(captured);

    // Batches are on the primary target, use the primitive material, and are
    // ordered by nondecreasing z.
    REQUIRE(rig.gpu.batches.size() >= 2);
    alia_z_index last_z = 0;
    bool have_last_z = false;
    for (auto const& batch : rig.gpu.batches)
    {
        CHECK(batch.target == ALIA_DRAW_TARGET_PRIMARY);
        CHECK(batch.material == ALIA_PRIMITIVE_MATERIAL_ID);
        if (have_last_z)
            CHECK(batch.z_index >= last_z);
        last_z = batch.z_index;
        have_last_z = true;
    }

    observed_command const* cmd_bg = rig.find_command(draw_bg);
    observed_command const* cmd_fg = rig.find_command(draw_fg);
    observed_command const* cmd_clipped = rig.find_command(draw_clipped);
    observed_command const* cmd_translated = rig.find_command(draw_translated);
    REQUIRE(cmd_bg != nullptr);
    REQUIRE(cmd_fg != nullptr);
    REQUIRE(cmd_clipped != nullptr);
    REQUIRE(cmd_translated != nullptr);

    observed_batch const* batch_bg = rig.find_batch_containing(draw_bg);
    observed_batch const* batch_fg = rig.find_batch_containing(draw_fg);
    REQUIRE(batch_bg != nullptr);
    REQUIRE(batch_fg != nullptr);
    CHECK(batch_bg->z_index < batch_fg->z_index);

    // The clipped command has a different clip from the unclipped content leaf
    // (and therefore a different batch key).
    observed_batch const* batch_clipped
        = rig.find_batch_containing(draw_clipped);
    REQUIRE(batch_clipped != nullptr);
    CHECK(
        batch_clipped->clip.min.x == doctest::Approx(box_clipped_inner.min.x));
    CHECK(
        batch_clipped->clip.min.y == doctest::Approx(box_clipped_inner.min.y));

    // The translation is applied through the command's scope.
    CHECK(
        cmd_translated->resolved_box.min.x
        == doctest::Approx(box_translated.min.x));
    CHECK(
        cmd_translated->resolved_box.min.y
        == doctest::Approx(box_translated.min.y));

    // Hit tests use the same boxes that were captured during the output pass.
    alia_mouse_hit_test_result hit{};

    alia_ui_mouse_hit_test(
        rig.ui,
        box_a.min.x + box_a.size.x * 0.5f,
        box_a.min.y + box_a.size.y * 0.5f,
        &hit);
    CHECK(alia_element_id_equal(hit.target.id, hit_a));

    alia_ui_mouse_hit_test(
        rig.ui,
        box_b.min.x + box_b.size.x * 0.5f,
        box_b.min.y + box_b.size.y * 0.5f,
        &hit);
    CHECK(alia_element_id_equal(hit.target.id, hit_b));

    // Outside the inset clip, even though still inside the leaf layout box.
    alia_ui_mouse_hit_test(
        rig.ui,
        box_clipped_full.min.x + 2.f,
        box_clipped_full.min.y + 2.f,
        &hit);
    CHECK(!alia_element_id_is_valid(hit.target.id));

    // Inside the inset clip.
    alia_ui_mouse_hit_test(
        rig.ui,
        box_clipped_inner.min.x + box_clipped_inner.size.x * 0.5f,
        box_clipped_inner.min.y + box_clipped_inner.size.y * 0.5f,
        &hit);
    CHECK(alia_element_id_equal(hit.target.id, hit_clipped));

    alia_ui_mouse_hit_test(
        rig.ui,
        box_translated.min.x + box_translated.size.x * 0.5f,
        box_translated.min.y + box_translated.size.y * 0.5f,
        &hit);
    CHECK(alia_element_id_equal(hit.target.id, hit_translated));
}

TEST_CASE("display list: later equal-z element wins")
{
    alia_element_id first = ALIA_ELEMENT_ID_NONE;
    alia_element_id second = ALIA_ELEMENT_ID_NONE;
    alia_box overlap = {};

    display_test_rig rig({200, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        first = alia_element_id_make(base, 0, 0);
        second = alia_element_id_make(base, 1, 0);

        if (alia::is_refresh_event(*ctx))
        {
            alia_layout_zstack_begin(ctx, ALIA_DEFAULT_LAYOUT);
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics{.size = {100.f, 100.f}}, 0);
            alia_layout_leaf_emit(
                ctx, alia_layout_content_metrics{.size = {100.f, 100.f}}, 0);
            alia_layout_zstack_end(ctx);
            return;
        }

        alia_layout_zstack_begin(ctx, ALIA_DEFAULT_LAYOUT);
        {
            alia_box const a = alia_layout_consume_box(ctx);
            overlap = a;
            alia_element_box_region(
                ctx, first, &a, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
            alia_box const b = alia_layout_consume_box(ctx);
            alia_element_box_region(
                ctx, second, &b, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
        }
        alia_layout_zstack_end(ctx);
    });

    alia_ui_system_update(rig.ui);

    alia_mouse_hit_test_result hit{};
    alia_ui_mouse_hit_test(
        rig.ui,
        overlap.min.x + overlap.size.x * 0.5f,
        overlap.min.y + overlap.size.y * 0.5f,
        &hit);
    CHECK(alia_element_id_equal(hit.target.id, second));
}

TEST_CASE("display list: scroll input goes to what's under its own position")
{
    // Two side-by-side regions accept scroll input.
    alia_element_id left = ALIA_ELEMENT_ID_NONE;
    alia_element_id right = ALIA_ELEMENT_ID_NONE;
    alia_vec2f left_delta = {0.f, 0.f};
    alia_vec2f right_delta = {0.f, 0.f};
    alia_box const left_box = {{0.f, 0.f}, {100.f, 100.f}};
    alia_box const right_box = {{100.f, 0.f}, {100.f, 100.f}};

    display_test_rig rig({200, 100}, [&](alia_ui_context* ctx) {
        alia_instance_id const id
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        left = alia_element_id_make(id, 0, 0);
        right = alia_element_id_make(id, 1, 0);
        if (alia::is_refresh_event(*ctx))
            return;
        alia_element_box_region(
            ctx,
            left,
            &left_box,
            ALIA_Z_PLANE_CONTENT,
            ALIA_REGION_SCROLL_INPUT);
        alia_element_box_region(
            ctx,
            right,
            &right_box,
            ALIA_Z_PLANE_CONTENT,
            ALIA_REGION_SCROLL_INPUT);
        alia_vec2f delta;
        if (alia_element_detect_scroll(ctx, left, &delta))
            left_delta = alia_vec2f_add(left_delta, delta);
        if (alia_element_detect_scroll(ctx, right, &delta))
            right_delta = alia_vec2f_add(right_delta, delta);
    });

    alia_ui_system_update(rig.ui);

    // The pointer was last reported over the left region, but the wheel
    // arrives over the right one without a motion event in between.
    alia_ui_enqueue_mouse_motion(rig.ui, {50.f, 50.f});
    alia_ui_system_update(rig.ui);
    alia_ui_enqueue_scroll(rig.ui, {150.f, 50.f}, {0.f, 30.f});
    alia_ui_system_update(rig.ui);

    CHECK(left_delta.y == 0.f);
    CHECK(right_delta.y == 30.f);
    CHECK(rig.ui->input.mouse_position.x == 150.f);
}

TEST_CASE("display list: elements of one instance are told apart by part")
{
    // These stand in for the data points of a chart, which share one instance
    // ID and are numbered by part.
    alia_element_id chart = ALIA_ELEMENT_ID_NONE;
    auto point_box = [](uint32_t i) -> alia_box {
        return {{10.f + 30.f * float(i), 10.f}, {20.f, 20.f}};
    };

    display_test_rig rig({200, 100}, [&](alia_ui_context* ctx) {
        chart = alia_element_use_id(alia_ctx_kernel(ctx));
        if (alia::is_refresh_event(*ctx))
            return;
        for (uint32_t i = 0; i != 3; ++i)
        {
            alia_box const box = point_box(i);
            alia_element_box_region(
                ctx,
                alia_element_id_with_part(chart, i),
                &box,
                ALIA_Z_PLANE_CONTENT,
                ALIA_REGION_MOUSE);
        }
    });

    alia_ui_system_update(rig.ui);

    for (uint32_t i = 0; i != 3; ++i)
    {
        CAPTURE(i);
        alia_box const box = point_box(i);
        alia_mouse_hit_test_result hit{};
        alia_ui_mouse_hit_test(
            rig.ui,
            box.min.x + box.size.x * 0.5f,
            box.min.y + box.size.y * 0.5f,
            &hit);
        CHECK(alia_element_id_equal(
            hit.target.id, alia_element_id_with_part(chart, i)));
    }
}

TEST_CASE(
    "display list: scroll content frames don't depend on native scrolling")
{
    // A translated, clipped element inside a scrolled container should get
    // the same frame-relative geometry whether or not the container scrolls
    // natively, and it should be hit-tested at the same place on screen.
    for (bool const native : {false, true})
    {
        CAPTURE(native);

        alia_element_id scroll_id = ALIA_ELEMENT_ID_NONE;
        alia_element_id inner_id = ALIA_ELEMENT_ID_NONE;
        alia_box const viewport = {{20.f, 30.f}, {200.f, 100.f}};
        alia_vec2f const offset = {0.f, 40.f};
        alia_box const inner_box = {{10.f, 60.f}, {50.f, 20.f}};

        display_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
            alia_instance_id const base = alia_substrate_use_id(
                alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
            scroll_id = alia_element_id_make(base, 0, 0);
            inner_id = alia_element_id_make(base, 1, 0);
            if (alia::is_refresh_event(*ctx))
                return;

            alia::test::push_scroll_scope(
                ctx,
                scroll_id,
                viewport,
                {200.f, 400.f},
                offset,
                2,
                &k_native_scrollbars);
            alia_geometry_push_translation(ctx, {5.f, 0.f});
            alia_box const clip = alia_box_translate(
                {{0.f, 0.f}, {200.f, 400.f}}, alia_ctx_geometry(ctx)->offset);
            alia_geometry_push_clip_box(
                ctx, alia_draw_id_make(inner_id.instance, 1), clip);
            leaf(ctx, inner_id, inner_box);
            alia_geometry_pop_clip_box(ctx);
            alia_geometry_pop_translation(ctx);
            alia::test::pop_scroll_scope(ctx);
        });
        if (native)
            rig.use_native_root(ALIA_SURFACE_CAP_NATIVE_SCROLL);

        rig.update_and_render();
        alia_display_list const& list = rig.drawn();

        REQUIRE(list.scroll_count == 1);
        alia_display_scroll const& scroll = list.scrolls[0];
        CHECK(scroll.native == (native ? 1 : 0));
        if (native)
        {
            CHECK(scroll.scrollbar_colors.thumb.r == 10);
            CHECK(scroll.scrollbar_colors.track.a == 128);
        }
        CHECK(scroll.viewport.min.x == doctest::Approx(viewport.min.x));
        CHECK(scroll.viewport.min.y == doctest::Approx(viewport.min.y));
        CHECK(scroll.offset.y == doctest::Approx(offset.y));
        alia_display_scope const& scroll_scope = list.scopes[scroll.scope];
        CHECK(scroll_scope.kind == ALIA_SCOPE_KIND_SCROLL);
        CHECK(scroll_scope.origin.x == doctest::Approx(0.f));
        CHECK(scroll_scope.origin.y == doctest::Approx(0.f));

        // In the content frame, the element sits at its layout position plus
        // the translation.
        alia_display_element const* element = find_element(list, inner_id);
        REQUIRE(element != nullptr);
        alia_display_scope const& scope = list.scopes[element->scope];
        CHECK(scope.origin.x == doctest::Approx(5.f));
        CHECK(scope.origin.y == doctest::Approx(0.f));
        CHECK(scope.clip.min.x == doctest::Approx(5.f));
        CHECK(scope.clip.min.y == doctest::Approx(0.f));

        // On screen, it's offset by the viewport and scrolled.
        alia_vec2f const screen
            = {viewport.min.x - offset.x + 5.f + inner_box.min.x,
               viewport.min.y - offset.y + inner_box.min.y};
        alia_resolved_scope const& resolved = list.resolved[element->scope];
        CHECK(
            resolved.origin.x + element->box.min.x
            == doctest::Approx(screen.x));
        CHECK(
            resolved.origin.y + element->box.min.y
            == doctest::Approx(screen.y));
        CHECK(alia_element_id_equal(
            rig.hit({screen.x + 1.f, screen.y + 1.f}), inner_id));
        // Points that are inside the element's box but outside the viewport
        // miss.
        CHECK(!alia_element_id_is_valid(rig.hit({screen.x + 1.f, 25.f})));

        // On the GPU surface, the draw command for the element resolves to the
        // same place. (The native surface isn't drawn by the GPU renderer.)
        if (!native)
        {
            observed_command const* cmd
                = rig.find_command({inner_id.instance, inner_id.part});
            REQUIRE(cmd != nullptr);
            CHECK(cmd->resolved_box.min.x == doctest::Approx(screen.x));
            CHECK(cmd->resolved_box.min.y == doctest::Approx(screen.y));
        }
    }
}

TEST_CASE("display list: element-only and full display lists match")
{
    double value = 25.0;
    display_test_rig rig({320, 160}, [&](alia_ui_context* ctx) {
        alia_scroll_view_begin(
            ctx,
            alia_scroll_view_use(ctx),
            ALIA_GROW,
            ALIA_SCROLL_VIEW_Y,
            nullptr);
        alia_layout_column_begin(ctx, ALIA_FILL_X, 4.f);
        for (int i = 0; i != 12; ++i)
        {
            alia_double_signal sig = {
                .flags = ALIA_SIGNAL_READABLE | ALIA_SIGNAL_WRITABLE,
                .value = value,
            };
            alia_slider(
                ctx, &sig, 0.0, 100.0, 1.0, ALIA_FILL_X, false, nullptr);
        }
        alia_layout_column_end(ctx);
        alia_scroll_view_end(ctx);
    });

    alia_ui_system_update(rig.ui);
    alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    alia_display_list const* elements_only
        = alia_ui_latest_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    REQUIRE(elements_only != nullptr);
    CHECK((elements_only->flags & ALIA_OUTPUT_DRAW) == 0);
    CHECK(elements_only->header_count == 0);
    alia_display_list const& full = rig.drawn();

    REQUIRE(elements_only->scope_count == full.scope_count);
    for (alia_scope_index i = 0; i != full.scope_count; ++i)
    {
        CAPTURE(i);
        alia_display_scope const& a = elements_only->scopes[i];
        alia_display_scope const& b = full.scopes[i];
        CHECK(a.kind == b.kind);
        CHECK(a.parent == b.parent);
        // The runs can differ, since a run might only have draw commands, but
        // the child scopes can't.
        CHECK(children_of(*elements_only, i) == children_of(full, i));
        CHECK(a.origin.x == b.origin.x);
        CHECK(a.origin.y == b.origin.y);
        CHECK(a.clip.min.x == b.clip.min.x);
        CHECK(a.clip.min.y == b.clip.min.y);
        CHECK(a.clip.size.x == b.clip.size.x);
        CHECK(a.clip.size.y == b.clip.size.y);
    }
    REQUIRE(elements_only->element_count == full.element_count);
    REQUIRE(full.element_count > 0);
    for (alia_element_index i = 0; i != full.element_count; ++i)
    {
        CAPTURE(i);
        alia_display_element const& a = elements_only->elements[i];
        alia_display_element const& b = full.elements[i];
        CHECK(alia_element_id_equal(a.element_id, b.element_id));
        CHECK(a.scope == b.scope);
        CHECK(a.z == b.z);
        CHECK(a.flags == b.flags);
        CHECK(a.box.min.x == b.box.min.x);
        CHECK(a.box.min.y == b.box.min.y);
    }
}

TEST_CASE("display list: both kinds report deactivated blocks")
{
    bool show = true;
    alia_instance_id box_id = ALIA_INSTANCE_ID_NONE;
    static alia_substrate_block_type_slot slot = {};
    display_test_rig rig({200, 100}, [&](alia_ui_context* ctx) {
        alia_kernel_context* const kernel = alia_ctx_kernel(ctx);
        alia_substrate_mount_point* const mount
            = alia_substrate_use_mount_point(kernel, ALIA_SITE(nullptr));
        if (!show)
        {
            alia_substrate_deactivate_mount_point(
                alia_ctx_substrate_system(kernel), mount);
            return;
        }
        alia_substrate_begin_block(
            kernel, mount, &slot, alia_substrate_site{});
        box_id = alia_substrate_use_id(kernel, ALIA_SITE(nullptr));
        leaf(ctx, alia_element_id_here(kernel, box_id), {{0, 0}, {20, 20}});
        alia_substrate_end_block(kernel);
    });

    auto reported = [&](alia_display_list const& list) {
        std::vector<uint64_t> bases;
        for (uint32_t i = 0; i != list.deactivated_count; ++i)
        {
            CHECK(list.deactivated[i].count == 1);
            bases.push_back(list.deactivated[i].base.value);
        }
        return bases;
    };
    auto elements_list = [&]() -> alia_display_list const& {
        alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
        return *alia_ui_latest_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
    };

    alia_ui_system_update(rig.ui);
    CHECK(reported(rig.drawn()).empty());
    CHECK(reported(elements_list()).empty());

    // Each kind of display list reports the deactivation once.
    show = false;
    alia_ui_mark_dirty(rig.ui);
    alia_ui_system_update(rig.ui);
    CHECK(reported(rig.drawn()) == std::vector<uint64_t>{box_id.value});
    CHECK(reported(elements_list()) == std::vector<uint64_t>{box_id.value});
    CHECK(reported(elements_list()).empty());

    // If the block is reactivated before a kind of display list is built, that
    // kind doesn't report it.
    show = true;
    alia_ui_mark_dirty(rig.ui);
    alia_ui_system_update(rig.ui);
    show = false;
    alia_ui_mark_dirty(rig.ui);
    alia_ui_system_update(rig.ui);
    show = true;
    alia_ui_mark_dirty(rig.ui);
    alia_ui_system_update(rig.ui);
    CHECK(reported(elements_list()).empty());
}

TEST_CASE("display list: its pools can move while it's built")
{
    // Without virtual memory, the pools start small and move as they grow.
    // Freed blocks are overwritten, so anything that still refers to one shows
    // up as a difference from a UI whose pools don't move.
    static alia_memory_ops const system = alia_memory_ops_system();
    alia_memory_ops moving_ops = system;
    moving_ops.vm = nullptr;
    moving_ops.heap.free
        = [](void* user, void* ptr, size_t size, size_t alignment) {
              if (ptr)
                  std::memset(ptr, 0xcd, size);
              system.heap.free(user, ptr, size, alignment);
          };

    // Each box is in a block and a scope of its own. The first group of boxes
    // is replaced by a bigger one. That makes the pools outgrow their blocks
    // on both passes, including the pool that holds the results of finishing
    // the list, which has deactivations in it when it moves on the second one.
    constexpr int first_group_count = 500;
    constexpr int second_group_count = 1000;
    bool show_second = false;
    static alia_substrate_block_type_slot slot = {};
    auto const controller = [&](alia_ui_context* ctx) {
        alia_kernel_context* const kernel = alia_ctx_kernel(ctx);
        for (int i = 0; i != first_group_count + second_group_count; ++i)
        {
            alia_substrate_mount_point* const mount
                = alia_substrate_use_mount_point(kernel, ALIA_SITE(nullptr));
            if ((i >= first_group_count) != show_second)
            {
                alia_substrate_deactivate_mount_point(
                    alia_ctx_substrate_system(kernel), mount);
                continue;
            }
            alia_substrate_begin_block(
                kernel, mount, &slot, alia_substrate_site{});
            alia_instance_id const id
                = alia_substrate_use_id(kernel, ALIA_SITE(nullptr));
            float const x = float(i % 40) * 10.f;
            float const y = float(i / 40) * 10.f;
            alia_geometry_push_clip_box(
                ctx, alia_draw_id_make(id, 1), {{x, y}, {8, 8}});
            leaf(ctx, alia_element_id_here(kernel, id), {{x, y}, {20, 20}});
            alia_geometry_pop_clip_box(ctx);
            alia_substrate_end_block(kernel);
        }
    };
    display_test_rig fixed({400, 300}, controller);
    display_test_rig moving({400, 300}, controller, moving_ops);

    for (int pass = 0; pass != 2; ++pass)
    {
        CAPTURE(pass);
        show_second = pass == 1;
        for (display_test_rig* rig : {&fixed, &moving})
        {
            alia_ui_mark_dirty(rig->ui);
            rig->update_and_render();
        }

        alia_display_list const& a = fixed.drawn();
        alia_display_list const& b = moving.drawn();
        int const visible
            = show_second ? second_group_count : first_group_count;
        REQUIRE(b.scope_count == alia_scope_index(visible + 1));
        REQUIRE(a.scope_count == b.scope_count);
        REQUIRE(a.element_count == b.element_count);
        REQUIRE(a.header_count == b.header_count);
        int differences = 0;
        for (alia_scope_index i = 0; i != a.scope_count; ++i)
        {
            if (!same_box(a.resolved[i].clip, b.resolved[i].clip)
                || a.resolved[i].origin.x != b.resolved[i].origin.x
                || a.resolved[i].origin.y != b.resolved[i].origin.y)
                ++differences;
        }
        CHECK(differences == 0);

        REQUIRE(
            b.deactivated_count
            == uint32_t(show_second ? first_group_count : 0));
        REQUIRE(a.deactivated_count == b.deactivated_count);
        for (uint32_t i = 0; i != a.deactivated_count; ++i)
        {
            if (a.deactivated[i].base.value != b.deactivated[i].base.value
                || b.deactivated[i].count != 1)
                ++differences;
        }
        CHECK(differences == 0);

        // What the renderer sees is the same too.
        REQUIRE(fixed.gpu.batches.size() == moving.gpu.batches.size());
        int drawn = 0;
        for (size_t i = 0; i != fixed.gpu.batches.size(); ++i)
        {
            observed_batch const& batch_a = fixed.gpu.batches[i];
            observed_batch const& batch_b = moving.gpu.batches[i];
            REQUIRE(batch_a.commands.size() == batch_b.commands.size());
            if (!same_box(batch_a.clip, batch_b.clip))
                ++differences;
            for (size_t j = 0; j != batch_a.commands.size(); ++j)
            {
                if (!same_box(
                        batch_a.commands[j].resolved_box,
                        batch_b.commands[j].resolved_box))
                    ++differences;
                ++drawn;
            }
        }
        CHECK(differences == 0);
        CHECK(drawn == visible);

        // So is what's under the pointer.
        alia_vec2f const point = {214.f, show_second ? 124.f : 4.f};
        CHECK(alia_element_id_is_valid(moving.hit(point)));
        CHECK(alia_element_id_equal(fixed.hit(point), moving.hit(point)));
    }
}

TEST_CASE("display list: nested scroll containers restore their frames")
{
    alia_element_id outer = ALIA_ELEMENT_ID_NONE;
    alia_element_id inner = ALIA_ELEMENT_ID_NONE;
    alia_element_id inner_leaf = ALIA_ELEMENT_ID_NONE;
    alia_element_id after_leaf = ALIA_ELEMENT_ID_NONE;

    display_test_rig rig({400, 400}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        outer = alia_element_id_make(base, 0, 0);
        inner = alia_element_id_make(base, 1, 0);
        inner_leaf = alia_element_id_make(base, 2, 0);
        after_leaf = alia_element_id_make(base, 3, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        alia::test::push_scroll_scope(
            ctx,
            outer,
            {{10.f, 10.f}, {300.f, 300.f}},
            {300.f, 600.f},
            {0.f, 10.f},
            2,
            nullptr);
        alia::test::push_scroll_scope(
            ctx,
            inner,
            {{20.f, 20.f}, {100.f, 100.f}},
            {100.f, 300.f},
            {0.f, 20.f},
            2,
            nullptr);
        leaf(ctx, inner_leaf, {{0.f, 30.f}, {40.f, 20.f}});
        alia::test::pop_scroll_scope(ctx);
        leaf(ctx, after_leaf, {{150.f, 50.f}, {40.f, 20.f}});
        alia::test::pop_scroll_scope(ctx);
    });

    rig.update_and_render();
    alia_display_list const& list = rig.drawn();
    REQUIRE(list.scroll_count == 2);

    alia_display_element const* a = find_element(list, inner_leaf);
    alia_display_element const* b = find_element(list, after_leaf);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    CHECK(a->scope == list.scrolls[1].scope);
    CHECK(b->scope == list.scrolls[0].scope);
    CHECK(list.scopes[list.scrolls[1].scope].parent == list.scrolls[0].scope);

    // For the inner leaf, Y is 10 (outer viewport) - 10 (outer scroll) + 20
    // (inner viewport) - 20 (inner scroll) + 30 = 30, and X is 10 + 20 = 30.
    CHECK(alia_element_id_equal(rig.hit({35.f, 35.f}), inner_leaf));
    // after leaf: 10 - 10 + 50 = 50 (and 10 + 150 = 160 in X)
    CHECK(alia_element_id_equal(rig.hit({165.f, 55.f}), after_leaf));
}

TEST_CASE("display list: overlays escape clips and scroll containers")
{
    alia_element_id scroll_id = ALIA_ELEMENT_ID_NONE;
    alia_element_id popup_id = ALIA_ELEMENT_ID_NONE;
    alia_box surface_bounds = {};

    display_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        scroll_id = alia_element_id_make(base, 0, 0);
        popup_id = alia_element_id_make(base, 1, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        alia::test::push_scroll_scope(
            ctx,
            scroll_id,
            {{50.f, 50.f}, {100.f, 50.f}},
            {100.f, 200.f},
            {0.f, 25.f},
            2,
            nullptr);
        surface_bounds = alia_geometry_push_overlay(ctx);
        // Position the popup below the scroll container's viewport.
        alia_box const box
            = {{surface_bounds.min.x + 60.f, surface_bounds.min.y + 150.f},
               {80.f, 40.f}};
        leaf(ctx, popup_id, box);
        alia_geometry_pop_overlay(ctx);
        alia::test::pop_scroll_scope(ctx);
    });

    rig.update_and_render();
    alia_display_list const& list = rig.drawn();

    // The overlay returned the surface bounds in local (scrolled content)
    // coordinates.
    CHECK(surface_bounds.min.x == doctest::Approx(-50.f));
    CHECK(surface_bounds.min.y == doctest::Approx(-25.f));
    CHECK(surface_bounds.size.x == doctest::Approx(400.f));

    alia_display_element const* element = find_element(list, popup_id);
    REQUIRE(element != nullptr);
    alia_display_scope const& scope = list.scopes[element->scope];
    CHECK(scope.kind == ALIA_SCOPE_KIND_OVERLAY);
    alia_resolved_scope const& resolved = list.resolved[element->scope];
    CHECK(resolved.clip.size.x == doctest::Approx(400.f));
    CHECK(resolved.clip.size.y == doctest::Approx(300.f));

    CHECK(alia_element_id_equal(rig.hit({100.f, 170.f}), popup_id));

    // The overlay belongs to the root surface's scope, not to the scroll
    // container that it was opened in.
    CHECK(scope.parent == 0);
    CHECK(children_of(list, 0).back() == element->scope);
    CHECK(children_of(list, list.scrolls[0].scope).empty());
}

TEST_CASE("display list: content interrupted by a scope forms separate runs")
{
    alia_element_id before = ALIA_ELEMENT_ID_NONE;
    alia_element_id inside = ALIA_ELEMENT_ID_NONE;
    alia_element_id popup = ALIA_ELEMENT_ID_NONE;
    alia_element_id after = ALIA_ELEMENT_ID_NONE;

    display_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        before = alia_element_id_make(base, 0, 0);
        inside = alia_element_id_make(base, 1, 0);
        popup = alia_element_id_make(base, 2, 0);
        after = alia_element_id_make(base, 3, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        alia_geometry_push_clip_box(
            ctx,
            alia_draw_id_make(before.instance, 1),
            {{0.f, 0.f}, {200.f, 100.f}});
        leaf(ctx, before, {{10.f, 10.f}, {40.f, 20.f}});
        alia_geometry_push_translation(ctx, {50.f, 0.f});
        leaf(ctx, inside, {{10.f, 10.f}, {40.f, 20.f}});
        alia_geometry_pop_translation(ctx);
        // The overlay is opened inside the clip, but its content is outside
        // the clip.
        alia_geometry_push_overlay(ctx);
        leaf(ctx, popup, {{250.f, 150.f}, {40.f, 20.f}});
        alia_geometry_pop_overlay(ctx);
        leaf(ctx, after, {{150.f, 10.f}, {40.f, 20.f}});
        alia_geometry_pop_clip_box(ctx);
    });

    rig.update_and_render();
    alia_display_list const& list = rig.drawn();

    alia_scope_index const clip = find_element(list, before)->scope;
    alia_scope_index const translation = find_element(list, inside)->scope;
    alia_scope_index const overlay = find_element(list, popup)->scope;
    CHECK(find_element(list, after)->scope == clip);
    CHECK(list.scopes[clip].kind == ALIA_SCOPE_KIND_CLIP);
    CHECK(list.scopes[translation].kind == ALIA_SCOPE_KIND_TRANSLATE);
    CHECK(list.scopes[overlay].kind == ALIA_SCOPE_KIND_OVERLAY);

    // The clip's own content is split by the translation into two runs. The
    // overlay doesn't appear in the clip at all.
    std::vector<alia_display_scope_item> const items = items_of(list, clip);
    REQUIRE(items.size() == 3);
    CHECK(items[0].child == ALIA_SCOPE_INDEX_NONE);
    CHECK(items[0].element_count == 1);
    CHECK(items[0].command_count == 1);
    CHECK(alia_element_id_equal(
        list.elements[items[0].first_element].element_id, before));
    CHECK(items[1].child == translation);
    CHECK(items[2].child == ALIA_SCOPE_INDEX_NONE);
    CHECK(items[2].element_count == 1);
    CHECK(items[2].command_count == 1);
    CHECK(alia_element_id_equal(
        list.elements[items[2].first_element].element_id, after));

    CHECK(
        children_of(list, 0) == std::vector<alia_scope_index>{clip, overlay});

    // Hit testing finds content in each run and in the overlay, even though
    // the overlay is outside the clip.
    CHECK(alia_element_id_equal(rig.hit({20.f, 20.f}), before));
    CHECK(alia_element_id_equal(rig.hit({70.f, 20.f}), inside));
    CHECK(alia_element_id_equal(rig.hit({160.f, 20.f}), after));
    CHECK(alia_element_id_equal(rig.hit({260.f, 160.f}), popup));
    CHECK(!alia_element_id_is_valid(rig.hit({300.f, 20.f})));

    // The overlay's command is drawn with the surface's clip.
    observed_batch const* const popup_batch
        = rig.find_batch_containing({popup.instance, popup.part});
    REQUIRE(popup_batch != nullptr);
    CHECK(popup_batch->clip.size.x == doctest::Approx(400.f));
    REQUIRE(rig.find_command({after.instance, after.part}) != nullptr);
}

TEST_CASE("display list: GPU surfaces embedded in a native surface")
{
    alia_instance_id surface_id = ALIA_INSTANCE_ID_NONE;
    alia_element_id scroll_id = ALIA_ELEMENT_ID_NONE;
    alia_element_id inside = ALIA_ELEMENT_ID_NONE;
    alia_element_id outside = ALIA_ELEMENT_ID_NONE;
    alia_surface_caps_t inner_caps = 0xffffffffu;
    alia_box const surface_box = {{100.f, 80.f}, {200.f, 100.f}};

    display_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        surface_id = base;
        scroll_id = alia_element_id_make(base, 1, 0);
        inside = alia_element_id_make(base, 2, 0);
        outside = alia_element_id_make(base, 3, 0);
        if (alia::is_refresh_event(*ctx))
            return;

        alia::test::push_scroll_scope(
            ctx,
            scroll_id,
            {{0.f, 0.f}, {400.f, 300.f}},
            {400.f, 600.f},
            {0.f, 20.f},
            2,
            &k_native_scrollbars);
        leaf(ctx, outside, {{10.f, 30.f}, {40.f, 20.f}});
        alia_geometry_push_surface(
            ctx, surface_id, surface_box, ALIA_SURFACE_KIND_GPU);
        inner_caps = alia_geometry_get_surface_caps(ctx);
        leaf(ctx, inside, {{110.f, 90.f}, {40.f, 20.f}});
        alia_geometry_pop_surface(ctx);
        alia::test::pop_scroll_scope(ctx);
    });
    rig.use_native_root(ALIA_SURFACE_CAP_NATIVE_SCROLL);

    spy_renderer native;
    alia_renderer_ops const native_ops = native.ops();
    alia_ui_system_set_renderer(rig.ui, ALIA_SURFACE_KIND_NATIVE, &native_ops);

    rig.update_and_render();
    alia_display_list const& list = rig.drawn();

    CHECK(inner_caps == 0);
    REQUIRE(list.surface_count == 2);
    alia_display_surface const& surface = list.surfaces[1];
    CHECK(surface.kind == ALIA_SURFACE_KIND_GPU);
    CHECK(alia_instance_id_equal(surface.id, surface_id));
    CHECK(
        alia_display_list_find_surface(&list, surface_id)
        == alia_surface_index(1));
    // In the scroll content frame, the surface is at its layout position.
    CHECK(surface.bounds.min.x == doctest::Approx(surface_box.min.x));
    CHECK(surface.bounds.min.y == doctest::Approx(surface_box.min.y));
    // On screen, it's scrolled.
    CHECK(surface.root_bounds.min.x == doctest::Approx(100.f));
    CHECK(surface.root_bounds.min.y == doctest::Approx(60.f));

    // Each renderer only draws its own surfaces, and the GPU surface's
    // commands are in its own coordinates.
    REQUIRE(native.rendered_surfaces.size() == 1);
    CHECK(native.rendered_surfaces[0] == 0);
    REQUIRE(rig.gpu.rendered_surfaces.size() == 1);
    CHECK(rig.gpu.rendered_surfaces[0] == 1);
    REQUIRE(rig.find_command({outside.instance, outside.part}) == nullptr);
    observed_command const* cmd
        = rig.find_command({inside.instance, inside.part});
    REQUIRE(cmd != nullptr);
    CHECK(cmd->resolved_box.min.x == doctest::Approx(10.f));
    CHECK(cmd->resolved_box.min.y == doctest::Approx(10.f));

    // The core hit-tests the native surface and then the GPU surface.
    CHECK(alia_element_id_equal(rig.hit({125.f, 75.f}), inside));
    CHECK(alia_element_id_equal(rig.hit({15.f, 15.f}), outside));
}

TEST_CASE("display list: GPU surfaces are inlined on GPU surfaces")
{
    alia_element_id inside = ALIA_ELEMENT_ID_NONE;

    display_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        inside = alia_element_id_make(base, 1, 0);
        if (alia::is_refresh_event(*ctx))
            return;
        alia_geometry_push_surface(
            ctx, base, {{100.f, 80.f}, {200.f, 100.f}}, ALIA_SURFACE_KIND_GPU);
        leaf(ctx, inside, {{110.f, 90.f}, {40.f, 20.f}});
        alia_geometry_pop_surface(ctx);
    });

    rig.update_and_render();
    alia_display_list const& list = rig.drawn();
    CHECK(list.surface_count == 1);
    observed_command const* cmd
        = rig.find_command({inside.instance, inside.part});
    REQUIRE(cmd != nullptr);
    CHECK(cmd->resolved_box.min.x == doctest::Approx(110.f));
    CHECK(alia_element_id_equal(rig.hit({120.f, 100.f}), inside));
}

namespace {

// native hit tester that reports whatever the test tells it to
struct scripted_native_layer
{
    alia_native_hit next{};
    int calls = 0;

    static void
    hit_test(void* user, alia_vec2f /*point*/, alia_native_hit* out)
    {
        auto* self = static_cast<scripted_native_layer*>(user);
        ++self->calls;
        *out = self->next;
    }
};

} // namespace

TEST_CASE("display list: native hit test results")
{
    alia_instance_id surface_id = ALIA_INSTANCE_ID_NONE;
    alia_element_id native_element = ALIA_ELEMENT_ID_NONE;
    alia_element_id gpu_element = ALIA_ELEMENT_ID_NONE;

    display_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        surface_id = base;
        native_element = alia_element_id_make(base, 1, 0);
        gpu_element = alia_element_id_make(base, 2, 0);
        if (alia::is_refresh_event(*ctx))
            return;
        leaf(ctx, native_element, {{0.f, 0.f}, {50.f, 50.f}});
        alia_geometry_push_surface(
            ctx,
            surface_id,
            {{100.f, 100.f}, {100.f, 100.f}},
            ALIA_SURFACE_KIND_GPU);
        leaf(ctx, gpu_element, {{120.f, 120.f}, {20.f, 20.f}});
        alia_geometry_pop_surface(ctx);
    });

    scripted_native_layer native_layer;
    alia_native_ops ops = alia_native_ops_default();
    ops.root_surface_kind = ALIA_SURFACE_KIND_NATIVE;
    ops.native_surface_caps = ALIA_SURFACE_CAP_NATIVE_HIT_TEST;
    ops.hit_test = scripted_native_layer::hit_test;
    ops.user = &native_layer;
    alia_ui_system_set_native_ops(rig.ui, &ops);
    rig.update_and_render();

    // The native layer's answer wins, even where the core would disagree.
    native_layer.next.kind = ALIA_NATIVE_HIT_ELEMENT;
    native_layer.next.element = native_element;
    CHECK(alia_element_id_equal(rig.hit({300.f, 10.f}), native_element));
    CHECK(native_layer.calls > 0);

    // For a GPU surface, the core resolves the point within the surface.
    native_layer.next = {};
    native_layer.next.kind = ALIA_NATIVE_HIT_SURFACE;
    native_layer.next.surface = surface_id;
    native_layer.next.surface_point = {25.f, 25.f};
    CHECK(alia_element_id_equal(rig.hit({0.f, 0.f}), gpu_element));
    native_layer.next.surface_point = {5.f, 5.f};
    CHECK(!alia_element_id_is_valid(rig.hit({0.f, 0.f})));

    native_layer.next = {};
    CHECK(!alia_element_id_is_valid(rig.hit({125.f, 125.f})));
}

TEST_CASE("display list: hover is confirmed before an update finishes")
{
    // The element only exists once it has been laid out, so the first
    // speculative display list is built with nothing under the pointer.
    // Confirming the guess finds the element, so the update builds again, and
    // the final display list is drawn with the element under the pointer.
    alia_element_id target = ALIA_ELEMENT_ID_NONE;
    alia_element_id under_pointer_while_drawing = ALIA_ELEMENT_ID_NONE;
    display_test_rig rig({200, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        target = alia_element_id_make(base, 0, 0);
        if (alia::is_refresh_event(*ctx))
            return;
        leaf(ctx, target, {{50.f, 50.f}, {100.f, 100.f}});
        if (alia_is_draw_pass(ctx))
            under_pointer_while_drawing
                = alia_ctx_input(ctx)->element_under_pointer;
    });

    alia_ui_enqueue_mouse_motion(rig.ui, {100.f, 100.f});
    uint64_t const revision_before
        = alia_ui_latest_display_list(rig.ui, ALIA_OUTPUT_DRAW)
            ? rig.drawn().revision
            : 0;
    alia_ui_system_update(rig.ui);
    CHECK(alia_element_id_equal(rig.ui->input.element_under_pointer, target));
    CHECK(alia_element_id_equal(under_pointer_while_drawing, target));

    // With nothing changing, the next update builds just once.
    uint64_t const revision_after_first = rig.drawn().revision;
    CHECK(revision_after_first > revision_before);
    alia_ui_mark_dirty(rig.ui);
    alia_ui_system_update(rig.ui);
    // No elements-only display list is built here (there are no events), so
    // the drawn revision advances by exactly one.
    CHECK(rig.drawn().revision == revision_after_first + 1);
}

namespace {

// heap allocator that poisons memory before freeing it, so that reading
// released memory produces garbage
void*
poisoning_alloc(void* /*user*/, size_t size, size_t alignment)
{
    if (alignment < sizeof(void*))
        alignment = sizeof(void*);
    size = (size + alignment - 1) / alignment * alignment;
#if defined(_MSC_VER)
    return _aligned_malloc(size, alignment);
#else
    return std::aligned_alloc(alignment, size);
#endif
}

void
poisoning_free(void* /*user*/, void* ptr, size_t size, size_t /*alignment*/)
{
    if (!ptr)
        return;
    std::memset(ptr, 0xcd, size);
#if defined(_MSC_VER)
    _aligned_free(ptr);
#else
    std::free(ptr);
#endif
}

} // namespace

TEST_CASE("display list: shader commands hold their parameters")
{
    struct shader_params
    {
        double scale;
        uint8_t mode;
    };
    shader_params params[2] = {{1.5, 3}, {2.5, 4}};
    alia_draw_material_id material = 0;

    display_test_rig rig({200, 100}, [&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        for (shader_params const& p : params)
        {
            alia_do_shader(
                ctx,
                alia_z(ctx, ALIA_Z_PLANE_CONTENT),
                material,
                &p,
                sizeof(p),
                0,
                {20.f, 10.f});
        }
        // This one has no parameters.
        alia_do_shader(
            ctx,
            alia_z(ctx, ALIA_Z_PLANE_CONTENT),
            material,
            nullptr,
            0,
            0,
            {20.f, 10.f});
        alia_layout_column_end(ctx);
    });
    material = alia_material_alloc_ids(rig.ui, 1);
    rig.update_and_render();

    // Move the payloads to another block of memory and read the commands from
    // there. This simulates what happens to them when their pool has to move
    // to a bigger block. It only works if each command's parameters are found
    // relative to the command. (If the command held a pointer to them, it
    // would still point into the original block, which is overwritten here.)
    alia_display_list const& list = rig.drawn();
    REQUIRE(list.header_count == 3);
    alia_draw_command_header const& last = list.headers[2];
    size_t const size = last.payload_offset + last.payload_size;
    std::vector<uint64_t> moved((size + 7) / 8);
    std::memcpy(moved.data(), list.payloads, size);
    std::memset(const_cast<uint8_t*>(list.payloads), 0xcd, size);

    auto const get_command = [&](uint32_t i) {
        return reinterpret_cast<alia_shader_draw_command const*>(
            reinterpret_cast<uint8_t const*>(moved.data())
            + list.headers[i].payload_offset);
    };
    for (uint32_t i = 0; i != 2; ++i)
    {
        CAPTURE(i);
        alia_shader_draw_command const* const command = get_command(i);
        CHECK(command->region.size.x == 20.f);
        REQUIRE(command->params_size == sizeof(shader_params));
        CHECK(
            list.headers[i].payload_size
            >= sizeof(*command) + sizeof(shader_params));
        auto const* const p = static_cast<shader_params const*>(
            alia_shader_draw_params(command));
        CHECK(p->scale == params[i].scale);
        CHECK(p->mode == params[i].mode);
    }
    CHECK(get_command(2)->params_size == 0);
}

TEST_CASE("display list: survives idle memory release")
{
    alia_element_id target = ALIA_ELEMENT_ID_NONE;
    alia_memory_ops memory_ops = {};
    memory_ops.vm = nullptr;
    memory_ops.heap = {
        .user = nullptr,
        .alloc = poisoning_alloc,
        .free = poisoning_free,
    };

    display_test_rig rig(
        {200, 200},
        [&](alia_ui_context* ctx) {
            alia_instance_id const base = alia_substrate_use_id(
                alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
            target = alia_element_id_make(base, 0, 0);
            if (alia::is_refresh_event(*ctx))
                return;
            leaf(ctx, target, {{50.f, 50.f}, {40.f, 40.f}});
        },
        memory_ops);

    rig.update_and_render();
    REQUIRE(rig.find_command({target.instance, target.part}) != nullptr);
    alia_box const box_before
        = rig.find_command({target.instance, target.part})->resolved_box;

    // Hosts release idle memory between frames, and then they may draw again
    // (e.g., for an expose event) or hit-test without another update.
    alia_memory_release_idle(alia_ui_memory(rig.ui));

    rig.gpu.clear();
    alia_ui_render(rig.ui);
    observed_command const* cmd
        = rig.find_command({target.instance, target.part});
    REQUIRE(cmd != nullptr);
    CHECK(cmd->resolved_box.min.x == box_before.min.x);
    CHECK(cmd->resolved_box.min.y == box_before.min.y);
    CHECK(alia_element_id_equal(rig.hit({60.f, 60.f}), target));
}

TEST_CASE("display list: native layers are synced per their sync flags")
{
    alia_element_id element = ALIA_ELEMENT_ID_NONE;
    display_test_rig rig({200, 200}, [&](alia_ui_context* ctx) {
        alia_instance_id const base
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        element = alia_element_id_make(base, 0, 0);
        if (alia::is_refresh_event(*ctx))
            return;
        leaf(ctx, element, {{50.f, 50.f}, {100.f, 100.f}});
    });

    // flags of each display list that the native layer was synced with
    std::vector<uint32_t> synced;
    auto const sync = [](void* user, alia_display_list const* list) {
        static_cast<std::vector<uint32_t>*>(user)->push_back(list->flags);
    };

    alia_native_ops ops = alia_native_ops_default();
    ops.sync = sync;
    ops.user = &synced;

    SUBCASE("a native layer that only needs elements syncs with every list")
    {
        ops.sync_flags = 0;
        alia_ui_system_set_native_ops(rig.ui, &ops);
        rig.update_and_render();
        synced.clear();

        alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
        REQUIRE(synced.size() == 1);
        CHECK((synced[0] & ALIA_OUTPUT_DRAW) == 0);

        alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_DRAW);
        REQUIRE(synced.size() == 2);
        CHECK((synced[1] & ALIA_OUTPUT_DRAW) != 0);
    }

    SUBCASE("a native layer that needs draw commands only gets drawn lists")
    {
        ops.sync_flags = ALIA_OUTPUT_DRAW;
        alia_ui_system_set_native_ops(rig.ui, &ops);
        rig.update_and_render();
        synced.clear();

        alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_ELEMENTS);
        CHECK(synced.empty());

        alia_ui_build_display_list(rig.ui, ALIA_OUTPUT_DRAW);
        REQUIRE(synced.size() == 1);
        CHECK((synced[0] & ALIA_OUTPUT_DRAW) != 0);
    }
}
