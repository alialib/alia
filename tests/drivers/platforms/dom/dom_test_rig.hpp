#pragma once

// A fake DOM and a test rig that drives the DOM driver with it. Not part of
// the public alia API.

#include <alia/platforms/dom/driver.h>

#include <alia/abi/base/object.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/renderer.h>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace alia::test {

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
    alia_scrollbar_colors scrollbar_colors = {};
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
                nodes.at(op.node).scrollbar_colors
                    = op.scroll_config.scrollbar_colors;
                break;
            case ALIA_DOM_OP_SET_SCROLL_OFFSET:
                // Browsers ignore the offset of a detached container.
                for (alia_dom_node_id id = op.node;
                     id != ALIA_DOM_ROOT_NODE_ID;
                     id = nodes.at(id).parent)
                {
                    REQUIRE(nodes.at(id).parent != UINT32_MAX);
                }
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

    // Get the nodes at a point (in surface coordinates) from front to back,
    // stacked the way a browser would stack them: Z indices are only compared
    // within a stacking context, and ties go to the node that comes later in
    // the tree. Scroll containers are stacking contexts (and their contents
    // are in front of them). Clip containers aren't, so their contents are
    // stacked among the nodes outside them, and they aren't reported.
    std::vector<fake_dom_hit>
    nodes_at(float surface_x, float surface_y) const
    {
        std::vector<fake_dom_hit> result;
        stack_context(
            ALIA_DOM_ROOT_NODE_ID, {surface_x, surface_y}, result);
        return result;
    }

    // Simulate browser hit-testing on `HIT_REGION` and `SURFACE` nodes in the
    // fake DOM.
    fake_dom_hit
    hit_test(float surface_x, float surface_y) const
    {
        for (fake_dom_hit const& hit : nodes_at(surface_x, surface_y))
        {
            if (hit.kind == ALIA_DOM_NODE_SURFACE
                || (hit.kind == ALIA_DOM_NODE_HIT_REGION
                    && (nodes.at(hit.node).hit_flags & ALIA_REGION_MOUSE)
                           != 0))
            {
                return hit;
            }
        }
        return {};
    }

 private:
    // Add the nodes in the stacking context of `context_id` that contain
    // `point` (which is in that node's content coordinates) to `result`, from
    // front to back.
    void
    stack_context(
        alia_dom_node_id context_id,
        alia_vec2f point,
        std::vector<fake_dom_hit>& result) const
    {
        std::vector<fake_dom_hit> members;
        collect_members(context_id, point, members);
        std::stable_sort(
            members.begin(),
            members.end(),
            [&](fake_dom_hit const& a, fake_dom_hit const& b) {
                return nodes.at(a.node).z_index < nodes.at(b.node).z_index;
            });
        for (auto i = members.rbegin(); i != members.rend(); ++i)
        {
            fake_dom_node const& node = nodes.at(i->node);
            if (node.kind == ALIA_DOM_NODE_SCROLL_VIEW)
            {
                for (alia_dom_node_id const content : node.children)
                {
                    stack_context(
                        content,
                        {i->local.x + node.scroll_offset.x,
                         i->local.y + node.scroll_offset.y},
                        result);
                }
            }
            result.push_back(*i);
        }
    }

    // Collect the nodes that contain `point` and belong to the same stacking
    // context as the children of `container_id`, in tree order.
    void
    collect_members(
        alia_dom_node_id container_id,
        alia_vec2f point,
        std::vector<fake_dom_hit>& members) const
    {
        for (alia_dom_node_id const id : nodes.at(container_id).children)
        {
            fake_dom_node const& node = nodes.at(id);
            if ((node.has_clip && !alia_box_contains(node.clip, point))
                || !alia_box_contains(node.bounds, point))
            {
                continue;
            }
            alia_vec2f const local
                = {point.x - node.bounds.min.x, point.y - node.bounds.min.y};
            if (node.kind == ALIA_DOM_NODE_CLIP)
                collect_members(id, local, members);
            else
                members.push_back({id, node.kind, local});
        }
    }
};

// The rig plays the part of the web DOM host: it applies the driver's ops to
// the fake DOM and uses the fake DOM to hit-test.
struct dom_test_rig : ui_system_rig
{
    void* driver_storage = nullptr;
    alia_dom_driver* driver = nullptr;
    fake_dom_document doc;
    alia_cursor_t last_cursor = ALIA_CURSOR_DEFAULT;
    // ops applied before the current frame
    size_t ops_before_frame = 0;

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
    hit_test_thunk(void* user, alia_vec2f point, alia_native_hit* out)
    {
        auto* self = static_cast<dom_test_rig*>(user);
        self->doc.apply(self->driver);
        *out = {};
        fake_dom_hit const hit = self->doc.hit_test(point.x, point.y);
        if (hit.kind == ALIA_DOM_NODE_HIT_REGION)
        {
            out->kind = ALIA_NATIVE_HIT_ELEMENT;
            out->element
                = alia_dom_driver_element_for_node(self->driver, hit.node);
        }
        else if (hit.kind == ALIA_DOM_NODE_SURFACE)
        {
            out->kind = ALIA_NATIVE_HIT_SURFACE;
            out->surface
                = alia_dom_driver_surface_for_node(self->driver, hit.node);
            out->surface_point = hit.local;
        }
    }

    static alia_vec2f
    get_scroll_offset_thunk(void* user, alia_element_id id)
    {
        auto* self = static_cast<dom_test_rig*>(user);
        alia_native_ops const ops = alia_dom_driver_native_ops(self->driver);
        return ops.get_scroll_offset(ops.user, id);
    }

    static void
    set_scroll_offset_thunk(void* user, alia_element_id id, alia_vec2f offset)
    {
        auto* self = static_cast<dom_test_rig*>(user);
        alia_native_ops const ops = alia_dom_driver_native_ops(self->driver);
        ops.set_scroll_offset(ops.user, id, offset);
        alia_ui_mark_dirty(self->ui);
    }

    dom_test_rig(
        alia_vec2i size, std::function<void(alia_ui_context*)> controller_fn)
        : ui_system_rig(size, std::move(controller_fn))
    {
        driver_storage = alia_object_alloc(alia_dom_driver_object_spec());
        REQUIRE(driver_storage != nullptr);
        driver = alia_dom_driver_init(driver_storage);
        REQUIRE(driver != nullptr);
        alia_dom_driver_attach(driver, ui);

        alia_native_ops ops = alia_dom_driver_native_ops(driver);
        ops.sync = sync_thunk;
        ops.hit_test = hit_test_thunk;
        ops.set_cursor = set_cursor_thunk;
        ops.get_scrollbar_gutter = nullptr;
        ops.get_scroll_offset = get_scroll_offset_thunk;
        ops.set_scroll_offset = set_scroll_offset_thunk;
        ops.user = this;
        alia_ui_system_set_native_ops(ui, &ops);
    }

    ~dom_test_rig()
    {
        alia_dom_driver_destroy(driver);
        alia_object_free(driver_storage);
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
};

} // namespace alia::test
