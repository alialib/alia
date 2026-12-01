#include <alia/abi/ui/library.h>

#include <algorithm>
#include <cstdint>

#include <alia/abi/kernel/routing.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/kernel/timing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/events.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/input/elements.h>
#include <alia/abi/ui/input/keyboard.h>
#include <alia/abi/ui/input/pointer.h>
#include <alia/abi/ui/layout/utilities.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/system/platform.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/styling/color_program.hpp>

using namespace alia::operators;

namespace alia {

struct scroll_view_state;

struct scroll_view_layout_node
{
    alia_layout_container base;
    scroll_view_state* data;
};

struct scroll_view_placement
{
    alia_box viewport_box;
    alia_vec2f content_size;
    alia_vec2f view_size;
    alia_box scrollbar_area[2];
    bool scrollbar_on[2];
};

struct scrollbar_data
{
    float logical = 0.f;
    float smoothed = 0.f;
    float physical = 0.f;
    float drag_start_delta = 0.f;
    alia_timer_state repeat_timer = {};
    int8_t repeat_direction = 0;
};

struct scroll_view_state
{
    scrollbar_data bar[2];
    alia_scroll_view_flags_t flags = ALIA_SCROLL_VIEW_X | ALIA_SCROLL_VIEW_Y;
    alia_layout_flags_t layout_flags = 0;
    alia_scrollbar_style style = {};
    float gutter[2] = {0.f, 0.f};
    alia_vec2f content_size = {0.f, 0.f};
    alia_vec2f view_size = {0.f, 0.f};
    bool scrollbars_on[2] = {false, false};
    bool native_scroll = false;
};

static inline float
axis_of(alia_vec2f const& v, unsigned axis)
{
    return axis == 0 ? v.x : v.y;
}

static inline float&
axis_of(alia_vec2f& v, unsigned axis)
{
    return axis == 0 ? v.x : v.y;
}

static inline float
clamp_float(float x, float lo, float hi)
{
    return (std::max) (lo, (std::min) (x, hi));
}

static inline float
max_logical(scroll_view_placement const& p, unsigned axis)
{
    return (
        std::max) (0.f,
                   axis_of(p.content_size, axis) - axis_of(p.view_size, axis));
}

static float
clamp_logical(scroll_view_placement const& p, unsigned axis, float logical)
{
    return clamp_float(logical, 0.f, max_logical(p, axis));
}

static float
max_physical(
    scroll_view_state const& data,
    scroll_view_placement const& p,
    unsigned axis)
{
    float const button_len = data.style.button_length;
    float const area_len = axis == 0 ? p.scrollbar_area[axis].size.x
                                     : p.scrollbar_area[axis].size.y;
    float const bg_len = area_len - 2.f * button_len;
    if (bg_len <= 0.f)
        return 0.f;
    float const content = axis_of(p.content_size, axis);
    float const view = axis_of(p.view_size, axis);
    if (content <= 0.f)
        return 0.f;
    float const thumb_len = (std::max) (data.style.minimum_thumb_length,
                                        view * bg_len / content);
    return (std::max) (0.f, bg_len - thumb_len);
}

static float
logical_to_physical(
    scroll_view_state const& data,
    scroll_view_placement const& p,
    unsigned axis,
    float logical)
{
    float const max_l = max_logical(p, axis);
    float const max_p = max_physical(data, p, axis);
    if (max_l <= 0.f || max_p <= 0.f)
        return 0.f;
    return clamp_float(logical * max_p / max_l, 0.f, max_p);
}

static float
physical_to_logical(
    scroll_view_state const& data,
    scroll_view_placement const& p,
    unsigned axis,
    float physical)
{
    float const max_l = max_logical(p, axis);
    float const max_p = max_physical(data, p, axis);
    if (max_l <= 0.f || max_p <= 0.f)
        return 0.f;
    return clamp_float(physical * max_l / max_p, 0.f, max_l);
}

static void
set_logical(
    scroll_view_state& data,
    scroll_view_placement const& p,
    unsigned axis,
    float logical)
{
    auto& bar = data.bar[axis];
    bar.logical = clamp_logical(p, axis, logical);
    bar.physical = logical_to_physical(data, p, axis, bar.logical);
    bar.smoothed = bar.logical;
}

static alia_box
thumb_area(
    scroll_view_state const& data,
    scroll_view_placement const& p,
    unsigned axis)
{
    alia_box area = p.scrollbar_area[axis];
    float const button_len = data.style.button_length;
    float const bg_len
        = (axis == 0 ? area.size.x : area.size.y) - 2.f * button_len;
    float const content = axis_of(p.content_size, axis);
    float const view = axis_of(p.view_size, axis);
    float const length
        = content <= 0.f ? bg_len
                         : (std::max) (data.style.minimum_thumb_length,
                                       view * bg_len / content);
    if (axis == 0)
    {
        area.min.x += button_len + data.bar[axis].physical;
        area.size.x = length;
    }
    else
    {
        area.min.y += button_len + data.bar[axis].physical;
        area.size.y = length;
    }
    return area;
}

static alia_box
button_area(
    scroll_view_state const& data,
    scroll_view_placement const& p,
    unsigned axis,
    bool hi)
{
    alia_box area = p.scrollbar_area[axis];
    float const len = data.style.button_length;
    if (axis == 0)
    {
        area.size.x = len;
        if (hi)
            area.min.x += p.scrollbar_area[axis].size.x - len;
    }
    else
    {
        area.size.y = len;
        if (hi)
            area.min.y += p.scrollbar_area[axis].size.y - len;
    }
    return area;
}

static alia_box
page_area(
    scroll_view_state const& data,
    scroll_view_placement const& p,
    unsigned axis,
    bool after_thumb)
{
    alia_box area = p.scrollbar_area[axis];
    alia_box thumb = thumb_area(data, p, axis);
    float const button_len = data.style.button_length;
    if (axis == 0)
    {
        float const bg_start = area.min.x + button_len;
        float const bg_end = area.min.x + area.size.x - button_len;
        if (!after_thumb)
        {
            area.min.x = bg_start;
            area.size.x = (std::max) (0.f, thumb.min.x - bg_start);
        }
        else
        {
            float const start = thumb.min.x + thumb.size.x;
            area.min.x = start;
            area.size.x = (std::max) (0.f, bg_end - start);
        }
    }
    else
    {
        float const bg_start = area.min.y + button_len;
        float const bg_end = area.min.y + area.size.y - button_len;
        if (!after_thumb)
        {
            area.min.y = bg_start;
            area.size.y = (std::max) (0.f, thumb.min.y - bg_start);
        }
        else
        {
            float const start = thumb.min.y + thumb.size.y;
            area.min.y = start;
            area.size.y = (std::max) (0.f, bg_end - start);
        }
    }
    return area;
}

// Return the element ID for one part of a scrollbar. The parts for both axes
// are carved from a single ID range starting at `scrollbar_base`.
static alia_element_id
scrollbar_part_id(
    alia_ui_context* ctx,
    alia_instance_id scrollbar_base,
    unsigned axis,
    unsigned slot)
{
    ALIA_ASSERT(axis < 2 && slot < 5);
    return alia_element_id_here(
        alia_ctx_kernel(ctx),
        alia_instance_id_at(scrollbar_base, axis * 5 + slot));
}

static void
scroll_view_handle_key(
    scroll_view_state& data,
    scroll_view_placement const& p,
    alia_key_info const& key)
{
    if (key.mods != 0)
        return;
    float const line = data.style.line_size;
    if (alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_UP_ARROW, ALIA_KEY_UP_ARROW))
        set_logical(data, p, 1, data.bar[1].logical - line);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_DOWN_ARROW, ALIA_KEY_DOWN_ARROW))
        set_logical(data, p, 1, data.bar[1].logical + line);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_LEFT_ARROW, ALIA_KEY_LEFT_ARROW))
        set_logical(data, p, 0, data.bar[0].logical - line);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_RIGHT_ARROW, ALIA_KEY_RIGHT_ARROW))
        set_logical(data, p, 0, data.bar[0].logical + line);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_PAGE_UP, ALIA_KEY_PAGE_UP))
        set_logical(data, p, 1, data.bar[1].logical - axis_of(p.view_size, 1));
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_PAGE_DOWN, ALIA_KEY_PAGE_DOWN))
        set_logical(data, p, 1, data.bar[1].logical + axis_of(p.view_size, 1));
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_HOME, ALIA_KEY_HOME))
        set_logical(data, p, 1, 0.f);
    else if (
        alia_key_info_matches_hid_or_logical(key, ALIA_HID_END, ALIA_KEY_END))
        set_logical(data, p, 1, max_logical(p, 1));
}

static void
draw_scrollbar(
    alia_ui_context* ctx,
    alia_element_id base_id,
    alia_instance_id scrollbar_base,
    scroll_view_state& data,
    scroll_view_placement const& p,
    unsigned axis)
{
    alia_style_environment const* env = alia_ctx_style(ctx)->environment;
    alia_box const sb = p.scrollbar_area[axis];
    alia_box const thumb = thumb_area(data, p, axis);
    alia_box const btn0 = button_area(data, p, axis, false);
    alia_box const btn1 = button_area(data, p, axis, true);
    alia_interaction_status_t const thumb_status
        = alia_element_get_interaction_status(
            ctx, scrollbar_part_id(ctx, scrollbar_base, axis, 0), 0);

    // Gutter scrollbars share BACKGROUND. Primitive emission order stacks
    // track, thumb, buttons, then arrow glyphs within the plane.
    alia_z_index const z = alia_z(ctx, ALIA_Z_PLANE_BACKGROUND);

    alia_instance_id const draw_base = base_id.id;
    uint32_t const draw_sub0 = 64u + axis * 8u;

    alia_draw_rounded_box(
        ctx,
        {draw_base, draw_sub0 + 0},
        z,
        sb,
        alia_color_program_resolve(
            env, data.style.steps, data.style.track_color),
        0.f);

    alia_draw_rounded_box(
        ctx,
        {draw_base, draw_sub0 + 1},
        z,
        thumb,
        alia_color_program_resolve(
            env, data.style.steps, data.style.thumb_color),
        data.style.thumb_corner_radius);

    if ((thumb_status
         & (ALIA_INTERACTION_STATUS_ACTIVE | ALIA_INTERACTION_STATUS_HOVERED))
        != 0)
    {
        alia_draw_rounded_box(
            ctx,
            {draw_base, draw_sub0 + 2},
            z,
            thumb,
            alia_color_program_resolve(
                env, data.style.steps, data.style.highlight),
            data.style.thumb_corner_radius);
    }

    alia_srgba8 const button = alia_color_program_resolve(
        env, data.style.steps, data.style.button_color);
    alia_draw_rounded_box(
        ctx, {draw_base, draw_sub0 + 3}, z, btn0, button, 0.f);
    alia_draw_rounded_box(
        ctx, {draw_base, draw_sub0 + 4}, z, btn1, button, 0.f);

    float const rotation0 = axis == 0 ? 270.f : 0.f;
    float const rotation1 = axis == 0 ? 90.f : 180.f;
    alia_srgba8 const glyph = alia_color_program_resolve(
        env, data.style.steps, data.style.glyph_color);
    alia_draw_equilateral_triangle(
        ctx, {draw_base, draw_sub0 + 5}, z, btn0, glyph, rotation0);
    alia_draw_equilateral_triangle(
        ctx, {draw_base, draw_sub0 + 6}, z, btn1, glyph, rotation1);
}

static void
do_scrollbar_pass(
    alia_ui_context* ctx,
    alia_element_id base_id,
    alia_instance_id scrollbar_base,
    scroll_view_state& data,
    scroll_view_placement const& p,
    unsigned axis)
{
    if (!p.scrollbar_on[axis])
        return;

    auto& bar = data.bar[axis];
    alia_element_id const thumb_id
        = scrollbar_part_id(ctx, scrollbar_base, axis, 0);
    alia_element_id const btn0_id
        = scrollbar_part_id(ctx, scrollbar_base, axis, 1);
    alia_element_id const btn1_id
        = scrollbar_part_id(ctx, scrollbar_base, axis, 2);
    alia_element_id const page0_id
        = scrollbar_part_id(ctx, scrollbar_base, axis, 3);
    alia_element_id const page1_id
        = scrollbar_part_id(ctx, scrollbar_base, axis, 4);

    // Keep the physical position in sync on every pass so that elements and
    // draw commands are always output from the same values.
    if (!alia_element_is_drag_in_progress(ctx, thumb_id, ALIA_BUTTON_LEFT))
        bar.physical = logical_to_physical(data, p, axis, bar.logical);

    if (get_event_category(*ctx) == ALIA_CATEGORY_INPUT)
    {
        if (alia_element_detect_mouse_press(ctx, btn0_id, ALIA_BUTTON_LEFT))
            set_logical(data, p, axis, bar.logical - data.style.line_size);
        if (alia_element_detect_mouse_press(ctx, btn1_id, ALIA_BUTTON_LEFT))
            set_logical(data, p, axis, bar.logical + data.style.line_size);

        float const page = axis_of(p.view_size, axis);
        if (alia_element_detect_mouse_press(ctx, page0_id, ALIA_BUTTON_LEFT))
            set_logical(data, p, axis, bar.logical - page);
        if (alia_element_detect_mouse_press(ctx, page1_id, ALIA_BUTTON_LEFT))
            set_logical(data, p, axis, bar.logical + page);

        if (alia_element_detect_mouse_press(ctx, thumb_id, ALIA_BUTTON_LEFT))
        {
            alia_vec2f const pointer = alia_input_pointer_position(ctx);
            float const pointer_axis = axis == 0 ? pointer.x : pointer.y;
            float const thumb_min
                = axis == 0 ? thumb_area(data, p, axis).min.x
                            : thumb_area(data, p, axis).min.y;
            bar.drag_start_delta = thumb_min - pointer_axis;
        }
        if (alia_element_detect_drag(ctx, thumb_id, ALIA_BUTTON_LEFT))
        {
            alia_vec2f const pointer = alia_input_pointer_position(ctx);
            float const pointer_axis = axis == 0 ? pointer.x : pointer.y;
            float const sb_min = axis == 0 ? p.scrollbar_area[axis].min.x
                                           : p.scrollbar_area[axis].min.y;
            float const physical = pointer_axis + bar.drag_start_delta - sb_min
                                 - data.style.button_length;
            bar.physical
                = clamp_float(physical, 0.f, max_physical(data, p, axis));
            bar.logical = physical_to_logical(data, p, axis, bar.physical);
            bar.smoothed = bar.logical;
        }
    }

    if (get_event_category(*ctx) == ALIA_CATEGORY_OUTPUT)
    {
        alia_box thumb = thumb_area(data, p, axis);
        alia_box btn0 = button_area(data, p, axis, false);
        alia_box btn1 = button_area(data, p, axis, true);
        alia_box page0 = page_area(data, p, axis, false);
        alia_box page1 = page_area(data, p, axis, true);
        alia_element_box_region(
            ctx,
            thumb_id,
            &thumb,
            ALIA_Z_PLANE_BACKGROUND,
            ALIA_REGION_MOUSE | ALIA_REGION_TOUCH_DRAG);
        alia_element_box_region(
            ctx, btn0_id, &btn0, ALIA_Z_PLANE_BACKGROUND, ALIA_REGION_MOUSE);
        alia_element_box_region(
            ctx, btn1_id, &btn1, ALIA_Z_PLANE_BACKGROUND, ALIA_REGION_MOUSE);
        alia_element_box_region(
            ctx, page0_id, &page0, ALIA_Z_PLANE_BACKGROUND, ALIA_REGION_MOUSE);
        alia_element_box_region(
            ctx, page1_id, &page1, ALIA_Z_PLANE_BACKGROUND, ALIA_REGION_MOUSE);

        if (alia_is_draw_pass(ctx))
            draw_scrollbar(ctx, base_id, scrollbar_base, data, p, axis);
    }
}

static void
handle_scroll_into_view(
    scroll_view_state& data,
    scroll_view_placement const& p,
    alia_box const& surface_viewport,
    alia_scroll_into_view const& e)
{
    alia_box const region = e.region;
    float const r_min[2] = {region.min.x, region.min.y};
    float const r_max[2]
        = {region.min.x + region.size.x, region.min.y + region.size.y};
    float const v_min[2] = {surface_viewport.min.x, surface_viewport.min.y};
    float const v_max[2]
        = {v_min[0] + p.view_size.x, v_min[1] + p.view_size.y};
    for (unsigned axis = 0; axis != 2; ++axis)
    {
        float correction = 0.f;
        if (r_min[axis] < v_min[axis])
            correction = r_min[axis] - v_min[axis];
        else if (r_max[axis] > v_max[axis])
            correction = r_max[axis] - v_max[axis];
        if (correction != 0.f)
        {
            set_logical(data, p, axis, data.bar[axis].logical + correction);
        }
    }
}

alia_horizontal_requirements
scroll_view_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    auto& n = *reinterpret_cast<scroll_view_layout_node*>(node);
    auto& d = *n.data;
    alia_horizontal_requirements child = {0.f, 0.f};
    if (n.base.first_child)
        child = alia_measure_horizontal(ctx, main_axis, n.base.first_child);

    float required = child.min_size;
    if ((d.flags & ALIA_SCROLL_VIEW_X) && !ctx->measure_preferred_size)
        required = d.style.minimum_thumb_length;
    if (d.flags & ALIA_SCROLL_VIEW_RESERVE_Y)
        required += d.gutter[1];

    d.content_size.x = child.min_size;
    return {
        .min_size = required,
        .growth_factor = alia_resolve_growth_factor(n.base.flags)};
}

alia_vertical_requirements
scroll_view_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& n = *reinterpret_cast<scroll_view_layout_node*>(node);
    auto& d = *n.data;
    float viewport_width = assigned_width;
    if (d.scrollbars_on[1] || (d.flags & ALIA_SCROLL_VIEW_RESERVE_Y))
        viewport_width = (std::max) (0.f, viewport_width - d.gutter[1]);
    float const child_width = (std::max) (viewport_width, d.content_size.x);
    alia_vertical_requirements child = {0.f, 0.f, 0.f, 0.f};
    if (n.base.first_child)
        child = alia_measure_vertical(
            ctx, main_axis, n.base.first_child, child_width);

    float required = child.min_size;
    if ((d.flags & ALIA_SCROLL_VIEW_Y) && !ctx->measure_preferred_size)
        required = d.style.minimum_thumb_length;

    d.content_size.y = child.min_size;
    return {
        .min_size = required,
        .growth_factor = alia_resolve_growth_factor(n.base.flags),
        .ascent = child.ascent,
        .descent = required - child.ascent};
}

void
scroll_view_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& n = *reinterpret_cast<scroll_view_layout_node*>(node);
    auto& d = *n.data;

    bool vertical_on = (d.flags & ALIA_SCROLL_VIEW_RESERVE_Y) != 0;
    bool horizontal_on = (d.flags & ALIA_SCROLL_VIEW_RESERVE_X) != 0;
    alia_vec2f view_size = box.size;

    if (vertical_on)
        view_size.x -= d.gutter[1];
    if (horizontal_on)
        view_size.y -= d.gutter[0];

    bool changed = true;
    for (int i = 0; i != 2 && changed; ++i)
    {
        changed = false;

        bool const needs_vertical = (d.flags & ALIA_SCROLL_VIEW_Y) != 0
                                 && d.content_size.y > view_size.y;
        if (needs_vertical != vertical_on)
        {
            vertical_on = needs_vertical;
            changed = true;
        }

        bool const needs_horizontal = (d.flags & ALIA_SCROLL_VIEW_X) != 0
                                   && d.content_size.x > view_size.x;
        if (needs_horizontal != horizontal_on)
        {
            horizontal_on = needs_horizontal;
            changed = true;
        }

        view_size = box.size;
        if (vertical_on)
            view_size.x -= d.gutter[1];
        if (horizontal_on)
            view_size.y -= d.gutter[0];
    }

    d.scrollbars_on[0] = horizontal_on;
    d.scrollbars_on[1] = vertical_on;
    d.view_size = view_size;

    alia_box viewport = box;
    viewport.size = view_size;

    alia_vec2f content_box_size
        = {(std::max) (view_size.x, d.content_size.x),
           (std::max) (view_size.y, d.content_size.y)};

    scroll_view_placement* placement
        = arena_alloc<scroll_view_placement>(ctx->arena);
    placement->viewport_box = viewport;
    placement->content_size = content_box_size;
    placement->view_size = view_size;
    placement->scrollbar_on[0] = horizontal_on;
    placement->scrollbar_on[1] = vertical_on;
    placement->scrollbar_area[0]
        = {.min = {viewport.min.x, viewport.min.y + viewport.size.y},
           .size = {viewport.size.x, d.gutter[0]}};
    placement->scrollbar_area[1]
        = {.min = {viewport.min.x + viewport.size.x, viewport.min.y},
           .size = {d.gutter[1], viewport.size.y}};

    // Content is laid out in its own coordinates. The scroll view's geometry
    // scope maps those onto the viewport.
    alia_box const child_box = {.min = {0.f, 0.f}, .size = content_box_size};

    if (n.base.first_child)
    {
        alia_assign_boxes(
            ctx, main_axis, n.base.first_child, child_box, baseline);
    }
}

alia_layout_node_vtable scroll_view_vtable
    = {scroll_view_measure_horizontal,
       scroll_view_measure_vertical,
       scroll_view_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

struct scroll_view_scope
{
    scroll_view_layout_node* node = nullptr;
    scroll_view_state* data = nullptr;
    scroll_view_placement placement = {};
    alia_element_id id = ALIA_ELEMENT_ID_NONE;
    bool native_scroll = false;
};

} // namespace alia

using namespace alia;
using namespace alia::color;

ALIA_EXTERN_C_BEGIN

void
alia_scrollbar_style_generate(
    alia_scrollbar_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    ALIA_ASSERT(out);
    ALIA_ASSERT(emitter);
    alia_style_seeds const s = seeds ? *seeds : alia_style_seeds_default();
    *out = alia_scrollbar_style{};

    constexpr float thumb_strengthen = 0.2f;
    constexpr float button_strengthen = 0.1f;

    out->track_color = emit(emitter, sample(surface));
    out->thumb_color
        = emit(emitter, sample(surface) | strengthen(thumb_strengthen));
    out->button_color
        = emit(emitter, sample(surface) | strengthen(button_strengthen));
    out->glyph_color
        = emit(emitter, sample(surface) | strengthen(thumb_strengthen));
    // Fixed coverage, not the theme highlight-weight path.
    out->highlight = emit(emitter, sample(primary) | set_alpha(0x40 / 255.f));

    out->width = 15.f * s.scale;
    out->button_length = 0.f * s.scale;
    out->minimum_thumb_length = 20.f * s.scale;
    out->thumb_corner_radius = 0.f * s.scale * s.roundness;
    out->line_size = 72.f * s.scale;
    out->scroll_sensitivity = 1.f;

    out->steps = alia_color_program_emitter_steps(emitter);
}

void
alia_scroll_view_begin(
    alia_ui_context* ctx,
    alia_layout_flags_t layout_flags,
    alia_scroll_view_flags_t flags)
{
    auto& scope = stack_push<scroll_view_scope>(alia_ctx_kernel(ctx));

    alia_substrate_usage_result result = alia_substrate_use_memory(
        alia_ctx_kernel(ctx),
        sizeof(scroll_view_state),
        alignof(scroll_view_state));
    auto* data = reinterpret_cast<scroll_view_state*>(result.ptr);
    if (result.mode == ALIA_SUBSTRATE_BLOCK_TRAVERSAL_INIT)
    {
        new (data) scroll_view_state;
    }
    scope.data = data;
    scope.id = alia_element_use_id(alia_ctx_kernel(ctx));
    // Reserve the IDs for both axes' scrollbar parts.
    alia_instance_id const scrollbar_base
        = alia_substrate_use_id_range(alia_ctx_kernel(ctx), 10);

    // On surfaces with native scrolling, the platform provides the scrollbars
    // and owns the scroll offset.
    bool const native_scroll
        = (alia_geometry_get_surface_caps(ctx)
           & ALIA_SURFACE_CAP_NATIVE_SCROLL)
       != 0;
    alia_platform_ops const* platform
        = alia_ui_system_get_platform_ops(alia_ctx_system(ctx));
    scope.native_scroll = native_scroll;
    data->native_scroll = native_scroll;

    static alia_scroll_view_flags_t const scroll_axes
        = ALIA_SCROLL_VIEW_X | ALIA_SCROLL_VIEW_Y;
    data->flags = flags;
    if ((data->flags & scroll_axes) == 0)
        data->flags |= scroll_axes;
    data->layout_flags = layout_flags;
    data->style = *alia_scrollbar_style_active(ctx);
    // Dimensional style fields are logical. Layout and drawing are physical.
    data->style.width = alia_px(ctx, data->style.width);
    data->style.button_length = alia_px(ctx, data->style.button_length);
    data->style.minimum_thumb_length
        = alia_px(ctx, data->style.minimum_thumb_length);
    data->style.thumb_corner_radius
        = alia_px(ctx, data->style.thumb_corner_radius);
    data->style.line_size = alia_px(ctx, data->style.line_size);
    for (unsigned axis = 0; axis != 2; ++axis)
    {
        if (!native_scroll)
            data->gutter[axis] = data->style.width;
        else if (platform->get_scrollbar_gutter)
            data->gutter[axis]
                = platform->get_scrollbar_gutter(platform->user, axis);
        else
            data->gutter[axis] = 0.f;
    }

    if (is_refresh_event(*ctx))
    {
        auto* node = arena_alloc<scroll_view_layout_node>(
            alia_ctx_layout(ctx)->emission.arena);
        *node = scroll_view_layout_node{
            .base
            = {.base
               = {.vtable = &scroll_view_vtable, .next_sibling = nullptr},
               .flags = layout_flags,
               .first_child = nullptr},
            .data = data};
        scope.node = node;
        alia_layout_container_activate(ctx, &node->base);
        return;
    }

    auto* placement = arena_alloc<scroll_view_placement>(
        *alia_layout_placement_arena(ctx));
    scope.placement = *placement;

    if (native_scroll)
    {
        // The platform owns the offset, so just track it.
        alia_vec2f const offset
            = platform->get_scroll_offset
                ? platform->get_scroll_offset(platform->user, scope.id)
                : alia_vec2f{0.f, 0.f};
        for (unsigned axis = 0; axis != 2; ++axis)
        {
            float const clamped
                = scope.placement.scrollbar_on[axis]
                    ? clamp_logical(
                          scope.placement, axis, axis_of(offset, axis))
                    : 0.f;
            data->bar[axis].logical = clamped;
            data->bar[axis].smoothed = clamped;
        }
    }
    else
    {
        for (unsigned axis = 0; axis != 2; ++axis)
        {
            if (!scope.placement.scrollbar_on[axis])
                set_logical(*data, scope.placement, axis, 0.f);
            else
            {
                set_logical(
                    *data, scope.placement, axis, data->bar[axis].logical);
            }
        }

        if (get_event_category(*ctx) == ALIA_CATEGORY_OUTPUT)
        {
            alia_element_box_region(
                ctx,
                scope.id,
                &scope.placement.viewport_box,
                ALIA_Z_PLANE_CONTENT,
                ALIA_REGION_SCROLL_INPUT);
        }

        if (get_event_category(*ctx) == ALIA_CATEGORY_INPUT)
        {
            alia_vec2f scroll_input_delta = {};
            if (alia_element_detect_scroll(ctx, scope.id, &scroll_input_delta))
            {
                for (unsigned axis = 0; axis != 2; ++axis)
                {
                    if (!scope.placement.scrollbar_on[axis])
                        continue;
                    set_logical(
                        *data,
                        scope.placement,
                        axis,
                        data->bar[axis].logical
                            + alia_px(ctx, axis_of(scroll_input_delta, axis))
                                  * data->style.scroll_sensitivity);
                }
            }

            alia_element_focus_on_click(ctx, scope.id);
            alia_key_info key = {};
            if (alia_element_detect_key_press(ctx, scope.id, &key))
                scroll_view_handle_key(*data, scope.placement, key);
        }

        for (unsigned axis = 0; axis != 2; ++axis)
        {
            do_scrollbar_pass(
                ctx, scope.id, scrollbar_base, *data, scope.placement, axis);
        }
    }

    uint8_t const scrollable_axes
        = ((data->flags & ALIA_SCROLL_VIEW_X) ? 1u : 0u)
        | ((data->flags & ALIA_SCROLL_VIEW_Y) ? 2u : 0u);
    alia_geometry_push_scroll(
        ctx,
        scope.id,
        scope.placement.viewport_box,
        scope.placement.content_size,
        {data->bar[0].smoothed, data->bar[1].smoothed},
        scrollable_axes,
        native_scroll);
}

void
alia_scroll_view_end(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        auto scope = stack_pop<scroll_view_scope>(alia_ctx_kernel(ctx));
        if (!scope.data)
            return;
        if (scope.node)
            alia_layout_container_deactivate(ctx, &scope.node->base);
        return;
    }

    alia_geometry_pop_scroll(ctx);

    auto scope = stack_pop<scroll_view_scope>(alia_ctx_kernel(ctx));
    if (!scope.data)
        return;

    alia_box const geometry_viewport = alia_box_translate(
        scope.placement.viewport_box, alia_ctx_geometry(ctx)->offset);

    if (get_event_type(*ctx) == ALIA_EVENT_SCROLL_INTO_VIEW)
    {
        auto const& e = as_scroll_into_view_event(*ctx);
        if (e.acknowledged)
        {
            handle_scroll_into_view(
                *scope.data, scope.placement, geometry_viewport, e);
            if (scope.native_scroll)
            {
                alia_platform_ops const* platform
                    = alia_ui_system_get_platform_ops(alia_ctx_system(ctx));
                if (platform->set_scroll_offset)
                {
                    platform->set_scroll_offset(
                        platform->user,
                        scope.id,
                        {scope.data->bar[0].logical,
                         scope.data->bar[1].logical});
                }
            }
        }
    }
    else if (
        !scope.native_scroll
        && get_event_category(*ctx) == ALIA_CATEGORY_INPUT)
    {
        alia_key_info key = {};
        if (alia_input_detect_key_press(ctx, &key))
            scroll_view_handle_key(*scope.data, scope.placement, key);
    }
}

ALIA_EXTERN_C_END
