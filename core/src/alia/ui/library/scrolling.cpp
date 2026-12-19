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
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/system/native.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/styling/color_program.hpp>
#include <alia/ui/display/builder.h>
#include <alia/ui/geometry_internal.h>

// This file implements scrolling in three layers, as described in "SCROLLING"
// in `alia/abi/ui/library.h`: scroll regions, scrollbars (behavior only) and
// the stock scrollbar painter. The standard scroll view at the bottom is just
// those three put together.
//
// The layers only communicate through the region's handle, which keeps the
// boundaries honest: a scrollbar doesn't know which region it belongs to (or
// whether it's along the region's edge), and a region doesn't know whether
// the app draws scrollbars for it at all. The only things that a region knows
// about scrollbars are how much room to set aside for them (which is part of
// its layout) and whether to ask the native layer to show its own.
//
// Positions and lengths are in physical pixels throughout, except for the
// public configuration structures, which are in logical pixels (like styles).

using namespace alia::operators;

namespace alia {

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

static inline bool
can_scroll(alia_scroll_region_handle region, unsigned axis)
{
    return (region.info->scrollable & (1u << axis)) != 0;
}

// Clamp `offset` to the range that `region` can scroll along `axis`. (This
// never returns `-0.0`, so an offset at the start is all zero bytes. That's
// what makes it unmodified state.)
static float
clamp_offset(alia_scroll_region_handle region, unsigned axis, float offset)
{
    if (!can_scroll(region, axis))
        return 0.f;
    return clamp_float(offset, 0.f, alia_scroll_max_offset(region, axis));
}

// SCROLL REGIONS

// persistent data for a scroll region (other than its offset, which is a field
// of its own)
struct scroll_region_data
{
    // the public part - The region's handle points to this, so it has to come
    // first.
    alia_scroll_region_info info = {};
    alia_scroll_view_flags_t flags = ALIA_SCROLL_VIEW_X | ALIA_SCROLL_VIEW_Y;
    // thickness of the gutter for each axis's scrollbar
    float gutter[2] = {0.f, 0.f};
    // minimum length of the viewport along a scrollable axis
    float minimum_length = 0.f;
    // size of the content, as measured by layout
    alia_vec2f measured_size = {0.f, 0.f};
    // ascent and descent of the content, as measured by layout
    float measured_ascent = 0.f;
    float measured_descent = 0.f;
    // which scrollbars were showing as of the last placement - This is used
    // to guess the width available to the content when measuring its height.
    bool scrollbars_on[2] = {false, false};
};

struct scroll_region_layout_node
{
    alia_layout_container base;
    scroll_region_data* data;
};

// the result of placing a scroll region
struct scroll_region_placement
{
    alia_box viewport;
    alia_vec2f content_size;
    bool scrollbar_on[2];
};

alia_horizontal_requirements
scroll_region_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    auto& n = *reinterpret_cast<scroll_region_layout_node*>(node);
    auto& d = *n.data;
    alia_horizontal_requirements child = {};
    if (n.base.first_child)
        child = alia_measure_horizontal(ctx, main_axis, n.base.first_child);

    float required = child.min_size;
    if ((d.flags & ALIA_SCROLL_VIEW_X) && !ctx->measure_preferred_size)
        required = d.minimum_length;
    float natural = child.natural_size;
    if (d.flags & ALIA_SCROLL_VIEW_RESERVE_Y)
    {
        required += d.gutter[1];
        natural += d.gutter[1];
    }

    // Content should wrap or shrink before it scrolls sideways.
    d.measured_size.x = child.min_size;
    return {
        .min_size = required,
        .natural_size = (std::max) (required, natural),
        .growth_factor = alia_resolve_growth_factor(n.base.flags)};
}

alia_vertical_requirements
scroll_region_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& n = *reinterpret_cast<scroll_region_layout_node*>(node);
    auto& d = *n.data;
    float viewport_width = assigned_width;
    if (d.scrollbars_on[1] || (d.flags & ALIA_SCROLL_VIEW_RESERVE_Y))
        viewport_width = (std::max) (0.f, viewport_width - d.gutter[1]);
    float const child_width = (std::max) (viewport_width, d.measured_size.x);
    alia_vertical_requirements child = {};
    if (n.base.first_child)
        child = alia_measure_vertical(
            ctx, main_axis, n.base.first_child, child_width);

    float required = child.min_size;
    if ((d.flags & ALIA_SCROLL_VIEW_Y) && !ctx->measure_preferred_size)
        required = d.minimum_length;

    // There's nothing to gain from squeezing the content vertically if it can
    // scroll.
    d.measured_size.y
        = (d.flags & ALIA_SCROLL_VIEW_Y) ? child.natural_size : child.min_size;
    d.measured_ascent = child.ascent;
    d.measured_descent = child.descent;
    // The content scrolls, so its baseline means nothing to the region's
    // neighbors, and the region reports none.
    return {
        .min_size = required,
        .natural_size = (std::max) (required, child.natural_size),
        .growth_factor = alia_resolve_growth_factor(n.base.flags)};
}

void
scroll_region_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& n = *reinterpret_cast<scroll_region_layout_node*>(node);
    auto& d = *n.data;

    // Showing one scrollbar takes space away from the other axis, which can
    // make it overflow too, so settle which scrollbars show by iterating.
    // (Two rounds are enough, since a scrollbar never takes space away from
    // its own axis.)
    bool vertical_on = (d.flags & ALIA_SCROLL_VIEW_RESERVE_Y) != 0;
    bool horizontal_on = (d.flags & ALIA_SCROLL_VIEW_RESERVE_X) != 0;
    auto view_size_for = [&](bool vertical, bool horizontal) {
        alia_vec2f size = box.size;
        if (vertical)
            size.x -= d.gutter[1];
        if (horizontal)
            size.y -= d.gutter[0];
        return size;
    };
    auto overflows = [](float content_length, float view_length) {
        return content_length > view_length + ALIA_LAYOUT_FIT_TOLERANCE;
    };
    alia_vec2f view_size = view_size_for(vertical_on, horizontal_on);
    bool changed = true;
    for (int i = 0; i != 2 && changed; ++i)
    {
        changed = false;

        bool const needs_vertical = (d.flags & ALIA_SCROLL_VIEW_Y) != 0
                                 && overflows(d.measured_size.y, view_size.y);
        if (needs_vertical != vertical_on)
        {
            vertical_on = needs_vertical;
            changed = true;
        }

        bool const needs_horizontal
            = (d.flags & ALIA_SCROLL_VIEW_X) != 0
           && overflows(d.measured_size.x, view_size.x);
        if (needs_horizontal != horizontal_on)
        {
            horizontal_on = needs_horizontal;
            changed = true;
        }

        view_size = view_size_for(vertical_on, horizontal_on);
    }

    d.scrollbars_on[0] = horizontal_on;
    d.scrollbars_on[1] = vertical_on;

    alia_vec2f const content_size
        = {(std::max) (view_size.x, d.measured_size.x),
           (std::max) (view_size.y, d.measured_size.y)};

    auto* placement = arena_alloc<scroll_region_placement>(ctx->arena);
    *placement = scroll_region_placement{
        .viewport = {box.min, view_size},
        .content_size = content_size,
        .scrollbar_on = {horizontal_on, vertical_on}};

    // Content is laid out in its own coordinates. The region's geometry scope
    // maps those onto the viewport. The region reports no baseline, so the
    // one that it's given isn't for its content, which gets a baseline of its
    // own, as a row's children do.
    (void) baseline;
    if (n.base.first_child)
    {
        alia_assign_boxes(
            ctx,
            main_axis,
            n.base.first_child,
            {.min = {0.f, 0.f}, .size = content_size},
            alia_resolve_baseline(
                n.base.flags,
                content_size.y,
                d.measured_ascent,
                d.measured_descent));
    }
}

alia_layout_node_vtable scroll_region_vtable
    = {scroll_region_measure_horizontal,
       scroll_region_measure_vertical,
       scroll_region_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

struct scroll_region_scope
{
    scroll_region_layout_node* node = nullptr;
    alia_scroll_region_handle region = {};
    // distance to scroll for each press of an arrow key
    float line_size = 0.f;
    // geometry offset and clip from outside the region - The region replaces
    // them while its content is active, and `alia_scroll_region_end` restores
    // them.
    alia_vec2f saved_offset = {0.f, 0.f};
    alia_clip_state saved_clip = {};
};

static void
scroll_region_handle_key(
    alia_ui_context* ctx,
    alia_scroll_region_handle region,
    float line_size,
    alia_key_info const& key)
{
    if (key.mods != 0)
        return;
    auto scroll_by = [&](unsigned axis, float delta) {
        alia_scroll_to(
            ctx, region, axis, axis_of(*region.offset, axis) + delta);
    };
    float const page = region.info->viewport.size.y;
    if (alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_UP_ARROW, ALIA_KEY_UP_ARROW))
        scroll_by(1, -line_size);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_DOWN_ARROW, ALIA_KEY_DOWN_ARROW))
        scroll_by(1, line_size);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_LEFT_ARROW, ALIA_KEY_LEFT_ARROW))
        scroll_by(0, -line_size);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_RIGHT_ARROW, ALIA_KEY_RIGHT_ARROW))
        scroll_by(0, line_size);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_PAGE_UP, ALIA_KEY_PAGE_UP))
        scroll_by(1, -page);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_PAGE_DOWN, ALIA_KEY_PAGE_DOWN))
        scroll_by(1, page);
    else if (
        alia_key_info_matches_hid_or_logical(
            key, ALIA_HID_HOME, ALIA_KEY_HOME))
        alia_scroll_to(ctx, region, 1, 0.f);
    else if (
        alia_key_info_matches_hid_or_logical(key, ALIA_HID_END, ALIA_KEY_END))
        alia_scroll_to(ctx, region, 1, alia_scroll_max_offset(region, 1));
}

// Scroll `region` so that `target` (in the same coordinates as `viewport`) is
// visible.
static void
scroll_region_into_view(
    alia_ui_context* ctx,
    alia_scroll_region_handle region,
    alia_box const& viewport,
    alia_box const& target)
{
    for (unsigned axis = 0; axis != 2; ++axis)
    {
        float const t_min = axis_of(target.min, axis);
        float const t_max = t_min + axis_of(target.size, axis);
        float const v_min = axis_of(viewport.min, axis);
        float const v_max = v_min + axis_of(viewport.size, axis);
        float correction = 0.f;
        if (t_min < v_min)
            correction = t_min - v_min;
        else if (t_max > v_max)
            correction = t_max - v_max;
        if (correction != 0.f)
        {
            alia_scroll_to(
                ctx, region, axis, axis_of(*region.offset, axis) + correction);
        }
    }
}

// SCROLLBARS

} // namespace alia

// persistent data for a scrollbar
struct alia_scrollbar_data
{
    // position of the thumb along its travel
    float position = 0.f;
    // offset from the pointer to the start of the thumb when a drag started
    float drag_start_delta = 0.f;
    // the part (a button or a page area) whose press is repeating, if any
    uint32_t repeating_part = 0;
    // timer for repeating that press - Its ID is the ID of the part.
    alia_timer_state repeat_timer = {};
    // timer for hiding the scrollbar once it's idle - Its ID is the ID of the
    // scrollbar itself.
    alia_timer_state idle_timer = {};
    // scroll offset as of the last draw pass - Changes to this wake the
    // scrollbar.
    float last_offset = 0.f;
    // whether the scrollbar is awake (i.e., not idle)
    bool awake = false;
    // whether the scrollbar was hovered or in use as of the last draw pass
    bool engaged = false;
    // smoothers for the visibility and expansion
    alia_float_smoother visibility = {};
    alia_float_smoother expansion = {};
};

namespace alia {

// delay before a held button (or page area) starts repeating, and the interval
// between repeats
constexpr alia_nanosecond_count k_repeat_delay = 400'000'000;
constexpr alia_nanosecond_count k_repeat_interval = 50'000'000;

// the parts of a scrollbar, as element parts of its ID
enum scrollbar_part : uint32_t
{
    SCROLLBAR_THUMB = 0,
    SCROLLBAR_BUTTON_START = 1,
    SCROLLBAR_BUTTON_END = 2,
    SCROLLBAR_PAGE_START = 3,
    SCROLLBAR_PAGE_END = 4,
};

// the geometry of a scrollbar along its axis
struct scrollbar_geometry
{
    alia_box box;
    alia_box track;
    float button_length;
    float thumb_length;
    // distance that the thumb can travel
    float travel;
};

// Get the slice of `box` that runs from `start` to `start + length` along
// `axis` (relative to the start of `box`).
static alia_box
slice_box(alia_box box, unsigned axis, float start, float length)
{
    axis_of(box.min, axis) += start;
    axis_of(box.size, axis) = (std::max) (0.f, length);
    return box;
}

static scrollbar_geometry
compute_scrollbar_geometry(
    alia_ui_context* ctx,
    alia_scroll_region_info const& region,
    unsigned axis,
    alia_box const& box,
    alia_scrollbar_config const& config)
{
    scrollbar_geometry g;
    g.box = box;
    float const length = axis_of(box.size, axis);
    g.button_length
        = (std::min) (alia_px(ctx, config.button_length), length / 2);
    float const track_length = length - 2 * g.button_length;
    g.track = slice_box(box, axis, g.button_length, track_length);

    float const content = axis_of(region.content_size, axis);
    float const view = axis_of(region.viewport.size, axis);
    float thumb_length = track_length;
    if (content > 0.f)
    {
        thumb_length = (std::max) (alia_px(ctx, config.minimum_thumb_length),
                                   view * track_length / content);
    }
    g.thumb_length = (std::min) (thumb_length, track_length);
    g.travel = (std::max) (0.f, track_length - g.thumb_length);
    return g;
}

// Get the thumb position that corresponds to the scroll offset of `region`.
static float
offset_to_position(
    alia_scroll_region_handle region,
    unsigned axis,
    scrollbar_geometry const& g)
{
    float const max_offset = alia_scroll_max_offset(region, axis);
    if (max_offset <= 0.f || g.travel <= 0.f)
        return 0.f;
    return clamp_float(
        axis_of(*region.offset, axis) * g.travel / max_offset, 0.f, g.travel);
}

// Get the scroll offset that corresponds to a thumb position.
static float
position_to_offset(
    alia_scroll_region_handle region,
    unsigned axis,
    scrollbar_geometry const& g,
    float position)
{
    if (g.travel <= 0.f)
        return 0.f;
    return position * alia_scroll_max_offset(region, axis) / g.travel;
}

} // namespace alia

using namespace alia;
using namespace alia::color;

ALIA_EXTERN_C_BEGIN

float
alia_scroll_max_offset(alia_scroll_region_handle region, unsigned axis)
{
    alia_scroll_region_info const* info = region.info;
    float const content
        = axis == 0 ? info->content_size.x : info->content_size.y;
    float const view
        = axis == 0 ? info->viewport.size.x : info->viewport.size.y;
    return content > view ? content - view : 0.f;
}

alia_box
alia_scroll_gutter_box(alia_scroll_region_handle region, unsigned axis)
{
    alia_box const v = region.info->viewport;
    alia_box box;
    if (axis == 0)
    {
        box.min.x = v.min.x;
        box.min.y = v.min.y + v.size.y;
        box.size.x = v.size.x;
        box.size.y = region.info->gutter[0];
    }
    else
    {
        box.min.x = v.min.x + v.size.x;
        box.min.y = v.min.y;
        box.size.x = region.info->gutter[1];
        box.size.y = v.size.y;
    }
    return box;
}

alia_box
alia_scroll_overlay_box(
    alia_scroll_region_handle region, unsigned axis, float thickness)
{
    alia_box const v = region.info->viewport;
    float const corner
        = (region.info->scrollable & (1u << (1 - axis))) != 0
               && !region.info->native_scrollbars
            ? thickness
            : 0.f;
    alia_box box;
    if (axis == 0)
    {
        box.min.x = v.min.x;
        box.min.y = v.min.y + v.size.y - thickness;
        box.size.x = v.size.x - corner;
        box.size.y = thickness;
    }
    else
    {
        box.min.x = v.min.x + v.size.x - thickness;
        box.min.y = v.min.y;
        box.size.x = thickness;
        box.size.y = v.size.y - corner;
    }
    return box;
}

alia_scroll_region_handle
alia_scroll_region_use(alia_ui_context* ctx)
{
    // The offset is a field of its own because it's the only part of the
    // region that the user changes, so it's all that should survive
    // deactivation (and count as modified state). It starts at zero, as new
    // blocks do.
    static constexpr alia_substrate_field_type scroll_offset_field
        = ALIA_FIELD_TYPE(
            alia_vec2f,
            &alia_core_module,
            "scroll_offset",
            ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_STATE);
    alia_substrate_field_use const offset = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &scroll_offset_field, ALIA_SITE(nullptr));

    static constexpr alia_substrate_field_type scroll_region_data_field
        = ALIA_FIELD_TYPE(
            scroll_region_data,
            &alia_core_module,
            "scroll_region_data",
            ALIA_SUBSTRATE_LIFETIME_ACTIVATION
                | ALIA_SUBSTRATE_ROLE_PRESENTATION | ALIA_SUBSTRATE_USES_ID);
    alia_substrate_field_use const result = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &scroll_region_data_field, ALIA_SITE(nullptr));
    auto* data = static_cast<scroll_region_data*>(result.ptr);
    if (alia_substrate_field_is_new(result))
        new (data) scroll_region_data;

    // The region's ID is the ID of its data.
    return alia_scroll_region_handle{
        .id = alia_element_id_here(alia_ctx_kernel(ctx), result.id),
        .offset = static_cast<alia_vec2f*>(offset.ptr),
        .info = &data->info};
}

void
alia_scroll_to(
    alia_ui_context* ctx,
    alia_scroll_region_handle region,
    unsigned axis,
    float offset)
{
    ALIA_ASSERT(region.offset && region.info && axis < 2);
    axis_of(*region.offset, axis) = clamp_offset(region, axis, offset);
    if (region.info->native)
    {
        alia_native_ops const* native_ops
            = alia_ui_system_get_native_ops(alia_ctx_system(ctx));
        if (native_ops->set_scroll_offset)
        {
            native_ops->set_scroll_offset(
                native_ops->user, region.id, *region.offset);
        }
    }
}

void
alia_scroll_region_begin(
    alia_ui_context* ctx,
    alia_scroll_region_handle region,
    alia_layout_flags_t layout_flags,
    alia_scroll_region_config const* config)
{
    ALIA_ASSERT(region.offset && region.info && config);
    alia_scroll_region_info* const info = region.info;
    auto* data = reinterpret_cast<scroll_region_data*>(info);
    alia_element_id const id = region.id;

    auto& scope = stack_push<scroll_region_scope>(alia_ctx_kernel(ctx));
    scope.region = region;
    scope.line_size = alia_px(ctx, config->line_size);

    // On surfaces with native scrolling, the native layer owns the offset (and
    // handles scroll input).
    bool const native = (alia_geometry_get_surface_caps(ctx)
                         & ALIA_SURFACE_CAP_NATIVE_SCROLL)
                     != 0;
    bool const native_scrollbars = native && config->native_scrollbars;
    alia_native_ops const* native_ops
        = alia_ui_system_get_native_ops(alia_ctx_system(ctx));

    static alia_scroll_view_flags_t const scroll_axes
        = ALIA_SCROLL_VIEW_X | ALIA_SCROLL_VIEW_Y;
    data->flags = config->flags;
    if ((data->flags & scroll_axes) == 0)
        data->flags |= scroll_axes;
    data->minimum_length = alia_px(ctx, config->minimum_length);
    for (unsigned axis = 0; axis != 2; ++axis)
    {
        if (!native_scrollbars)
            data->gutter[axis] = alia_px(ctx, config->gutter);
        else if (native_ops->get_scrollbar_gutter)
            data->gutter[axis]
                = native_ops->get_scrollbar_gutter(native_ops->user, axis);
        else
            data->gutter[axis] = 0.f;
    }

    info->native = native;
    info->native_scrollbars = native_scrollbars;

    if (is_refresh_event(*ctx))
    {
        auto* node = arena_alloc<scroll_region_layout_node>(
            alia_ctx_layout(ctx)->emission.arena);
        *node = scroll_region_layout_node{
            .base
            = {.base
               = {.vtable = &scroll_region_vtable, .next_sibling = nullptr},
               .flags = layout_flags,
               .first_child = nullptr},
            .data = data};
        scope.node = node;
        alia_layout_container_activate(ctx, &node->base);
        return;
    }

    auto const& placement = *arena_alloc<scroll_region_placement>(
        *alia_layout_placement_arena(ctx));
    info->viewport = placement.viewport;
    info->content_size = placement.content_size;
    info->gutter[0] = data->gutter[0];
    info->gutter[1] = data->gutter[1];
    info->scrollable = static_cast<uint8_t>(
        (placement.scrollbar_on[0] ? 1u : 0u)
        | (placement.scrollbar_on[1] ? 2u : 0u));

    if (native)
    {
        // The native layer owns the offset, so just track it.
        alia_vec2f const offset
            = native_ops->get_scroll_offset
                ? native_ops->get_scroll_offset(native_ops->user, id)
                : alia_vec2f{0.f, 0.f};
        for (unsigned axis = 0; axis != 2; ++axis)
        {
            axis_of(*region.offset, axis)
                = clamp_offset(region, axis, axis_of(offset, axis));
        }
    }
    else
    {
        // The content might have changed size since the offset was set.
        for (unsigned axis = 0; axis != 2; ++axis)
        {
            axis_of(*region.offset, axis)
                = clamp_offset(region, axis, axis_of(*region.offset, axis));
        }

        if (get_event_category(*ctx) == ALIA_CATEGORY_OUTPUT)
        {
            alia_element_box_region(
                ctx,
                id,
                &info->viewport,
                ALIA_Z_PLANE_CONTENT,
                ALIA_REGION_SCROLL_INPUT);
        }

        if (get_event_category(*ctx) == ALIA_CATEGORY_INPUT)
        {
            alia_vec2f delta = {};
            if (alia_element_detect_scroll(ctx, id, &delta))
            {
                for (unsigned axis = 0; axis != 2; ++axis)
                {
                    if (!can_scroll(region, axis))
                        continue;
                    alia_scroll_to(
                        ctx,
                        region,
                        axis,
                        axis_of(*region.offset, axis)
                            + alia_px(ctx, axis_of(delta, axis))
                                  * config->scroll_sensitivity);
                }
            }

            alia_element_focus_on_click(ctx, id);
            alia_key_info key = {};
            if (alia_element_detect_key_press(ctx, id, &key))
                scroll_region_handle_key(ctx, region, scope.line_size, key);
        }
    }

    // Open the content's coordinate frame. The viewport becomes the clip, and
    // local coordinates are shifted so that `(0, 0)` is the top-left corner of
    // the content, scrolled by the offset. This doesn't go through the public
    // clip and translation scopes, since the SCROLL scope does both itself
    // (and when the region scrolls natively, the native layer applies the
    // offset).
    alia_geometry_context& g = *alia_ctx_geometry(ctx);
    scope.saved_offset = g.offset;
    scope.saved_clip = g.clip;
    set_clip_box(ctx, alia_box_translate(info->viewport, g.offset));
    if (alia_display_list_builder* builder = builder_of(ctx))
    {
        uint8_t const scrollable_axes
            = ((data->flags & ALIA_SCROLL_VIEW_X) ? 1u : 0u)
            | ((data->flags & ALIA_SCROLL_VIEW_Y) ? 2u : 0u);
        builder_push_scroll(
            *builder,
            g.offset,
            id,
            info->viewport,
            info->content_size,
            *region.offset,
            scrollable_axes,
            native,
            native_scrollbars ? config->native_scrollbars : nullptr);
    }
    g.offset += info->viewport.min - *region.offset;
}

void
alia_scroll_region_end(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        auto scope = stack_pop<scroll_region_scope>(alia_ctx_kernel(ctx));
        if (scope.node)
            alia_layout_container_deactivate(ctx, &scope.node->base);
        return;
    }

    auto scope = stack_pop<scroll_region_scope>(alia_ctx_kernel(ctx));
    if (alia_display_list_builder* builder = builder_of(ctx))
        builder_pop(*builder);
    alia_geometry_context& g = *alia_ctx_geometry(ctx);
    g.offset = scope.saved_offset;
    g.clip = scope.saved_clip;

    alia_scroll_region_handle const region = scope.region;
    if (get_event_type(*ctx) == ALIA_EVENT_SCROLL_INTO_VIEW)
    {
        auto const& e = as_scroll_into_view_event(*ctx);
        if (e.acknowledged)
        {
            alia_box const viewport = alia_box_translate(
                region.info->viewport, alia_ctx_geometry(ctx)->offset);
            scroll_region_into_view(ctx, region, viewport, e.region);
        }
    }
    else if (
        !region.info->native
        && get_event_category(*ctx) == ALIA_CATEGORY_INPUT)
    {
        // Keys that nothing else handled scroll the innermost region.
        alia_key_info key = {};
        if (alia_input_detect_key_press(ctx, &key))
            scroll_region_handle_key(ctx, region, scope.line_size, key);
    }
}

alia_scrollbar_handle
alia_scrollbar_use(alia_ui_context* ctx)
{
    static constexpr alia_substrate_field_type scrollbar_data_field
        = ALIA_FIELD_TYPE(
            alia_scrollbar_data,
            &alia_core_module,
            "scrollbar_data",
            ALIA_SUBSTRATE_LIFETIME_ACTIVATION
                | ALIA_SUBSTRATE_ROLE_PRESENTATION | ALIA_SUBSTRATE_USES_ID);
    alia_substrate_field_use const result = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &scrollbar_data_field, ALIA_SITE(nullptr));
    auto* data = static_cast<alia_scrollbar_data*>(result.ptr);
    if (alia_substrate_field_is_new(result))
        new (data) alia_scrollbar_data;

    // The scrollbar's ID is the ID of its data.
    return alia_scrollbar_handle{.id = result.id, .data = data};
}

bool
alia_scrollbar_do(
    alia_ui_context* ctx,
    alia_scrollbar_handle scrollbar,
    alia_scroll_region_handle region,
    unsigned axis,
    alia_box box,
    alia_scrollbar_config const* config,
    alia_scrollbar* out)
{
    ALIA_ASSERT(
        scrollbar.data && region.offset && region.info && config && out
        && axis < 2);
    alia_scrollbar_data* const data = scrollbar.data;

    alia_element_id const id
        = alia_element_id_here(alia_ctx_kernel(ctx), scrollbar.id);
    auto part_id = [&](scrollbar_part part) {
        return alia_element_id_with_part(id, part);
    };

    if (is_refresh_event(*ctx))
        return false;
    if (!can_scroll(region, axis) || region.info->native_scrollbars)
        return false;

    scrollbar_geometry const g
        = compute_scrollbar_geometry(ctx, *region.info, axis, box, *config);

    // Keep the thumb in sync with the offset (which other things can change),
    // except while it's being dragged, when it follows the pointer instead.
    alia_element_id const thumb_id = part_id(SCROLLBAR_THUMB);
    if (!alia_element_is_drag_in_progress(ctx, thumb_id, ALIA_BUTTON_LEFT))
        data->position = offset_to_position(region, axis, g);

    float const track_start = axis_of(g.track.min, axis);
    float const track_length = axis_of(g.track.size, axis);
    alia_box const thumb
        = slice_box(g.track, axis, data->position, g.thumb_length);
    float const thumb_end = data->position + g.thumb_length;
    alia_box const pages[2]
        = {slice_box(g.track, axis, 0.f, data->position),
           slice_box(g.track, axis, thumb_end, track_length - thumb_end)};
    float const length = axis_of(box.size, axis);
    alia_box const buttons[2]
        = {slice_box(box, axis, 0.f, g.button_length),
           slice_box(box, axis, length - g.button_length, g.button_length)};
    alia_element_id const button_ids[2]
        = {part_id(SCROLLBAR_BUTTON_START), part_id(SCROLLBAR_BUTTON_END)};
    alia_element_id const page_ids[2]
        = {part_id(SCROLLBAR_PAGE_START), part_id(SCROLLBAR_PAGE_END)};

    // Pressing a button or a page area scrolls one step (a line or a page) in
    // its direction. Holding it repeats the step, but only while the pointer
    // is over it. (So paging stops once the thumb reaches the pointer.)
    auto step = [&](uint32_t part) {
        bool const button
            = part == SCROLLBAR_BUTTON_START || part == SCROLLBAR_BUTTON_END;
        bool const toward_start
            = part == SCROLLBAR_BUTTON_START || part == SCROLLBAR_PAGE_START;
        float const distance
            = button ? alia_px(ctx, config->line_size)
                     : axis_of(region.info->viewport.size, axis);
        alia_scroll_to(
            ctx,
            region,
            axis,
            axis_of(*region.offset, axis)
                + (toward_start ? -distance : distance));
    };
    alia_element_id const repeating
        = part_id(static_cast<scrollbar_part>(data->repeating_part));
    if (alia_timer_handle_event(
            alia_ctx_kernel(ctx), &data->repeat_timer, repeating))
    {
        if (alia_element_has_capture(ctx, repeating))
        {
            if (alia_element_is_click_in_progress(
                    ctx, repeating, ALIA_BUTTON_LEFT))
            {
                step(data->repeating_part);
            }
            alia_timer_start(
                alia_ctx_kernel(ctx),
                &data->repeat_timer,
                repeating,
                k_repeat_interval);
        }
    }
    // The idle timer runs while the scrollbar is awake but not engaged. It
    // only makes sure that there's an output pass when it's time for the
    // scrollbar to go to sleep. That pass checks the time itself, since the
    // scrollbar can miss the event (e.g., if the content didn't overflow or
    // the app wasn't showing the scrollbar when it fired). (Handling the event
    // sets the timer's fire time to 0, which is also in the past.)
    if (alia_timer_handle_event(alia_ctx_kernel(ctx), &data->idle_timer, id))
        alia_timing_request_animation_refresh(alia_ctx_kernel(ctx));

    if (get_event_category(*ctx) == ALIA_CATEGORY_INPUT)
    {
        for (int i = 0; i != 2; ++i)
        {
            for (alia_element_id const part : {button_ids[i], page_ids[i]})
            {
                if (alia_element_detect_mouse_press(
                        ctx, part, ALIA_BUTTON_LEFT))
                {
                    step(part.part);
                    data->repeating_part = part.part;
                    alia_timer_start(
                        alia_ctx_kernel(ctx),
                        &data->repeat_timer,
                        part,
                        k_repeat_delay);
                }
            }
        }

        if (alia_element_detect_mouse_press(ctx, thumb_id, ALIA_BUTTON_LEFT))
        {
            float const pointer
                = axis_of(alia_input_pointer_position(ctx), axis);
            data->drag_start_delta = axis_of(thumb.min, axis) - pointer;
        }
        if (alia_element_detect_drag(ctx, thumb_id, ALIA_BUTTON_LEFT))
        {
            float const pointer
                = axis_of(alia_input_pointer_position(ctx), axis);
            data->position = clamp_float(
                pointer + data->drag_start_delta - track_start, 0.f, g.travel);
            alia_scroll_to(
                ctx,
                region,
                axis,
                position_to_offset(region, axis, g, data->position));
        }
    }

    if (get_event_category(*ctx) != ALIA_CATEGORY_OUTPUT)
        return false;

    bool const has_buttons = g.button_length > 0.f;

    // The thumb stays active for as long as it's being dragged, even if the
    // pointer strays off of it.
    alia_interaction_status_t const thumb_status
        = alia_element_get_interaction_status(
            ctx,
            thumb_id,
            alia_element_is_drag_in_progress(ctx, thumb_id, ALIA_BUTTON_LEFT)
                ? ALIA_INTERACTION_STATUS_ACTIVE
                : 0);
    alia_interaction_status_t button_status[2] = {0, 0};
    if (has_buttons)
    {
        for (int i = 0; i != 2; ++i)
        {
            button_status[i]
                = alia_element_get_interaction_status(ctx, button_ids[i], 0);
        }
    }
    alia_interaction_status_t parts
        = thumb_status | button_status[0] | button_status[1];
    for (int i = 0; i != 2; ++i)
        parts |= alia_element_get_interaction_status(ctx, page_ids[i], 0);
    alia_interaction_status_t const status
        = (parts & ALIA_INTERACTION_STATUS_ACTIVE) != 0
            ? ALIA_INTERACTION_STATUS_ACTIVE
        : (parts & ALIA_INTERACTION_STATUS_HOVERED) != 0
            ? ALIA_INTERACTION_STATUS_HOVERED
            : 0;

    // Only scrolling wakes the scrollbar. Once it's awake, it stays awake
    // while it's engaged (hovered or in use) and for the idle delay after the
    // last time that it scrolled or was engaged.
    bool const engaged = status != 0;
    if (config->auto_hide)
    {
        float const offset = axis_of(*region.offset, axis);
        if (offset != data->last_offset)
        {
            data->last_offset = offset;
            data->awake = true;
            alia_timer_start(
                alia_ctx_kernel(ctx),
                &data->idle_timer,
                id,
                config->idle_delay);
        }
        if (engaged)
        {
            data->awake = true;
        }
        else if (data->engaged)
        {
            alia_timer_start(
                alia_ctx_kernel(ctx),
                &data->idle_timer,
                id,
                config->idle_delay);
        }
        else if (
            data->awake
            && alia_timing_tick_count(alia_ctx_kernel(ctx))
                   >= data->idle_timer.expected_fire_time)
        {
            data->awake = false;
        }
    }
    data->engaged = engaged;

    // A scrollbar that hides while idle can only be used while it's awake.
    // While it's asleep, it has no regions, so input passes through it to
    // whatever is underneath (and hovering it can't wake it).
    if (!config->auto_hide || data->awake)
    {
        // Overlay scrollbars go in the accent plane so that they're above
        // the content that they cover (for input as well as drawing).
        alia_z_index const plane
            = config->overlay ? ALIA_Z_PLANE_ACCENT : ALIA_Z_PLANE_BACKGROUND;
        alia_element_box_region(
            ctx,
            thumb_id,
            &thumb,
            plane,
            ALIA_REGION_MOUSE | ALIA_REGION_TOUCH_DRAG);
        for (int i = 0; i != 2; ++i)
        {
            alia_element_box_region(
                ctx, page_ids[i], &pages[i], plane, ALIA_REGION_MOUSE);
            if (has_buttons)
            {
                alia_element_box_region(
                    ctx, button_ids[i], &buttons[i], plane, ALIA_REGION_MOUSE);
            }
        }
    }

    if (!alia_is_draw_pass(ctx))
        return false;

    float const visibility
        = config->auto_hide
            ? alia_smooth_float(
                  alia_ctx_kernel(ctx),
                  &data->visibility,
                  data->awake ? 1.f : 0.f,
                  &config->transition)
            : 1.f;
    float const expansion = alia_smooth_float(
        alia_ctx_kernel(ctx),
        &data->expansion,
        engaged ? 1.f : 0.f,
        &config->transition);

    *out = alia_scrollbar{
        .id = id.instance,
        .axis = static_cast<uint8_t>(axis),
        .overlay = config->overlay,
        .box = box,
        .track = g.track,
        .thumb = thumb,
        .buttons = {buttons[0], buttons[1]},
        .status = status,
        .thumb_status = thumb_status,
        .button_status = {button_status[0], button_status[1]},
        .visibility = visibility,
        .expansion = expansion};
    return true;
}

void
alia_scrollbar_paint(
    alia_ui_context* ctx,
    alia_scrollbar const* scrollbar,
    alia_scrollbar_resolved_style const* style)
{
    ALIA_ASSERT(scrollbar && style);
    if (scrollbar->visibility <= 0.f)
        return;

    // Resolve `color` for `status`, faded by the scrollbar's visibility.
    auto resolve = [&](alia_resolved_responsive_color const& color,
                       alia_interaction_status_t status) {
        alia_srgba8 c = alia_resolved_responsive_color_pick(&color, status);
        c.a = static_cast<uint8_t>(c.a * scrollbar->visibility + 0.5f);
        return c;
    };

    // Within its plane, the parts are drawn in order: the track, the thumb,
    // the buttons and then their arrows.
    alia_z_index const z = alia_z(
        ctx,
        scrollbar->overlay ? ALIA_Z_PLANE_ACCENT : ALIA_Z_PLANE_BACKGROUND);
    alia_instance_id const id = scrollbar->id;

    alia_srgba8 const track = resolve(style->track, scrollbar->status);
    if (track.a != 0)
        alia_draw_rounded_box(ctx, {id, 0}, z, scrollbar->box, track, 0.f);

    // The visible thumb is inset within its box. The inset shrinks as the
    // scrollbar expands, which widens the thumb.
    float const inset = alia_px(
        ctx,
        style->thumb_inset
            + (style->thumb_hover_inset - style->thumb_inset)
                  * scrollbar->expansion);
    alia_box thumb = scrollbar->thumb;
    thumb.min.x += inset;
    thumb.min.y += inset;
    thumb.size.x = (std::max) (0.f, thumb.size.x - 2 * inset);
    thumb.size.y = (std::max) (0.f, thumb.size.y - 2 * inset);
    float const breadth = axis_of(thumb.size, 1 - scrollbar->axis);
    alia_draw_rounded_box(
        ctx,
        {id, 1},
        z,
        thumb,
        resolve(style->thumb, scrollbar->thumb_status),
        style->thumb_corner_radius_fraction * breadth);

    alia_box const* buttons = scrollbar->buttons;
    if (buttons[0].size.x <= 0.f || buttons[0].size.y <= 0.f)
        return;
    // The arrows point away from the track.
    float const rotations[2][2] = {{270.f, 90.f}, {0.f, 180.f}};
    for (uint32_t i = 0; i != 2; ++i)
    {
        alia_interaction_status_t const status = scrollbar->button_status[i];
        alia_draw_rounded_box(
            ctx,
            {id, 2 + i},
            z,
            buttons[i],
            resolve(style->button, status),
            0.f);
        alia_draw_equilateral_triangle(
            ctx,
            {id, 4 + i},
            z,
            buttons[i],
            resolve(style->arrow, status),
            rotations[scrollbar->axis][i],
            alia_shape_style_solid());
    }
}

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

    out->native_scrollbars = true;
    out->overlay = false;
    out->auto_hide = false;

    // The track blends into the surface, and the thumb stands out from it a
    // little more as it's hovered and used.
    out->track = emit_responsive(emitter, {.rest = sample(surface)});
    out->thumb = emit_responsive(
        emitter,
        {.rest = sample(surface) | strengthen(0.25f),
         .hovered = color_program_expr{} | strengthen(0.1f),
         .active = color_program_expr{} | strengthen(0.2f)});
    out->button = emit_responsive(
        emitter,
        {.rest = sample(surface) | strengthen(0.05f),
         .hovered = color_program_expr{} | strengthen(0.05f),
         .active = color_program_expr{} | strengthen(0.1f)});
    out->arrow = emit_responsive(
        emitter,
        {.rest = sample(surface) | strengthen(0.3f),
         .hovered = color_program_expr{} | strengthen(0.1f),
         .active = color_program_expr{} | strengthen(0.2f)});

    out->thickness = 12.f * s.scale;
    out->thumb_inset = 3.f * s.scale;
    out->thumb_hover_inset = 2.f * s.scale;
    out->thumb_corner_radius_fraction = 0.5f * s.roundness;
    out->button_length = 0.f;
    out->minimum_thumb_length = 20.f * s.scale;
    out->line_size = 72.f * s.scale;
    out->scroll_sensitivity = 1.f;

    out->idle_delay = 1'000'000'000;
    out->transition = {alia_default_curve, 150'000'000};

    out->steps = alia_color_program_emitter_steps(emitter);
}

void
alia_scrollbar_style_resolve(
    alia_scrollbar_resolved_style* out,
    alia_scrollbar_style const* style,
    alia_palette const* palette,
    float const* vars)
{
    ALIA_ASSERT(out && style);
    auto resolve = [&](alia_responsive_color_program const& color) {
        return alia_responsive_color_program_resolve_states(
            palette, vars, style->steps, &color);
    };
    out->native_scrollbars = style->native_scrollbars;
    out->overlay = style->overlay;
    out->auto_hide = style->auto_hide;
    out->track = resolve(style->track);
    out->thumb = resolve(style->thumb);
    out->button = resolve(style->button);
    out->arrow = resolve(style->arrow);
    out->thickness = style->thickness;
    out->thumb_inset = style->thumb_inset;
    out->thumb_hover_inset = style->thumb_hover_inset;
    out->thumb_corner_radius_fraction = style->thumb_corner_radius_fraction;
    out->button_length = style->button_length;
    out->minimum_thumb_length = style->minimum_thumb_length;
    out->line_size = style->line_size;
    out->scroll_sensitivity = style->scroll_sensitivity;
    out->idle_delay = style->idle_delay;
    out->transition = style->transition;
}

// The standard scroll view is a scroll region with a scrollbar style (normally
// the active one) applied to it and to its scrollbars, which go in the
// region's gutters.

namespace {

struct scroll_view_scope
{
    alia_scroll_view_handle view = {};
    alia_scrollbar_resolved_style const* style = nullptr;
};

} // namespace

alia_scroll_view_handle
alia_scroll_view_use(alia_ui_context* ctx)
{
    // (These use fields in the order that they're written.)
    alia_scroll_view_handle view;
    view.region = alia_scroll_region_use(ctx);
    for (alia_scrollbar_handle& scrollbar : view.scrollbars)
        scrollbar = alia_scrollbar_use(ctx);
    return view;
}

void
alia_scroll_view_begin(
    alia_ui_context* ctx,
    alia_scroll_view_handle view,
    alia_layout_flags_t layout_flags,
    alia_scroll_view_flags_t flags,
    alia_scrollbar_resolved_style const* style)
{
    if (!style)
        style = alia_scrollbar_style_resolved_active(ctx);

    // If the style leaves scrollbars to the native layer (and the region
    // scrolls natively), they get the rest colors that drawn ones would have.
    alia_scrollbar_colors native_scrollbars = {};
    bool const use_native_scrollbars
        = style->native_scrollbars
       && (alia_geometry_get_surface_caps(ctx)
           & ALIA_SURFACE_CAP_NATIVE_SCROLL)
              != 0;
    if (use_native_scrollbars)
    {
        native_scrollbars.thumb = style->thumb.rest;
        native_scrollbars.track = style->track.rest;
    }

    alia_scroll_region_config const config = {
        .flags = flags,
        .gutter = style->overlay ? 0.f : style->thickness,
        .minimum_length = style->minimum_thumb_length,
        .line_size = style->line_size,
        .scroll_sensitivity = style->scroll_sensitivity,
        .native_scrollbars
        = use_native_scrollbars ? &native_scrollbars : nullptr,
    };
    alia_scroll_region_begin(ctx, view.region, layout_flags, &config);
    auto& scope = stack_push<scroll_view_scope>(alia_ctx_kernel(ctx));
    scope.view = view;
    scope.style = style;
}

void
alia_scroll_view_end(alia_ui_context* ctx)
{
    auto const scope = stack_pop<scroll_view_scope>(alia_ctx_kernel(ctx));
    alia_scroll_region_handle const region = scope.view.region;
    alia_scrollbar_resolved_style const* style = scope.style;
    alia_scroll_region_end(ctx);

    alia_scrollbar_config const config = {
        .button_length = style->button_length,
        .minimum_thumb_length = style->minimum_thumb_length,
        .line_size = style->line_size,
        .overlay = style->overlay,
        .auto_hide = style->auto_hide,
        .idle_delay = style->idle_delay,
        .transition = style->transition,
    };
    float const thickness = alia_px(ctx, style->thickness);
    for (unsigned axis = 0; axis != 2; ++axis)
    {
        alia_box const box
            = style->overlay ? alia_scroll_overlay_box(region, axis, thickness)
                             : alia_scroll_gutter_box(region, axis);
        alia_scrollbar scrollbar;
        if (alia_scrollbar_do(
                ctx,
                scope.view.scrollbars[axis],
                region,
                axis,
                box,
                &config,
                &scrollbar))
        {
            alia_scrollbar_paint(ctx, &scrollbar, style);
        }
    }
}

ALIA_EXTERN_C_END
