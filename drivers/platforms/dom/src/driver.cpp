#include <alia/platforms/dom/driver.h>

#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/drawing/text_runs.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/renderer.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// what a node is for, as far as its CSS `z-index` is concerned
enum class node_role
{
    // only drawn (or, for selectable text, also selected by the browser)
    paint,
    // takes pointer input for Alia (or contains nodes that do)
    interactive,
};

// Convert an Alia Z index to a CSS `z-index`.
//
// Each Z layer is split into two halves, one for the planes below ACCENT and
// one for ACCENT and up, and within each half, interactive nodes go above
// everything that's only drawn. This keeps hit regions above any selectable
// text that they cover. It also gives nodes that are both seen and interacted
// with (scroll containers and GPU surfaces) a place that's above the hit
// regions and fills that they're drawn on but still below accents and higher
// layers.
constexpr int32_t
css_z_index(alia_z_index z, node_role role)
{
    constexpr int32_t half = ALIA_Z_PLANE_ACCENT;
    static_assert(ALIA_Z_LAYER_SPACING == 2 * half);
    return (z / half) * (2 * half) + z % half
         + (role == node_role::interactive ? half : 0);
}

// marker for a container that hasn't presented anything with a Z index
constexpr uint32_t no_z = UINT32_MAX;

// Stable identity for a retained DOM child within a container.
enum class item_kind : uint8_t
{
    paint = 1,
    hit = 2,
    scroll = 3,
    scroll_content = 4,
    clip = 5,
    surface = 6,
    text = 7,
};

struct item_key
{
    item_kind kind = item_kind::paint;
    uint64_t a = 0;
    uint32_t b = 0;

    bool
    operator==(item_key const& o) const noexcept
    {
        return kind == o.kind && a == o.a && b == o.b;
    }
};

struct item_key_hash
{
    size_t
    operator()(item_key const& k) const noexcept
    {
        uint64_t h = static_cast<uint64_t>(k.kind) * 0x9e3779b97f4a7c15ull;
        h ^= k.a + 0x9e3779b9ull + (h << 6) + (h >> 2);
        h ^= static_cast<uint64_t>(k.b) * 0xbf58476d1ce4e5b9ull;
        return static_cast<size_t>(h);
    }
};

struct element_key
{
    alia_element_id id;

    bool
    operator==(element_key const& o) const noexcept
    {
        return alia_element_id_equal(id, o.id);
    }
};

struct element_key_hash
{
    size_t
    operator()(element_key const& k) const noexcept
    {
        uint64_t h = k.id.instance.value * 0x9e3779b97f4a7c15ull;
        h ^= ((static_cast<uint64_t>(k.id.route) << 32) | k.id.part)
           + 0x9e3779b9ull + (h << 6) + (h >> 2);
        return static_cast<size_t>(h);
    }
};

inline element_key
make_element_key(alia_element_id id) noexcept
{
    return element_key{.id = id};
}

inline item_key
paint_item_key(alia_draw_id id) noexcept
{
    return item_key{
        .kind = item_kind::paint, .a = id.instance.value, .b = id.part};
}

// Nodes for elements are keyed by instance and part. (The route only
// matters for event delivery.)
inline item_key
hit_item_key(alia_element_id id) noexcept
{
    return item_key{
        .kind = item_kind::hit, .a = id.instance.value, .b = id.part};
}

inline item_key
scroll_item_key(alia_element_id id) noexcept
{
    return item_key{
        .kind = item_kind::scroll, .a = id.instance.value, .b = id.part};
}

inline item_key
scroll_content_item_key(alia_element_id id) noexcept
{
    return item_key{
        .kind = item_kind::scroll_content,
        .a = id.instance.value,
        .b = id.part};
}

inline item_key
surface_item_key(alia_instance_id id) noexcept
{
    return item_key{.kind = item_kind::surface, .a = id.value, .b = 0};
}

inline item_key
text_item_key(alia_draw_id id) noexcept
{
    return item_key{
        .kind = item_kind::text, .a = id.instance.value, .b = id.part};
}

inline item_key
clip_item_key(alia_draw_id id) noexcept
{
    return item_key{
        .kind = item_kind::clip, .a = id.instance.value, .b = id.part};
}

inline bool
text_style_equal(
    alia_dom_text_style const& a, alia_dom_text_style const& b) noexcept
{
    return a.typeface == b.typeface && a.font_size == b.font_size
        && a.color.r == b.color.r && a.color.g == b.color.g
        && a.color.b == b.color.b && a.color.a == b.color.a
        && a.baseline == b.baseline && a.direction == b.direction
        && a.selectable == b.selectable;
}

inline bool
boxes_equal(alia_box const& a, alia_box const& b) noexcept
{
    return a.min.x == b.min.x && a.min.y == b.min.y && a.size.x == b.size.x
        && a.size.y == b.size.y;
}

inline bool
vec2f_equal(alia_vec2f const& a, alia_vec2f const& b) noexcept
{
    return a.x == b.x && a.y == b.y;
}

inline bool
srgba8_equal(alia_srgba8 const& a, alia_srgba8 const& b) noexcept
{
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

inline bool
paint_style_equal(
    alia_dom_paint_style const& a, alia_dom_paint_style const& b) noexcept
{
    return a.shape == b.shape && a.gradient == b.gradient
        && srgba8_equal(a.fill_color, b.fill_color)
        && srgba8_equal(a.fill_end_color, b.fill_end_color)
        && srgba8_equal(a.border_color, b.border_color)
        && srgba8_equal(a.border_end_color, b.border_end_color)
        && a.corner_radius == b.corner_radius
        && a.border_width == b.border_width
        && a.gradient_angle == b.gradient_angle
        && a.rotation_degrees == b.rotation_degrees;
}

inline bool
clip_is_strict_inside_container(
    alia_box const& local_clip, alia_box const& container_clip_limit) noexcept
{
    constexpr float eps = 0.5f;
    return local_clip.min.x > container_clip_limit.min.x + eps
        || local_clip.min.y > container_clip_limit.min.y + eps
        || (local_clip.min.x + local_clip.size.x)
               < (container_clip_limit.min.x + container_clip_limit.size.x
                  - eps)
        || (local_clip.min.y + local_clip.size.y)
               < (container_clip_limit.min.y + container_clip_limit.size.y
                  - eps);
}

// marker for a node that has no container state
constexpr uint32_t no_container = UINT32_MAX;

struct retained_dom_node
{
    alia_dom_node_id id = 0;
    alia_dom_node_kind_t kind = ALIA_DOM_NODE_PAINT;
    alia_element_id element_id = ALIA_ELEMENT_ID_NONE;
    alia_instance_id surface_id = ALIA_INSTANCE_ID_NONE;
    item_key key{};
    bool alive = false;
    // the walk that most recently claimed this node (see `walk_counter`)
    uint32_t claimed_walk = 0;

    // last committed structural parent (never mutated without emitting PLACE)
    alia_dom_node_id parent = UINT32_MAX;
    // index of this node in its parent's list of children, as of the last
    // walk that finished the parent
    uint32_t child_index = UINT32_MAX;
    // index of this node's container state, or `no_container` if it has never
    // had children
    uint32_t container = no_container;

    bool has_bounds = false;
    alia_box bounds = {};

    bool has_z_index = false;
    int32_t z_index = 0;

    bool has_paint = false;
    alia_dom_paint_style paint = {};

    bool has_hit_flags = false;
    alia_region_flags_t hit_flags = 0;

    bool has_scroll_config = false;
    uint8_t scrollable_axes = 0;
    alia_vec2f scroll_content_size = {0.f, 0.f};
    bool show_scrollbars = false;
    alia_scrollbar_colors scrollbar_colors = {};

    // for SCROLL_VIEW nodes: inner content wrapper node ID
    alia_dom_node_id scroll_content_node = 0;

    // for TEXT nodes: the content and style that were last sent
    bool has_text = false;
    std::string text;
    bool has_text_style = false;
    alia_dom_text_style text_style = {};
};

struct scroll_state_entry
{
    alia_vec2f offset = {0.f, 0.f};
    bool pending_programmatic_sync = false;
};

// ordered children of one container, plus the state of the walk in progress
//
// While the walk matches the previous children in order, it stays on the fast
// path, where `prev_*` is edited in place as children are inserted or
// removed, so it always reflects the children that are actually in the DOM.
// The first mismatch that the fast path can't handle switches the container
// to the slow path, where the new list of children is collected in
// `desired_*` and reconciled when the container is finished.
struct container_state
{
    std::vector<item_key> prev_keys;
    std::vector<alia_dom_node_id> prev_ids;

    size_t cursor = 0;
    bool matching = true;
    // whether `prev_*` was edited during this walk
    bool changed = false;

    // filled only after the first mismatch (slow path)
    std::vector<item_key> desired_keys;
    std::vector<alia_dom_node_id> desired_ids;

    // children that were dropped from `prev_*` during this walk - These are
    // destroyed when the container is finished, unless they were claimed
    // elsewhere in the meantime.
    std::vector<alia_dom_node_id> dropped;
};

// scratch space for computing which children can stay in place
struct reorder_scratch
{
    std::vector<size_t> seq;
    std::vector<size_t> slots;
    std::vector<uint8_t> keep;
    std::vector<uint8_t> stay;
    std::vector<size_t> tails;
    std::vector<size_t> tails_at;
    std::vector<size_t> pred;
};

} // namespace

struct alia_dom_driver
{
    alia_ui_system* ui = nullptr;
    float scrollbar_gutter[2] = {0.f, 0.f};

    // dense node table - Index equals `alia_dom_node_id`. Slot 0 is unused
    // (the host root). Free IDs are recycled from `free_ids`.
    std::vector<retained_dom_node> nodes;
    std::vector<alia_dom_node_id> free_ids;
    alia_dom_node_id next_node_id = 1;

    // container states - Only nodes that have had children get one. Index 0
    // belongs to the host root. Free slots are recycled from
    // `free_containers`.
    std::vector<container_state> containers;
    std::vector<uint32_t> free_containers;

    // scratch space for the slow path (reused across walks)
    reorder_scratch reorder;

    // the deactivated ID ranges of the display list being applied, sorted by
    // base ID
    std::vector<alia_instance_id_range> deactivated;

    // identity indices touched only on create/remove
    std::unordered_map<item_key, alia_dom_node_id, item_key_hash> identity;
    std::unordered_map<element_key, alia_dom_node_id, element_key_hash>
        element_to_node;

    // surface identity -> SURFACE node
    std::unordered_map<uint64_t, alia_dom_node_id> surface_to_node;

    // persistent scroll offsets (survive across frames even before DOM mount)
    std::unordered_map<element_key, scroll_state_entry, element_key_hash>
        scroll_states;
    // scroll containers whose offsets have to be set once the walk in
    // progress is done
    std::vector<alia_dom_node_id> scroll_syncs;

    // revision of the display list that was most recently applied
    uint64_t applied_revision = 0;

    // counter that identifies the current walk - Nodes that are claimed
    // during a walk are never destroyed by that walk, even if the container
    // they used to live in goes away. (They're moved to their new container
    // instead.)
    uint32_t walk_counter = 0;

    // lowest Z index that's been presented so far within the innermost scroll
    // container being walked (or `no_z`)
    uint32_t lowest_z = no_z;

    // number of live nodes (excluding the host root)
    uint32_t live_node_count = 0;

    // pending mutation buffer
    std::vector<alia_dom_op> ops;
    // text that the pending `SET_TEXT` ops refer to
    std::vector<char> op_text;

    // statistics from the most recent update
    uint32_t last_node_count = 0;
    uint32_t last_op_count = 0;
    // number of containers that were reconciled on the slow path
    uint32_t last_slow_path_count = 0;
};

namespace {

void
emit_op(alia_dom_driver& p, alia_dom_op const& op)
{
    p.ops.push_back(op);
}

retained_dom_node&
node_at(alia_dom_driver& p, alia_dom_node_id id)
{
    ALIA_ASSERT(id > 0 && id < p.nodes.size());
    return p.nodes[id];
}

// Get the container state of node `id`, creating it if the node doesn't have
// one yet. Note that this can reallocate `p.containers`.
container_state&
container_at(alia_dom_driver& p, alia_dom_node_id id)
{
    if (id == ALIA_DOM_ROOT_NODE_ID)
        return p.containers[0];
    retained_dom_node& node = node_at(p, id);
    if (node.container == no_container)
    {
        if (!p.free_containers.empty())
        {
            node.container = p.free_containers.back();
            p.free_containers.pop_back();
        }
        else
        {
            node.container = static_cast<uint32_t>(p.containers.size());
            p.containers.emplace_back();
        }
    }
    return p.containers[node.container];
}

void
reset_container_walk(container_state& c)
{
    c.cursor = 0;
    c.matching = true;
    c.changed = false;
    c.desired_keys.clear();
    c.desired_ids.clear();
    c.dropped.clear();
}

// Record the position of each child of `container_id` in its list of
// children, `c`. (Children that have moved to other containers during this
// walk are skipped, since their positions belong to their new parents.)
void
number_children(
    alia_dom_driver& p,
    alia_dom_node_id container_id,
    container_state const& c)
{
    for (size_t i = 0; i != c.prev_ids.size(); ++i)
    {
        retained_dom_node& node = node_at(p, c.prev_ids[i]);
        if (node.parent == container_id)
            node.child_index = static_cast<uint32_t>(i);
    }
}

alia_dom_node_id
alloc_node_id(alia_dom_driver& p)
{
    if (!p.free_ids.empty())
    {
        alia_dom_node_id const id = p.free_ids.back();
        p.free_ids.pop_back();
        return id;
    }
    alia_dom_node_id const id = p.next_node_id++;
    if (id >= p.nodes.size())
        p.nodes.resize(static_cast<size_t>(id) + 1);
    return id;
}

void
free_node_id(alia_dom_driver& p, alia_dom_node_id id)
{
    p.free_ids.push_back(id);
}

void
sync_bounds(
    alia_dom_driver& p, retained_dom_node& node, alia_box const& bounds)
{
    if (!node.has_bounds || !boxes_equal(node.bounds, bounds))
    {
        node.has_bounds = true;
        node.bounds = bounds;
        alia_dom_op op{};
        op.kind = ALIA_DOM_OP_SET_BOUNDS;
        op.node = node.id;
        op.bounds = bounds;
        emit_op(p, op);
    }
}

void
sync_z_index(
    alia_dom_driver& p,
    retained_dom_node& node,
    alia_z_index z,
    node_role role)
{
    p.lowest_z = (std::min) (p.lowest_z, uint32_t(z));
    int32_t const z_index = css_z_index(z, role);
    if (!node.has_z_index || node.z_index != z_index)
    {
        node.has_z_index = true;
        node.z_index = z_index;
        alia_dom_op op{};
        op.kind = ALIA_DOM_OP_SET_Z_INDEX;
        op.node = node.id;
        op.z_index = z_index;
        emit_op(p, op);
    }
}

void
sync_text(
    alia_dom_driver& p,
    retained_dom_node& node,
    char const* text,
    size_t length)
{
    if (node.has_text && node.text.size() == length
        && std::memcmp(node.text.data(), text, length) == 0)
    {
        return;
    }
    node.has_text = true;
    node.text.assign(text, length);
    alia_dom_op op{};
    op.kind = ALIA_DOM_OP_SET_TEXT;
    op.node = node.id;
    op.text.offset = static_cast<uint32_t>(p.op_text.size());
    op.text.length = static_cast<uint32_t>(length);
    p.op_text.insert(p.op_text.end(), text, text + length);
    emit_op(p, op);
}

void
sync_text_style(
    alia_dom_driver& p,
    retained_dom_node& node,
    alia_dom_text_style const& style)
{
    if (!node.has_text_style || !text_style_equal(node.text_style, style))
    {
        node.has_text_style = true;
        node.text_style = style;
        alia_dom_op op{};
        op.kind = ALIA_DOM_OP_SET_TEXT_STYLE;
        op.node = node.id;
        op.text_style = style;
        emit_op(p, op);
    }
}

void
sync_paint_style(
    alia_dom_driver& p,
    retained_dom_node& node,
    alia_dom_paint_style const& paint)
{
    if (!node.has_paint || !paint_style_equal(node.paint, paint))
    {
        node.has_paint = true;
        node.paint = paint;
        alia_dom_op op{};
        op.kind = ALIA_DOM_OP_SET_PAINT_STYLE;
        op.node = node.id;
        op.paint = paint;
        emit_op(p, op);
    }
}

void
sync_hit_region(
    alia_dom_driver& p, retained_dom_node& node, alia_region_flags_t flags)
{
    if (!node.has_hit_flags || node.hit_flags != flags)
    {
        node.has_hit_flags = true;
        node.hit_flags = flags;
        alia_dom_op op{};
        op.kind = ALIA_DOM_OP_SET_HIT_REGION;
        op.node = node.id;
        op.hit_region.flags = flags;
        emit_op(p, op);
    }
}

void
sync_scroll_config(
    alia_dom_driver& p,
    retained_dom_node& node,
    alia_display_scroll const& scroll)
{
    uint8_t const scrollable_axes
        = static_cast<uint8_t>(scroll.scrollable_axes);
    bool const show_scrollbars = scroll.native_scrollbars != 0;
    if (!node.has_scroll_config || node.scrollable_axes != scrollable_axes
        || !vec2f_equal(node.scroll_content_size, scroll.content_size)
        || node.show_scrollbars != show_scrollbars
        || !srgba8_equal(
            node.scrollbar_colors.thumb, scroll.scrollbar_colors.thumb)
        || !srgba8_equal(
            node.scrollbar_colors.track, scroll.scrollbar_colors.track))
    {
        node.has_scroll_config = true;
        node.scrollable_axes = scrollable_axes;
        node.scroll_content_size = scroll.content_size;
        node.show_scrollbars = show_scrollbars;
        node.scrollbar_colors = scroll.scrollbar_colors;
        alia_dom_op op{};
        op.kind = ALIA_DOM_OP_SET_SCROLL_CONFIG;
        op.node = node.id;
        op.scroll_config.scrollable_axes = scrollable_axes;
        op.scroll_config.show_scrollbars = show_scrollbars;
        op.scroll_config.content_size = scroll.content_size;
        op.scroll_config.scrollbar_colors = scroll.scrollbar_colors;
        emit_op(p, op);
    }
}

alia_dom_paint_style
extract_paint_style(alia_draw_primitive_command const& prim)
{
    alia_dom_paint_style style{};
    uint16_t const geom = prim.primitive_type & ALIA_PRIMITIVE_TYPE_MASK;
    style.shape = static_cast<uint8_t>(geom);
    style.fill_color = prim.color;

    alia_shape_style shape_style = alia_shape_style_solid();
    switch (geom)
    {
        case ALIA_PRIMITIVE_BOX:
            style.corner_radius = prim.payload.box.corner_radius;
            shape_style = prim.payload.box.style;
            break;
        case ALIA_PRIMITIVE_EQUILATERAL_TRIANGLE:
            style.rotation_degrees = prim.payload.triangle.rotation_degrees;
            shape_style = prim.payload.triangle.style;
            break;
        case ALIA_PRIMITIVE_SQUIRCLE:
            style.corner_radius = prim.payload.squircle.radius;
            shape_style = prim.payload.squircle.style;
            break;
        default:
            break;
    }

    style.gradient = shape_style.gradient ? 1u : 0u;
    style.fill_end_color = shape_style.fill_end_color;
    style.border_color = shape_style.border_color;
    style.border_end_color = shape_style.border_end_color;
    style.border_width = shape_style.border_width;
    style.gradient_angle = shape_style.gradient_angle;
    return style;
}

retained_dom_node&
create_node(
    alia_dom_driver& p,
    alia_dom_node_kind_t kind,
    alia_element_id element_id,
    alia_instance_id surface_id,
    item_key const& key)
{
    alia_dom_node_id const id = alloc_node_id(p);
    retained_dom_node& entry = p.nodes[id];
    entry = retained_dom_node{};
    entry.id = id;
    entry.kind = kind;
    entry.element_id = element_id;
    entry.surface_id = surface_id;
    entry.key = key;
    entry.alive = true;
    entry.parent = UINT32_MAX;
    ++p.live_node_count;

    p.identity[key] = id;
    if (kind == ALIA_DOM_NODE_HIT_REGION || kind == ALIA_DOM_NODE_SCROLL_VIEW)
        p.element_to_node[make_element_key(element_id)] = id;
    if (kind == ALIA_DOM_NODE_SURFACE)
        p.surface_to_node[surface_id.value] = id;
    if (kind == ALIA_DOM_NODE_SCROLL_VIEW)
    {
        // A new container starts at the origin, so if the element had one
        // before (e.g., it was hidden and is showing again), its offset has to
        // be restored.
        auto it = p.scroll_states.find(make_element_key(element_id));
        if (it != p.scroll_states.end()
            && (it->second.offset.x != 0.f || it->second.offset.y != 0.f))
        {
            it->second.pending_programmatic_sync = true;
        }
    }

    alia_dom_op op{};
    op.kind = ALIA_DOM_OP_CREATE_NODE;
    op.node = id;
    op.create.node_kind = kind;
    op.create.element_id = element_id;
    op.create.surface_id = surface_id;
    emit_op(p, op);
    return entry;
}

void
destroy_node_recursive(alia_dom_driver& p, alia_dom_node_id id);

// Destroy the children of `node` and release its container state (if it has
// one).
void
release_container(alia_dom_driver& p, retained_dom_node& node)
{
    uint32_t const index = node.container;
    if (index == no_container)
        return;
    node.container = no_container;
    // Destroying children doesn't create container states, so `c` stays
    // valid.
    container_state& c = p.containers[index];
    for (alia_dom_node_id const child : c.prev_ids)
        destroy_node_recursive(p, child);
    for (alia_dom_node_id const child : c.dropped)
        destroy_node_recursive(p, child);
    c.prev_keys.clear();
    c.prev_ids.clear();
    reset_container_walk(c);
    p.free_containers.push_back(index);
}

void
destroy_node_recursive(alia_dom_driver& p, alia_dom_node_id id)
{
    if (id == ALIA_DOM_ROOT_NODE_ID || id >= p.nodes.size())
        return;
    retained_dom_node& node = p.nodes[id];
    if (!node.alive)
        return;
    // A node that's been claimed by this walk has been moved to another
    // container, so it must survive.
    if (node.claimed_walk == p.walk_counter)
        return;

    release_container(p, node);

    p.identity.erase(node.key);
    if (node.kind == ALIA_DOM_NODE_HIT_REGION
        || node.kind == ALIA_DOM_NODE_SCROLL_VIEW)
    {
        p.element_to_node.erase(make_element_key(node.element_id));
    }
    if (node.kind == ALIA_DOM_NODE_SURFACE)
        p.surface_to_node.erase(node.surface_id.value);

    alia_dom_op op{};
    op.kind = ALIA_DOM_OP_REMOVE_NODE;
    op.node = id;
    emit_op(p, op);

    node = retained_dom_node{};
    --p.live_node_count;
    free_node_id(p, id);
}

// Look up the live node whose key is `key`. Return 0 if there isn't one.
alia_dom_node_id
find_node(alia_dom_driver& p, item_key const& key)
{
    auto it = p.identity.find(key);
    if (it == p.identity.end() || !node_at(p, it->second).alive)
        return 0;
    return it->second;
}

void
place_node(
    alia_dom_driver& p,
    alia_dom_node_id id,
    alia_dom_node_id parent,
    alia_dom_node_id before)
{
    retained_dom_node& node = node_at(p, id);
    node.parent = parent;
    alia_dom_op op{};
    op.kind = ALIA_DOM_OP_PLACE_NODE;
    op.node = id;
    op.place.parent = parent;
    op.place.before = before;
    emit_op(p, op);
}

// Enter the slow path for `c`, seeding the desired list with the children
// that have been matched so far.
void
enter_slow_path(alia_dom_driver& p, container_state& c)
{
    if (!c.matching)
        return;
    c.matching = false;
    ++p.last_slow_path_count;
    c.desired_keys.assign(c.prev_keys.begin(), c.prev_keys.begin() + c.cursor);
    c.desired_ids.assign(c.prev_ids.begin(), c.prev_ids.begin() + c.cursor);
}

// Collect the deactivated ID ranges of `list` into `p.deactivated`, sorted so
// that they can be searched.
void
collect_deactivations(alia_dom_driver& p, alia_display_list const& list)
{
    p.deactivated.assign(
        list.deactivated, list.deactivated + list.deactivated_count);
    std::sort(
        p.deactivated.begin(),
        p.deactivated.end(),
        [](alia_instance_id_range const& a, alia_instance_id_range const& b) {
            return a.base.value < b.base.value;
        });
}

// Determine if the content keyed by `key` belongs to a substrate block that
// was deactivated since the last walk.
//
// Note that ranges never overlap unless they're identical (since instance IDs
// are never reused), so only the last range that starts at or before the ID
// needs to be checked.
bool
was_deactivated(alia_dom_driver const& p, item_key const& key)
{
    auto it = std::upper_bound(
        p.deactivated.begin(),
        p.deactivated.end(),
        key.a,
        [](uint64_t value, alia_instance_id_range const& r) {
            return value < r.base.value;
        });
    if (it == p.deactivated.begin())
        return false;
    --it;
    return alia_instance_id_range_contains(*it, alia_instance_id{key.a});
}

// Drop the child at the cursor of `c` from the list of children. It's
// destroyed when the container is finished, unless it's claimed in the
// meantime.
void
drop_child_at_cursor(container_state& c)
{
    c.dropped.push_back(c.prev_ids[c.cursor]);
    c.prev_keys.erase(c.prev_keys.begin() + c.cursor);
    c.prev_ids.erase(c.prev_ids.begin() + c.cursor);
    c.changed = true;
}

// Try to keep `c` on the fast path for `key`, which doesn't match the child
// at the cursor. Return the node for `key` if that worked, or 0 if `c` has to
// switch to the slow path.
alia_dom_node_id
try_fast_path_edit(
    alia_dom_driver& p,
    alia_dom_node_id container_id,
    item_key const& key,
    alia_dom_node_kind_t kind,
    alia_element_id element_id,
    alia_instance_id surface_id)
{
    container_state& c = container_at(p, container_id);

    // Children whose blocks were deactivated are gone, so drop them. (Nothing
    // should present them, but if something does, they survive, since dropped
    // children are only destroyed if they're never claimed.)
    if (!p.deactivated.empty())
    {
        while (c.cursor < c.prev_keys.size() && c.prev_keys[c.cursor] != key
               && was_deactivated(p, c.prev_keys[c.cursor]))
        {
            drop_child_at_cursor(c);
        }
        if (c.cursor < c.prev_keys.size() && c.prev_keys[c.cursor] == key)
        {
            alia_dom_node_id const id = c.prev_ids[c.cursor];
            ++c.cursor;
            return id;
        }
    }

    // If `key` is next after the cursor, the child at the cursor was removed
    // (or moved elsewhere).
    if (c.cursor + 1 < c.prev_keys.size() && c.prev_keys[c.cursor + 1] == key)
    {
        drop_child_at_cursor(c);
        alia_dom_node_id const id = c.prev_ids[c.cursor];
        ++c.cursor;
        return id;
    }

    // If `key` doesn't exist anywhere yet, it's a new child, so it can be
    // inserted at the cursor.
    if (find_node(p, key) != 0)
        return 0;
    // Children that were moved to other containers earlier in this walk are no
    // longer in this container, so they can't anchor the insertion.
    while (c.cursor < c.prev_ids.size()
           && node_at(p, c.prev_ids[c.cursor]).parent != container_id)
    {
        c.prev_keys.erase(c.prev_keys.begin() + c.cursor);
        c.prev_ids.erase(c.prev_ids.begin() + c.cursor);
    }
    alia_dom_node_id const before
        = c.cursor < c.prev_ids.size() ? c.prev_ids[c.cursor] : 0;
    // Creating the node doesn't create container states, so `c` stays valid.
    alia_dom_node_id const id
        = create_node(p, kind, element_id, surface_id, key).id;
    place_node(p, id, container_id, before);
    c.prev_keys.insert(c.prev_keys.begin() + c.cursor, key);
    c.prev_ids.insert(c.prev_ids.begin() + c.cursor, id);
    c.changed = true;
    ++c.cursor;
    return id;
}

alia_dom_node_id
present_keyed_child(
    alia_dom_driver& p,
    alia_dom_node_id container_id,
    item_key const& key,
    alia_dom_node_kind_t kind,
    alia_element_id element_id,
    alia_instance_id surface_id = ALIA_INSTANCE_ID_NONE)
{
    alia_dom_node_id id = 0;
    {
        container_state& c = container_at(p, container_id);
        if (c.matching)
        {
            if (c.cursor < c.prev_keys.size() && c.prev_keys[c.cursor] == key)
            {
                id = c.prev_ids[c.cursor];
                ++c.cursor;
            }
            else
            {
                id = try_fast_path_edit(
                    p, container_id, key, kind, element_id, surface_id);
                if (id == 0)
                    enter_slow_path(p, container_at(p, container_id));
            }
        }
    }

    if (id == 0)
    {
        id = find_node(p, key);
        if (id == 0)
            id = create_node(p, kind, element_id, surface_id, key).id;
        container_state& c = container_at(p, container_id);
        c.desired_keys.push_back(key);
        c.desired_ids.push_back(id);
    }

    node_at(p, id).claimed_walk = p.walk_counter;
    return id;
}

// Mark one longest increasing subsequence of `s.seq` in `s.keep`.
// (`s.keep[i]` is set when `s.seq[i]` is part of it.)
void
mark_longest_increasing_subsequence(reorder_scratch& s)
{
    size_t const n = s.seq.size();
    s.keep.assign(n, 0);
    if (n == 0)
        return;

    s.tails.clear();
    s.tails_at.clear();
    s.pred.assign(n, SIZE_MAX);
    for (size_t i = 0; i < n; ++i)
    {
        auto it = std::lower_bound(s.tails.begin(), s.tails.end(), s.seq[i]);
        size_t const pos = static_cast<size_t>(it - s.tails.begin());
        if (it == s.tails.end())
        {
            s.tails.push_back(s.seq[i]);
            s.tails_at.push_back(i);
        }
        else
        {
            *it = s.seq[i];
            s.tails_at[pos] = i;
        }
        if (pos > 0)
            s.pred[i] = s.tails_at[pos - 1];
    }

    for (size_t i = s.tails_at.back();; i = s.pred[i])
    {
        s.keep[i] = 1;
        if (s.pred[i] == SIZE_MAX)
            break;
    }
}

void
finish_container(alia_dom_driver& p, alia_dom_node_id container_id)
{
    // Destroying nodes doesn't create container states, so `c` stays valid
    // throughout.
    container_state& c = container_at(p, container_id);

    for (alia_dom_node_id const id : c.dropped)
        destroy_node_recursive(p, id);

    if (c.matching)
    {
        // Any children past the cursor weren't presented this time.
        if (c.cursor != c.prev_ids.size())
        {
            for (size_t i = c.cursor; i != c.prev_ids.size(); ++i)
                destroy_node_recursive(p, c.prev_ids[i]);
            c.prev_keys.resize(c.cursor);
            c.prev_ids.resize(c.cursor);
        }
        if (c.changed)
            number_children(p, container_id, c);
        reset_container_walk(c);
        return;
    }

    if (c.changed)
        number_children(p, container_id, c);

    // Destroy the previous children that weren't presented this time. (A child
    // that was claimed during this walk, here or elsewhere, survives.)
    for (alia_dom_node_id const id : c.prev_ids)
        destroy_node_recursive(p, id);

    // Find the desired children that are already in this container, along
    // with their previous positions. The longest run of them that's already
    // in order can stay where it is.
    reorder_scratch& s = p.reorder;
    size_t const n = c.desired_ids.size();
    s.seq.clear();
    s.slots.clear();
    for (size_t i = 0; i < n; ++i)
    {
        alia_dom_node_id const id = c.desired_ids[i];
        retained_dom_node const& node = node_at(p, id);
        if (node.parent == container_id && node.child_index < c.prev_ids.size()
            && c.prev_ids[node.child_index] == id)
        {
            s.seq.push_back(node.child_index);
            s.slots.push_back(i);
        }
    }
    mark_longest_increasing_subsequence(s);
    s.stay.assign(n, 0);
    for (size_t k = 0; k < s.slots.size(); ++k)
    {
        if (s.keep[k])
            s.stay[s.slots[k]] = 1;
    }

    // Place from the right so that `before` anchors are already final.
    alia_dom_node_id before = 0;
    for (size_t i = n; i-- > 0;)
    {
        alia_dom_node_id const id = c.desired_ids[i];
        if (!s.stay[i])
            place_node(p, id, container_id, before);
        before = id;
    }

    // The desired list becomes the current one. (Swapping keeps both buffers
    // around for reuse.)
    std::swap(c.prev_keys, c.desired_keys);
    std::swap(c.prev_ids, c.desired_ids);
    number_children(p, container_id, c);
    reset_container_walk(c);
}

void
present_text_run_command(
    alia_dom_driver& p,
    alia_display_list const& list,
    alia_draw_command_header const& header,
    alia_dom_node_id container_id,
    alia_vec2f container_origin)
{
    auto const& run = *reinterpret_cast<alia_draw_text_run_command const*>(
        list.payloads + header.payload_offset);
    if (sizeof(run) + run.length > header.payload_size)
        return;

    alia_display_scope const& scope = list.scopes[header.scope];
    alia_box const frame_box = alia_box_translate(run.box, scope.origin);
    alia_box const local_box
        = {.min = alia_vec2f_sub(frame_box.min, container_origin),
           .size = frame_box.size};

    // Every DOM node is keyed by a real identity, so text runs need draw IDs.
    alia_draw_id const did = alia_draw_header_id(&header);
    ALIA_ASSERT(alia_draw_id_is_valid(did));

    alia_dom_node_id const id = present_keyed_child(
        p,
        container_id,
        text_item_key(did),
        ALIA_DOM_NODE_TEXT,
        ALIA_ELEMENT_ID_NONE);
    retained_dom_node& node = node_at(p, id);
    sync_bounds(p, node, local_box);
    sync_z_index(p, node, header.z, node_role::paint);
    sync_text(p, node, alia_text_run_bytes(&run), run.length);
    sync_text_style(
        p,
        node,
        alia_dom_text_style{
            .typeface = run.typeface,
            .font_size = run.font_size,
            .color = run.color,
            .baseline = run.baseline_origin.y - run.box.min.y,
            .direction = run.direction,
            .selectable = run.selectable});
}

void
present_draw_command(
    alia_dom_driver& p,
    alia_display_list const& list,
    alia_command_index cmd_index,
    alia_dom_node_id container_id,
    alia_vec2f container_origin)
{
    alia_draw_command_header const& header = list.headers[cmd_index];
    if (header.payload_offset + header.payload_size > list.payload_size)
        return;
    // Only the primitive and text run materials can be expressed as DOM nodes.
    if (header.material == ALIA_TEXT_RUN_MATERIAL_ID)
    {
        present_text_run_command(
            p, list, header, container_id, container_origin);
        return;
    }
    if (header.material != ALIA_PRIMITIVE_MATERIAL_ID)
        return;

    auto const& prim = *reinterpret_cast<alia_draw_primitive_command const*>(
        list.payloads + header.payload_offset);

    alia_display_scope const& scope = list.scopes[header.scope];
    alia_box const frame_box = alia_box_translate(prim.box, scope.origin);
    if (frame_box.size.x <= 0.f || frame_box.size.y <= 0.f)
        return;

    alia_box const local_box
        = {.min = alia_vec2f_sub(frame_box.min, container_origin),
           .size = frame_box.size};

    // Every DOM node is keyed by a real identity, so primitives need draw IDs.
    alia_draw_id const did = alia_draw_header_id(&header);
    ALIA_ASSERT(alia_draw_id_is_valid(did));

    alia_dom_node_id const id = present_keyed_child(
        p,
        container_id,
        paint_item_key(did),
        ALIA_DOM_NODE_PAINT,
        ALIA_ELEMENT_ID_NONE);
    retained_dom_node& node = node_at(p, id);
    sync_bounds(p, node, local_box);
    sync_z_index(p, node, header.z, node_role::paint);
    sync_paint_style(p, node, extract_paint_style(prim));
}

void
present_hit_element(
    alia_dom_driver& p,
    alia_display_list const& list,
    alia_element_index el_index,
    alia_dom_node_id container_id,
    alia_vec2f container_origin)
{
    alia_display_element const& element = list.elements[el_index];
    if (element.flags == 0)
        return;

    alia_display_scope const& scope = list.scopes[element.scope];
    alia_box const frame_box = alia_box_translate(element.box, scope.origin);
    alia_box const local_box
        = {.min = alia_vec2f_sub(frame_box.min, container_origin),
           .size = frame_box.size};

    item_key const key = hit_item_key(element.element_id);
    alia_dom_node_id const id = present_keyed_child(
        p, container_id, key, ALIA_DOM_NODE_HIT_REGION, element.element_id);
    retained_dom_node& node = node_at(p, id);
    sync_bounds(p, node, local_box);
    sync_z_index(p, node, element.z, node_role::interactive);
    sync_hit_region(p, node, element.flags);
}

// geometry of a DOM container while it's being walked
struct container_frame
{
    alia_dom_node_id id;
    // position of the container's origin in the frame of the scopes that are
    // being walked into it
    alia_vec2f origin;
    // bounds of the container in its own coordinates
    alia_box bounds;
};

void
walk_scope(
    alia_dom_driver& p,
    alia_display_list const& list,
    alia_scope_index scope_index,
    container_frame const& container,
    container_frame const& surface_root);

void
present_scroll_scope(
    alia_dom_driver& p,
    alia_display_list const& list,
    alia_scope_index scope_index,
    container_frame const& container,
    container_frame const& surface_root)
{
    alia_display_scope const& scope = list.scopes[scope_index];
    alia_display_scroll const& scroll = list.scrolls[scope.detail];
    alia_box const viewport_in_container
        = {.min = alia_vec2f_sub(scroll.viewport.min, container.origin),
           .size = scroll.viewport.size};
    // The browser draws a container's scrollbars inside of it, but the
    // viewport excludes them (since layout has already set aside their
    // gutters), so the container extends past the viewport by the gutter of
    // each of the browser's scrollbars that's showing. (A scrollbar shows
    // along a scrollable axis whenever the content overflows the viewport
    // along it.)
    alia_box scroll_box = viewport_in_container;
    if (scroll.native_scrollbars != 0)
    {
        if ((scroll.scrollable_axes & 2) != 0
            && scroll.content_size.y > scroll.viewport.size.y)
        {
            scroll_box.size.x += p.scrollbar_gutter[1];
        }
        if ((scroll.scrollable_axes & 1) != 0
            && scroll.content_size.x > scroll.viewport.size.x)
        {
            scroll_box.size.y += p.scrollbar_gutter[0];
        }
    }

    alia_dom_node_id const scroll_id = present_keyed_child(
        p,
        container.id,
        scroll_item_key(scroll.id),
        ALIA_DOM_NODE_SCROLL_VIEW,
        scroll.id);
    sync_bounds(p, node_at(p, scroll_id), scroll_box);
    sync_scroll_config(p, node_at(p, scroll_id), scroll);

    // The content spacer is the scroll container's only structural child.
    // (Note that creating it can reallocate the node table, so references to
    // nodes can't be held across this.)
    alia_dom_node_id const content_id = present_keyed_child(
        p,
        scroll_id,
        scroll_content_item_key(scroll.id),
        ALIA_DOM_NODE_SCROLL_CONTENT,
        ALIA_ELEMENT_ID_NONE);
    node_at(p, scroll_id).scroll_content_node = content_id;
    alia_box const content_box = {{0.f, 0.f}, scroll.content_size};
    sync_bounds(p, node_at(p, content_id), content_box);

    // If the container's offset has to be set (e.g., for `scroll_into_view`),
    // leave that until the walk is done.
    auto sit = p.scroll_states.find(make_element_key(scroll.id));
    if (sit != p.scroll_states.end() && sit->second.pending_programmatic_sync)
        p.scroll_syncs.push_back(scroll_id);

    // The scroll scope opens the content frame, whose origin is the top-left
    // corner of the content container.
    uint32_t const outer_lowest_z = p.lowest_z;
    p.lowest_z = no_z;
    walk_scope(
        p,
        list,
        scope_index,
        {.id = content_id, .origin = {0.f, 0.f}, .bounds = content_box},
        surface_root);

    finish_container(p, content_id);
    finish_container(p, scroll_id);

    // A scroll container is a stacking context, so it's stacked as a unit. It
    // goes where the emulated one's scroll region would: on the CONTENT plane
    // of the layer that it was opened in. The display list doesn't record that
    // layer, so use the lowest one that the content is in. (Content can raise
    // its own Z base, but it has no reason to lower it.)
    if (p.lowest_z != no_z)
    {
        uint32_t const layer
            = p.lowest_z - p.lowest_z % ALIA_Z_LAYER_SPACING;
        sync_z_index(
            p,
            node_at(p, scroll_id),
            alia_z_index(layer + ALIA_Z_PLANE_CONTENT),
            node_role::interactive);
    }
    p.lowest_z = (std::min) (p.lowest_z, outer_lowest_z);
}

void
present_clip_scope(
    alia_dom_driver& p,
    alia_display_list const& list,
    alia_scope_index scope_index,
    container_frame const& container,
    container_frame const& surface_root)
{
    alia_display_scope const& scope = list.scopes[scope_index];
    alia_box const clip_in_container
        = {.min = alia_vec2f_sub(scope.clip.min, container.origin),
           .size = scope.clip.size};

    // A clip that doesn't actually cut into the container needs no node.
    if (!clip_is_strict_inside_container(clip_in_container, container.bounds))
    {
        walk_scope(p, list, scope_index, container, surface_root);
        return;
    }

    alia_dom_node_id const clip_id = present_keyed_child(
        p,
        container.id,
        clip_item_key(list.clips[scope.detail].id),
        ALIA_DOM_NODE_CLIP,
        ALIA_ELEMENT_ID_NONE);
    sync_bounds(p, node_at(p, clip_id), clip_in_container);

    walk_scope(
        p,
        list,
        scope_index,
        {.id = clip_id,
         .origin = scope.clip.min,
         .bounds = {{0.f, 0.f}, scope.clip.size}},
        surface_root);
    finish_container(p, clip_id);
}

void
present_surface_placeholder(
    alia_dom_driver& p,
    alia_display_list const& list,
    alia_scope_index scope_index,
    container_frame const& container)
{
    alia_display_scope const& scope = list.scopes[scope_index];
    alia_display_surface const& surface = list.surfaces[scope.detail];
    alia_box const bounds
        = {.min = alia_vec2f_sub(surface.bounds.min, container.origin),
           .size = surface.bounds.size};

    alia_dom_node_id const id = present_keyed_child(
        p,
        container.id,
        surface_item_key(surface.id),
        ALIA_DOM_NODE_SURFACE,
        ALIA_ELEMENT_ID_NONE,
        surface.id);
    retained_dom_node& node = node_at(p, id);
    sync_bounds(p, node, bounds);
    sync_z_index(p, node, surface.z, node_role::interactive);
}

void
walk_scope(
    alia_dom_driver& p,
    alia_display_list const& list,
    alia_scope_index scope_index,
    container_frame const& container,
    container_frame const& surface_root)
{
    ALIA_ASSERT(scope_index < list.scope_count);

    for (alia_scope_item_index ii = list.scopes[scope_index].first_item;
         ii != ALIA_SCOPE_ITEM_INDEX_NONE;
         ii = list.scope_items[ii].next)
    {
        alia_display_scope_item const& item = list.scope_items[ii];
        alia_scope_index const child_index = item.child;
        if (child_index == ALIA_SCOPE_INDEX_NONE)
        {
            alia_command_index const cmd_end
                = item.first_command + item.command_count;
            for (alia_command_index cmd = item.first_command; cmd != cmd_end;
                 ++cmd)
            {
                present_draw_command(
                    p, list, cmd, container.id, container.origin);
            }
            alia_element_index const el_end
                = item.first_element + item.element_count;
            for (alia_element_index el = item.first_element; el != el_end;
                 ++el)
            {
                present_hit_element(
                    p, list, el, container.id, container.origin);
            }
            continue;
        }

        switch (list.scopes[child_index].kind)
        {
            case ALIA_SCOPE_KIND_CLIP:
                present_clip_scope(
                    p, list, child_index, container, surface_root);
                break;

            case ALIA_SCOPE_KIND_SCROLL:
                present_scroll_scope(
                    p, list, child_index, container, surface_root);
                break;

            case ALIA_SCOPE_KIND_OVERLAY:
                // Overlays are children of their surface's scope, so they're
                // only reached from the surface's own container.
                ALIA_ASSERT(container.id == surface_root.id);
                walk_scope(p, list, child_index, surface_root, surface_root);
                break;

            case ALIA_SCOPE_KIND_SURFACE:
                present_surface_placeholder(p, list, child_index, container);
                break;

            case ALIA_SCOPE_KIND_TARGET:
                // Offscreen targets can't be expressed in the DOM.
                break;

            case ALIA_SCOPE_KIND_TRANSLATE:
            default:
                walk_scope(p, list, child_index, container, surface_root);
                break;
        }
    }
}

// Set the offsets of the scroll containers that the walk collected. Browsers
// ignore the offset of a container that isn't attached to the document yet (or
// that has no content to scroll), so this has to come after the walk has
// placed everything.
void
sync_scroll_offsets(alia_dom_driver& p)
{
    for (alia_dom_node_id const id : p.scroll_syncs)
    {
        scroll_state_entry& state
            = p.scroll_states[make_element_key(node_at(p, id).element_id)];
        state.pending_programmatic_sync = false;
        alia_dom_op op{};
        op.kind = ALIA_DOM_OP_SET_SCROLL_OFFSET;
        op.node = id;
        op.scroll_offset = state.offset;
        emit_op(p, op);
    }
    p.scroll_syncs.clear();
}

void
apply_display_list(alia_dom_driver& p, alia_display_list const& list)
{
    if (list.revision == p.applied_revision)
        return;
    // The driver realizes elements and paint in the same DOM tree, so it
    // can't apply a list without draw commands (which would remove every
    // paint node). It asks for only drawn lists through `sync_flags`.
    ALIA_ASSERT((list.flags & ALIA_OUTPUT_DRAW) != 0);
    if (list.surface_count == 0)
        return;
    alia_display_surface const& root = list.surfaces[0];
    if (root.kind != ALIA_SURFACE_KIND_NATIVE)
        return;
    p.applied_revision = list.revision;

    size_t const ops_before = p.ops.size();
    ++p.walk_counter;
    p.last_slow_path_count = 0;
    p.lowest_z = no_z;
    collect_deactivations(p, list);

    container_frame const root_container = {
        .id = ALIA_DOM_ROOT_NODE_ID,
        .origin = {0.f, 0.f},
        .bounds = {{0.f, 0.f}, root.bounds.size},
    };
    reset_container_walk(container_at(p, ALIA_DOM_ROOT_NODE_ID));
    walk_scope(p, list, root.scope, root_container, root_container);
    finish_container(p, ALIA_DOM_ROOT_NODE_ID);
    sync_scroll_offsets(p);

    p.last_node_count = p.live_node_count;
    p.last_op_count = static_cast<uint32_t>(p.ops.size() - ops_before);
}

// platform and renderer callbacks

float
dom_get_scrollbar_gutter(void* user, unsigned axis)
{
    auto* p = static_cast<alia_dom_driver*>(user);
    return (p && axis < 2) ? p->scrollbar_gutter[axis] : 0.f;
}

alia_vec2f
dom_get_scroll_offset(void* user, alia_element_id id)
{
    auto* p = static_cast<alia_dom_driver*>(user);
    if (!p)
        return {0.f, 0.f};
    auto it = p->scroll_states.find(make_element_key(id));
    if (it == p->scroll_states.end())
        return {0.f, 0.f};
    return it->second.offset;
}

void
dom_set_scroll_offset(void* user, alia_element_id id, alia_vec2f offset)
{
    auto* p = static_cast<alia_dom_driver*>(user);
    if (!p)
        return;
    scroll_state_entry& entry = p->scroll_states[make_element_key(id)];
    entry.offset = offset;
    entry.pending_programmatic_sync = true;
}

void
dom_sync(void* user, alia_display_list const* list)
{
    apply_display_list(*static_cast<alia_dom_driver*>(user), *list);
}

void
dom_render(
    void* user, alia_display_list const* list, alia_surface_index surface)
{
    // The driver only handles the native root surface, and it applies the
    // whole thing at once.
    if (surface == 0)
        apply_display_list(*static_cast<alia_dom_driver*>(user), *list);
}

} // namespace

extern "C" {

alia_struct_spec
alia_dom_driver_object_spec(void)
{
    return alia_struct_spec{
        .size = sizeof(alia_dom_driver), .align = alignof(alia_dom_driver)};
}

alia_dom_driver*
alia_dom_driver_init(void* object_storage)
{
    ALIA_ASSERT(object_storage != nullptr);
    auto* driver = new (object_storage) alia_dom_driver{};
    driver->nodes.resize(1);
    driver->containers.resize(1);
    return driver;
}

alia_native_ops
alia_dom_driver_native_ops(alia_dom_driver* driver)
{
    ALIA_ASSERT(driver);
    alia_native_ops ops = alia_native_ops_default();
    ops.root_surface_kind = ALIA_SURFACE_KIND_NATIVE;
    ops.native_surface_caps
        = ALIA_SURFACE_CAP_NATIVE_SCROLL | ALIA_SURFACE_CAP_NATIVE_HIT_TEST;
    ops.sync_flags = ALIA_OUTPUT_DRAW;
    ops.sync = dom_sync;
    ops.get_scrollbar_gutter = dom_get_scrollbar_gutter;
    ops.get_scroll_offset = dom_get_scroll_offset;
    ops.set_scroll_offset = dom_set_scroll_offset;
    ops.user = driver;
    return ops;
}

void
alia_dom_driver_attach(alia_dom_driver* driver, alia_ui_system* ui)
{
    ALIA_ASSERT(driver);
    ALIA_ASSERT(ui);
    driver->ui = ui;

    alia_native_ops const native = alia_dom_driver_native_ops(driver);
    alia_ui_system_set_native_ops(ui, &native);

    alia_renderer_ops renderer{};
    renderer.render = dom_render;
    renderer.user = driver;
    alia_ui_system_set_renderer(ui, ALIA_SURFACE_KIND_NATIVE, &renderer);
}

void
alia_dom_driver_destroy(alia_dom_driver* driver)
{
    if (!driver)
        return;
    if (driver->ui)
    {
        alia_ui_system_set_native_ops(driver->ui, nullptr);
        alia_ui_system_set_renderer(
            driver->ui, ALIA_SURFACE_KIND_NATIVE, nullptr);
        driver->ui = nullptr;
    }
    driver->~alia_dom_driver();
}

void
alia_dom_driver_update(alia_dom_driver* driver, alia_display_list const* list)
{
    ALIA_ASSERT(driver);
    ALIA_ASSERT(list);
    apply_display_list(*driver, *list);
}

void
alia_dom_driver_set_scrollbar_gutter(
    alia_dom_driver* driver, unsigned axis, float thickness)
{
    ALIA_ASSERT(driver);
    if (axis < 2)
        driver->scrollbar_gutter[axis] = thickness;
}

bool
alia_dom_driver_notify_scroll(
    alia_dom_driver* driver,
    alia_dom_node_id scroll_node,
    alia_vec2f scroll_offset)
{
    ALIA_ASSERT(driver);
    if (scroll_node == 0 || scroll_node >= driver->nodes.size())
        return false;
    retained_dom_node const& node = driver->nodes[scroll_node];
    if (!node.alive || node.kind != ALIA_DOM_NODE_SCROLL_VIEW)
        return false;
    scroll_state_entry& state
        = driver->scroll_states[make_element_key(node.element_id)];
    state.offset = scroll_offset;
    state.pending_programmatic_sync = false;
    return true;
}

alia_element_id
alia_dom_driver_element_for_node(
    alia_dom_driver const* driver, alia_dom_node_id node)
{
    ALIA_ASSERT(driver);
    if (node == 0 || node >= driver->nodes.size())
        return ALIA_ELEMENT_ID_NONE;
    retained_dom_node const& n = driver->nodes[node];
    if (!n.alive)
        return ALIA_ELEMENT_ID_NONE;
    return n.element_id;
}

alia_dom_node_id
alia_dom_driver_node_for_element(
    alia_dom_driver const* driver, alia_element_id id)
{
    ALIA_ASSERT(driver);
    if (!alia_element_id_is_valid(id))
        return 0;
    auto it = driver->element_to_node.find(make_element_key(id));
    if (it == driver->element_to_node.end())
        return 0;
    return it->second;
}

alia_instance_id
alia_dom_driver_surface_for_node(
    alia_dom_driver const* driver, alia_dom_node_id node)
{
    ALIA_ASSERT(driver);
    if (node == 0 || node >= driver->nodes.size())
        return ALIA_INSTANCE_ID_NONE;
    retained_dom_node const& n = driver->nodes[node];
    if (!n.alive || n.kind != ALIA_DOM_NODE_SURFACE)
        return ALIA_INSTANCE_ID_NONE;
    return n.surface_id;
}

alia_dom_node_id
alia_dom_driver_node_for_surface(
    alia_dom_driver const* driver, alia_instance_id id)
{
    ALIA_ASSERT(driver);
    auto it = driver->surface_to_node.find(id.value);
    if (it == driver->surface_to_node.end())
        return 0;
    return it->second;
}

alia_dom_op const*
alia_dom_driver_ops(alia_dom_driver const* driver, size_t* out_count)
{
    ALIA_ASSERT(driver);
    ALIA_ASSERT(out_count);
    *out_count = driver->ops.size();
    return driver->ops.empty() ? nullptr : driver->ops.data();
}

char const*
alia_dom_driver_op_text(
    alia_dom_driver const* driver, alia_dom_op const* op, size_t* length)
{
    ALIA_ASSERT(driver && op && length);
    ALIA_ASSERT(op->kind == ALIA_DOM_OP_SET_TEXT);
    ALIA_ASSERT(op->text.offset + op->text.length <= driver->op_text.size());
    *length = op->text.length;
    return driver->op_text.data() + op->text.offset;
}

void
alia_dom_driver_clear_ops(alia_dom_driver* driver)
{
    ALIA_ASSERT(driver);
    driver->ops.clear();
    driver->op_text.clear();
}

uint32_t
alia_dom_driver_last_node_count(alia_dom_driver const* driver)
{
    ALIA_ASSERT(driver);
    return driver->last_node_count;
}

uint32_t
alia_dom_driver_last_op_count(alia_dom_driver const* driver)
{
    ALIA_ASSERT(driver);
    return driver->last_op_count;
}

uint32_t
alia_dom_driver_last_slow_path_count(alia_dom_driver const* driver)
{
    ALIA_ASSERT(driver);
    return driver->last_slow_path_count;
}

} // extern "C"
