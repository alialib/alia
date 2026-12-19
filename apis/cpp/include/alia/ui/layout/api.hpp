#pragma once

#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/ui/layout/container_options.hpp>
#include <alia/ui/layout/options.hpp>

#include <optional>
#include <utility>

namespace alia {

// INTERNAL UTILITIES

namespace impl {

template<class Options, class Content>
void
consume_reported_box(ui_context ctx, Options const& options, Content&& content)
{
    if (options.has_report_box() && !is_refresh_event(ctx))
        *options.box = alia_layout_consume_box(ctx);
    std::forward<Content>(content)();
}

template<class Begin, class End, class Content>
void
gapped_layout_container(
    ui_context ctx,
    Begin&& begin,
    End&& end,
    container_options const& options,
    layout_flag_set flags,
    Content&& content)
{
    std::forward<Begin>(begin)(
        ctx, container_begin_flags(flags, options), options.gap);
    consume_reported_box(ctx, options, std::forward<Content>(content));
    std::forward<End>(end)(ctx);
}

template<class Begin, class End, class Content>
void
flow_layout_container(
    ui_context ctx,
    Begin&& begin,
    End&& end,
    container_options const& options,
    layout_flag_set flags,
    Content&& content)
{
    std::forward<Begin>(begin)(
        ctx,
        container_begin_flags(flags, options),
        options.gap,
        options.line_gap,
        options.minimum_line_height);
    consume_reported_box(ctx, options, std::forward<Content>(content));
    std::forward<End>(end)(ctx);
}

template<class Begin, class End, class Content>
void
simple_layout_container(
    ui_context ctx,
    Begin&& begin,
    End&& end,
    container_options const& options,
    layout_flag_set flags,
    Content&& content)
{
    std::forward<Begin>(begin)(ctx, container_begin_flags(flags, options));
    consume_reported_box(ctx, options, std::forward<Content>(content));
    std::forward<End>(end)(ctx);
}

} // namespace impl

// ROW

template<
    container_like Container = container_options,
    layout_like Layout = layout_options,
    class Content>
void
row(ui_context ctx, Container container, Layout layout, Content&& content)
{
    apply_layout(ctx, layout, [&](layout_flag_set flags) {
        impl::gapped_layout_container(
            ctx,
            alia_layout_row_begin,
            alia_layout_row_end,
            as_container_options(container),
            flags,
            std::forward<Content>(content));
    });
}

template<layout_like Layout, class Content>
    requires(!container_like<Layout>)
void
row(ui_context ctx, Layout layout, Content&& content)
{
    row(ctx, default_container, layout, std::forward<Content>(content));
}

template<container_like Container, class Content>
    requires(!layout_like<Container>)
void
row(ui_context ctx, Container container, Content&& content)
{
    row(ctx, container, default_layout, std::forward<Content>(content));
}

template<class Content>
void
row(ui_context ctx, Content&& content)
{
    row(ctx,
        default_container,
        default_layout,
        std::forward<Content>(content));
}

// COLUMN

template<
    container_like Container = container_options,
    layout_like Layout = layout_options,
    class Content>
void
column(ui_context ctx, Container container, Layout layout, Content&& content)
{
    apply_layout(ctx, layout, [&](layout_flag_set flags) {
        impl::gapped_layout_container(
            ctx,
            alia_layout_column_begin,
            alia_layout_column_end,
            as_container_options(container),
            flags,
            std::forward<Content>(content));
    });
}

template<layout_like Layout, class Content>
    requires(!container_like<Layout>)
void
column(ui_context ctx, Layout layout, Content&& content)
{
    column(ctx, default_container, layout, std::forward<Content>(content));
}

template<container_like Container, class Content>
    requires(!layout_like<Container>)
void
column(ui_context ctx, Container container, Content&& content)
{
    column(ctx, container, default_layout, std::forward<Content>(content));
}

template<class Content>
void
column(ui_context ctx, Content&& content)
{
    column(
        ctx,
        default_container,
        default_layout,
        std::forward<Content>(content));
}

// ZSTACK

template<
    container_like Container = container_options,
    layout_like Layout = layout_options,
    class Content>
void
zstack(ui_context ctx, Container container, Layout layout, Content&& content)
{
    apply_layout(ctx, layout, [&](layout_flag_set flags) {
        impl::simple_layout_container(
            ctx,
            alia_layout_zstack_begin,
            alia_layout_zstack_end,
            as_container_options(container),
            flags,
            std::forward<Content>(content));
    });
}

template<layout_like Layout, class Content>
    requires(!container_like<Layout>)
void
zstack(ui_context ctx, Layout layout, Content&& content)
{
    zstack(ctx, default_container, layout, std::forward<Content>(content));
}

template<container_like Container, class Content>
    requires(!layout_like<Container>)
void
zstack(ui_context ctx, Container container, Content&& content)
{
    zstack(ctx, container, default_layout, std::forward<Content>(content));
}

template<class Content>
void
zstack(ui_context ctx, Content&& content)
{
    zstack(
        ctx,
        default_container,
        default_layout,
        std::forward<Content>(content));
}

// FLOW

// Emit a flow. Along with the usual options, `container` can include
// `padding(...)` and `report_boxes(...)`.
//
// If the flow is nested in another flow, its content joins the outer flow's
// lines. It then has a separate box, with its own padding, on each line that
// its content is on. (See `alia_layout_flow_begin`.)
template<
    flow_container_like Container = flow_container_options,
    layout_like Layout = layout_options,
    class Content>
void
flow(ui_context ctx, Container container, Layout layout, Content&& content)
{
    apply_layout(ctx, layout, [&](layout_flag_set flags) {
        flow_container_options const options(container);
        // Flows report a list of boxes. Use `report_boxes` instead.
        ALIA_ASSERT(!options.has_report_box());
        alia_layout_flags_t begin_flags
            = container_begin_flags(flags, options);
        if (options.has_report_boxes())
            begin_flags |= ALIA_REPORT_BOX;
        alia_layout_flow_begin(
            ctx,
            begin_flags,
            options.padding,
            options.gap,
            options.line_gap,
            options.minimum_line_height);
        if (options.has_report_boxes() && !is_refresh_event(ctx))
            *options.boxes = alia_layout_consume_box_array(ctx);
        std::forward<Content>(content)();
        alia_layout_flow_end(ctx);
    });
}

template<layout_like Layout, class Content>
    requires(!flow_container_like<Layout>)
void
flow(ui_context ctx, Layout layout, Content&& content)
{
    flow(ctx, default_container, layout, std::forward<Content>(content));
}

template<flow_container_like Container, class Content>
    requires(!layout_like<Container>)
void
flow(ui_context ctx, Container container, Content&& content)
{
    flow(ctx, container, default_layout, std::forward<Content>(content));
}

template<class Content>
void
flow(ui_context ctx, Content&& content)
{
    flow(
        ctx,
        default_container,
        default_layout,
        std::forward<Content>(content));
}

// BLOCK FLOW

template<
    container_like Container = container_options,
    layout_like Layout = layout_options,
    class Content>
void
block_flow(
    ui_context ctx, Container container, Layout layout, Content&& content)
{
    apply_layout(ctx, layout, [&](layout_flag_set flags) {
        impl::flow_layout_container(
            ctx,
            alia_layout_block_flow_begin,
            alia_layout_block_flow_end,
            as_container_options(container),
            flags,
            std::forward<Content>(content));
    });
}

template<layout_like Layout, class Content>
    requires(!container_like<Layout>)
void
block_flow(ui_context ctx, Layout layout, Content&& content)
{
    block_flow(ctx, default_container, layout, std::forward<Content>(content));
}

template<container_like Container, class Content>
    requires(!layout_like<Container>)
void
block_flow(ui_context ctx, Container container, Content&& content)
{
    block_flow(ctx, container, default_layout, std::forward<Content>(content));
}

template<class Content>
void
block_flow(ui_context ctx, Content&& content)
{
    block_flow(
        ctx,
        default_container,
        default_layout,
        std::forward<Content>(content));
}

// GRID

template<
    grid_container_like Container = grid_options,
    layout_like Layout = layout_options,
    class Content>
void
grid(ui_context ctx, Container container, Layout layout, Content&& content)
{
    grid_options const options = as_grid_options(container);
    apply_layout(ctx, layout, [&](layout_flag_set flags) {
        alia_layout_grid_handle handle
            = alia_layout_grid_begin(ctx, grid_begin_flags(flags, options));
        impl::consume_reported_box(
            ctx, options, [&] { std::forward<Content>(content)(handle); });
        alia_layout_grid_end(ctx);
    });
}

template<layout_like Layout, class Content>
    requires(!grid_container_like<Layout>)
void
grid(ui_context ctx, Layout layout, Content&& content)
{
    grid(ctx, default_grid, layout, std::forward<Content>(content));
}

template<grid_container_like Container, class Content>
    requires(!layout_like<Container>)
void
grid(ui_context ctx, Container container, Content&& content)
{
    grid(ctx, container, default_layout, std::forward<Content>(content));
}

template<class Content>
void
grid(ui_context ctx, Content&& content)
{
    grid(ctx, default_grid, default_layout, std::forward<Content>(content));
}

template<
    grid_row_container_like Container = grid_row_options,
    layout_like Layout = layout_options,
    class Content>
void
grid_row(
    ui_context ctx,
    alia_layout_grid_handle grid,
    Container container,
    Layout layout,
    Content&& content)
{
    grid_row_options const options = as_grid_row_options(container);
    apply_layout(ctx, layout, [&](layout_flag_set flags) {
        alia_layout_grid_row_begin(
            ctx, grid, grid_row_begin_flags(flags, options));
        impl::consume_reported_box(
            ctx, options, [&] { std::forward<Content>(content)(); });
        alia_layout_grid_row_end(ctx);
    });
}

template<layout_like Layout, class Content>
    requires(!grid_row_container_like<Layout>)
void
grid_row(
    ui_context ctx,
    alia_layout_grid_handle grid,
    Layout layout,
    Content&& content)
{
    grid_row(
        ctx, grid, default_grid_row, layout, std::forward<Content>(content));
}

template<grid_row_container_like Container, class Content>
    requires(!layout_like<Container>)
void
grid_row(
    ui_context ctx,
    alia_layout_grid_handle grid,
    Container container,
    Content&& content)
{
    grid_row(
        ctx, grid, container, default_layout, std::forward<Content>(content));
}

template<class Content>
void
grid_row(ui_context ctx, alia_layout_grid_handle grid, Content&& content)
{
    grid_row(
        ctx,
        grid,
        default_grid_row,
        default_layout,
        std::forward<Content>(content));
}

// SIMPLE WRAPPERS - Note that these can usually be invoked implicitly via
// layout options on the wrapper node.

template<class Content>
void
alignment_override(ui_context ctx, layout_flag_set flags, Content&& content)
{
    alia_layout_alignment_override_begin(ctx, raw_code(flags));
    std::forward<Content>(content)();
    alia_layout_alignment_override_end(ctx);
}

template<class Content>
void
growth_override(ui_context ctx, float growth, Content&& content)
{
    alia_layout_growth_override_begin(ctx, growth);
    std::forward<Content>(content)();
    alia_layout_growth_override_end(ctx);
}

template<class Content>
void
inset(ui_context ctx, alia_edge_offsets offsets, Content&& content)
{
    alia_layout_inset_begin(ctx, offsets, 0);
    std::forward<Content>(content)();
    alia_layout_inset_end(ctx);
}

template<class Content>
void
inset(
    ui_context ctx,
    alia_edge_offsets offsets,
    layout_flag_set flags,
    Content&& content)
{
    alia_layout_inset_begin(ctx, offsets, raw_code(flags));
    std::forward<Content>(content)();
    alia_layout_inset_end(ctx);
}

// Emit an inset whose offsets come from `padding(...)`. Use `report_box(...)`
// to get its box (e.g., to draw a background behind `content`).
template<inset_container_like Container, layout_like Layout, class Content>
void
inset(ui_context ctx, Container container, Layout layout, Content&& content)
{
    apply_layout(ctx, layout, [&](layout_flag_set flags) {
        alia_layout_flags_t begin_flags = raw_code(flags);
        if (container.box)
            begin_flags |= ALIA_REPORT_BOX;
        alia_layout_inset_begin(ctx, container.padding, begin_flags);
        if (container.box && !is_refresh_event(ctx))
            *container.box = alia_layout_consume_box(ctx);
        std::forward<Content>(content)();
        alia_layout_inset_end(ctx);
    });
}

template<inset_container_like Container, class Content>
void
inset(ui_context ctx, Container container, Content&& content)
{
    inset(ctx, container, default_layout, std::forward<Content>(content));
}

template<class Content>
void
min_size_constraint(ui_context ctx, alia_vec2f min_size, Content&& content)
{
    alia_layout_min_size_begin(ctx, min_size);
    std::forward<Content>(content)();
    alia_layout_min_size_end(ctx);
}

// Floor the child's size using (length, breadth) relative to the parent's
// main/cross axes.
template<class Content>
void
min_axis_size_constraint(ui_context ctx, alia_vec2f min_lb, Content&& content)
{
    alia_layout_min_axis_size_begin(ctx, min_lb);
    std::forward<Content>(content)();
    alia_layout_min_axis_size_end(ctx);
}

// CLAMPED

// Cap the child's assigned size and align leftover space (default CENTER).
// A `max_size` component `<= 0` means no cap on that axis.
template<layout_like Layout = layout_options, class Content>
void
clamped(ui_context ctx, alia_vec2f max_size, Layout layout, Content&& content)
{
    apply_layout(ctx, layout, [&](layout_flag_set flags) {
        flags = add_default_alignment(flags, CENTER_X, CENTER_Y);
        alia_layout_clamped_begin(ctx, max_size, raw_code(flags));
        std::forward<Content>(content)();
        alia_layout_clamped_end(ctx);
    });
}

template<class Content>
void
clamped(ui_context ctx, alia_vec2f max_size, Content&& content)
{
    clamped(ctx, max_size, default_layout, std::forward<Content>(content));
}

// Invoke a width-only clampoed layout..
template<layout_like Layout = layout_options, class Content>
void
clamped(ui_context ctx, float max_width, Layout layout, Content&& content)
{
    clamped(
        ctx,
        alia_vec2f{max_width, 0.f},
        layout,
        std::forward<Content>(content));
}

template<class Content>
void
clamped(ui_context ctx, float max_width, Content&& content)
{
    clamped(ctx, max_width, default_layout, std::forward<Content>(content));
}

// LEAF

// Emit a leaf for custom content (sized and placed according to `layout`).
// On refresh passes, return nothing. On other passes, return the leaf's box,
// which the caller is free to draw in or hit test against.
template<layout_like Layout = layout_options>
std::optional<alia_box>
leaf(ui_context ctx, Layout layout = {})
{
    alia_vec2f const size = layout_content_size(layout);
    std::optional<alia_box> result;
    apply_layout(
        ctx, without_size(std::move(layout)), [&](layout_flag_set flags) {
            alia_box box;
            if (alia_layout_leaf(
                    ctx,
                    alia_layout_content_metrics_make(size),
                    raw_code(flags),
                    &box))
            {
                result = box;
            }
        });
    return result;
}

// SPACER

// Emit an empty leaf that reserves space.
// While the spacer always takes up a slot in its container, its size is 0x0 by
// default. Like all widgets, it can be explicitly sized using `width`/`height`
// (for sizing along X/Y axes) or `length`/`breadth` (for sizing relative to
// the parent container's axes). By default, it is FLUSH.
template<layout_like Layout = layout_options>
void
spacer(ui_context ctx, Layout layout = {})
{
    alia_vec2f const size = layout_content_size(layout);
    apply_layout(
        ctx, without_size(std::move(layout)), [&](layout_flag_set flags) {
            flags = add_default_flush(flags);
            alia_box unused;
            (void) alia_layout_leaf(
                ctx,
                alia_layout_content_metrics_make(size),
                raw_code(flags),
                &unused);
        });
}

// FLOW SPRING

inline void
flow_spring(ui_context ctx, float min_width = 0.f)
{
    if (is_refresh_event(ctx))
        alia_layout_flow_spring_emit(ctx, min_width);
    else
        (void) alia_layout_consume_box(ctx);
}

} // namespace alia
