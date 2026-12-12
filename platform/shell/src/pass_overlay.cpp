#include "pass_overlay.hpp"

#include <alia/abi/kernel/effect.h>
#include <alia/abi/kernel/text_buffer.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/layout/detached.h>
#include <alia/abi/ui/layout/flags.h>
#include <alia/abi/ui/layout/metrics.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/kernel/substrate.hpp>
#include <alia/kernel/format.hpp>
#include <alia/kernel/substrate.hpp>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library/separator.hpp>
#include <alia/ui/library/swatch.hpp>
#include <alia/ui/text.hpp>

#include <algorithm>
#include <optional>

namespace alia {

namespace {

// The following sizes are all in logical pixels.

// gap between the overlay and the edges of the surface
float const k_overlay_inset = 10.f;

// corner radius of the overlay's panel
float const k_panel_radius = 8.f;

// width of the slot that a frame time is right-aligned in (before its unit)
float const k_number_width = 48.f;

// size of a breakdown bar
alia_vec2f const k_bar_size = {104.f, 8.f};

// gap between the segments of a breakdown bar
float const k_segment_gap = 1.f;

// minimum width of a segment of a breakdown bar, so that short passes still
// show
float const k_min_segment_width = 2.f;

// corner radius of the segments of a breakdown bar and the marks in the strip
float const k_mark_radius = 1.5f;

// height of the timeline strip
float const k_strip_height = 6.f;

// how far marks for frames over the budget extend beyond the strip
float const k_failure_overhang = 2.f;

// minimum width of a mark for a flagged frame in the strip
float const k_min_flag_width = 3.f;

// opacity of the panel - The panel is meant to be a translucent scrim that
// pushes the content under it away from the text color, so the overlay's text
// contrasts with whatever is underneath. However, the renderer blends in
// linear light, where a scrim leaves bright content much brighter than it
// would in sRGB. (At 200, white content showed through as mid gray and made
// the text unreadable, and even at 245, light buttons showed through clearly.)
// So the panel is opaque until scrims are settled (see the roadmap).
uint8_t const k_panel_alpha = 255;

// width of the swatches in a listing, which details are indented past
float const k_swatch_width = 8.f;

// gap between a number and its unit
float const k_unit_gap = 3.f;

// gap between the swatch and the text of a listing entry
float const k_entry_gap = 6.f;

// time outside of any pass that's short enough to leave out of a listing, in
// nanoseconds
uint32_t const k_min_listed_idle_ns = 10'000;

// number of entries in the listing of a frame's passes - Each pass can be
// preceded by time outside of any pass, and there can be some at the end.
uint32_t const k_entry_capacity = pass_overlay_pass_capacity * 2 + 1;

// capacity of the details of a pass (in bytes, including the terminator)
uint32_t const k_detail_capacity = 48;

// span of time that the timeline strip covers, in microseconds
int64_t const k_timeline_us = 4'000'000;

// number of frames that the timeline needs before any can be outliers
uint32_t const k_min_frames_for_outliers = 8;

// how far (in OKLCH lightness) each step of shift moves a pass kind's color
// toward the lightness of the text, to tell it apart from other kinds that
// share its palette color
float const k_kind_shift_lightness = 0.1f;

// palette color that a pass kind's color is based on, and how many steps it's
// shifted from it
struct kind_color_spec
{
    alia_style_color_slot slot;
    int shift;
};

// Get the spec for the color that represents passes of `kind`. Kinds take the
// palette's accent colors (but never the danger color, which is reserved for
// flagged frames). Related kinds share a color and are told apart by shifts,
// which are subtle, since the kinds always appear in the same order.
kind_color_spec
kind_color_spec_for(int kind)
{
    switch (kind)
    {
        case ALIA_PASS_KIND_REFRESH:
            return {ALIA_STYLE_COLOR_PRIMARY, 0};
        // Events traverse the same components that refreshes do.
        case ALIA_PASS_KIND_EVENT:
            return {ALIA_STYLE_COLOR_PRIMARY, 1};
        case ALIA_PASS_KIND_LAYOUT:
            return {ALIA_STYLE_COLOR_TERTIARY, 0};
        case ALIA_PASS_KIND_OUTPUT:
            return {ALIA_STYLE_COLOR_SECONDARY, 0};
        case ALIA_PASS_KIND_RENDER:
            return {ALIA_STYLE_COLOR_TEXT, 0};
        default:
            return {ALIA_STYLE_COLOR_NEUTRAL, 1};
    }
}

// Get the color that represents passes of `kind`.
alia_srgba8
kind_color(alia_palette const* palette, int kind)
{
    kind_color_spec const spec = kind_color_spec_for(kind);
    alia_oklch color = alia_palette_color_oklch(palette, spec.slot);
    if (spec.shift != 0)
    {
        float const text_l
            = alia_palette_color_oklch(palette, ALIA_STYLE_COLOR_TEXT).l;
        float const direction = text_l >= color.l ? 1.f : -1.f;
        color.l += direction * k_kind_shift_lightness * float(spec.shift);
    }
    return alia_srgba8_from_srgb8(alia_srgb8_from_unclamped_oklch(color));
}

pass_overlay_frame const&
frame_at(pass_overlay_state const& state, uint32_t i)
{
    return state.frames[(state.first + i) % pass_overlay_frame_capacity];
}

int64_t
frame_end_us(pass_overlay_frame const& frame)
{
    return frame.start_us + frame.total_us;
}

// Get the end of the latest frame, which is what the overlay treats as the
// current time.
int64_t
latest_end_us(pass_overlay_state const& state)
{
    return state.count != 0 ? frame_end_us(frame_at(state, state.count - 1))
                            : 0;
}

// Get the position (within the ring) of the oldest frame in the timeline.
uint32_t
timeline_begin(pass_overlay_state const& state)
{
    int64_t const cutoff = latest_end_us(state) - k_timeline_us;
    uint32_t i = 0;
    while (i != state.count && frame_at(state, i).start_us < cutoff)
        ++i;
    return i;
}

uint32_t
clamp_ns(int64_t ns)
{
    if (ns < 0)
        return 0;
    if (ns > int64_t(UINT32_MAX))
        return UINT32_MAX;
    return uint32_t(ns);
}

// flags for frames that stand out
enum class frame_flag
{
    NONE,
    OUTLIER,
    OVER_BUDGET,
};

frame_flag
classify(
    pass_overlay_state const& state,
    pass_overlay_thresholds const& thresholds,
    pass_overlay_frame const& frame)
{
    if (frame.total_us > thresholds.budget_us)
        return frame_flag::OVER_BUDGET;
    if (state.timeline_count >= k_min_frames_for_outliers
        && float(frame.total_us)
               > thresholds.outlier_ratio * float(state.median_us))
    {
        return frame_flag::OUTLIER;
    }
    return frame_flag::NONE;
}

void
push_frame(
    pass_overlay_state& state,
    pass_overlay_thresholds const& thresholds,
    alia_pass_log_frame const& frame)
{
    if (state.count == 0)
        state.origin = frame.start;

    pass_overlay_pipeline& pipeline = state.latest;
    pipeline.frame.start_us = (frame.start - state.origin) / 1000;
    pipeline.total_ns = clamp_ns(frame.end - frame.start);
    pipeline.frame.total_us = pipeline.total_ns / 1000;
    pipeline.pass_count = 0;
    for (uint32_t i = 0; i != frame.record_count
                         && pipeline.pass_count != pass_overlay_pass_capacity;
         ++i)
    {
        alia_pass_record const& record = frame.records[i];
        if (record.kind >= ALIA_PASS_KIND_COUNT)
            continue;
        pipeline.passes[pipeline.pass_count++]
            = {.start_ns = clamp_ns(record.start - frame.start),
               .end_ns = clamp_ns(record.end - frame.start),
               .record = record};
    }

    // The median is from the previous update, which is close enough.
    if (classify(state, thresholds, pipeline.frame) != frame_flag::NONE)
    {
        state.flagged[state.flagged_next] = pipeline;
        state.flagged_next
            = (state.flagged_next + 1) % pass_overlay_flagged_capacity;
        state.flagged_count
            = std::min(state.flagged_count + 1, pass_overlay_flagged_capacity);
    }

    if (state.count == pass_overlay_frame_capacity)
    {
        state.first = (state.first + 1) % pass_overlay_frame_capacity;
        --state.count;
    }
    state.frames[(state.first + state.count) % pass_overlay_frame_capacity]
        = pipeline.frame;
    ++state.count;
}

// Take any new frames from `log`. Return whether there were any.
bool
take_new_frames(
    alia_pass_log const& log,
    pass_overlay_thresholds const& thresholds,
    pass_overlay_state& state)
{
    alia_pass_log_frame const* latest = alia_pass_log_latest(&log);
    if (!latest || latest->index < state.next_log_index)
        return false;

    // If the overlay fell behind by more than the log holds, the frames in
    // between are lost.
    uint64_t steps = latest->index - state.next_log_index;
    for (;; --steps)
    {
        alia_pass_log_frame const* frame
            = steps < UINT32_MAX
                ? alia_pass_log_frame_ago(&log, uint32_t(steps))
                : nullptr;
        if (frame)
            push_frame(state, thresholds, *frame);
        if (steps == 0)
            break;
    }
    state.next_log_index = latest->index + 1;
    return true;
}

void
update_median(pass_overlay_state& state)
{
    uint32_t const begin = timeline_begin(state);
    uint32_t totals[pass_overlay_frame_capacity];
    uint32_t n = 0;
    for (uint32_t i = begin; i != state.count; ++i)
        totals[n++] = frame_at(state, i).total_us;
    state.timeline_count = n;
    if (n == 0)
    {
        state.median_us = 0;
        return;
    }
    std::nth_element(totals, totals + n / 2, totals + n);
    state.median_us = totals[n / 2];
}

pass_overlay_figures
compute_figures(
    pass_overlay_state const& state, pass_overlay_thresholds const& thresholds)
{
    pass_overlay_figures figures;
    int64_t const cutoff = latest_end_us(state) - k_timeline_us;

    // The worst frame is the slowest of the kept frames that are still in the
    // timeline and still flagged (since the median may have moved).
    pass_overlay_pipeline const* worst = nullptr;
    for (uint32_t i = 0; i != state.flagged_count; ++i)
    {
        pass_overlay_pipeline const& candidate = state.flagged[i];
        if (candidate.frame.start_us < cutoff
            || classify(state, thresholds, candidate.frame)
                   == frame_flag::NONE)
        {
            continue;
        }
        if (!worst || candidate.frame.total_us > worst->frame.total_us)
            worst = &candidate;
    }
    if (worst)
    {
        figures.has_worst = true;
        figures.worst = *worst;
        figures.worst_over_budget = classify(state, thresholds, worst->frame)
                                 == frame_flag::OVER_BUDGET;
    }
    return figures;
}

// Get the name of an event type.
char const*
event_type_name(alia_event_type type)
{
    switch (type)
    {
#define ALIA_OVERLAY_EVENT_NAME(code, category, flags, NAME, name, payload)   \
    case code:                                                                \
        return #name;
        ALIA_EVENTS(ALIA_OVERLAY_EVENT_NAME)
#undef ALIA_OVERLAY_EVENT_NAME
        default:
            return "unknown event";
    }
}

// Write the details in `record` (if there are any worth showing) to `text`.
// Without details, the text is empty.
void
describe_detail(
    alia_kernel_context* ctx,
    alia_text_buffer* text,
    alia_pass_record const& record)
{
    switch (record.kind)
    {
        case ALIA_PASS_KIND_REFRESH:
            // A refresh runs again when a pass is incomplete, so later passes
            // of the same refresh are described as retries. (Calling them
            // passes would suggest their position within the frame.)
            if (record.refresh.index != 0)
            {
                alia_text_buffer_printf(
                    ctx,
                    text,
                    record.refresh.incomplete ? "retry %u, incomplete"
                                              : "retry %u",
                    unsigned(record.refresh.index));
            }
            else if (record.refresh.incomplete)
            {
                alia_text_buffer_printf(ctx, text, "incomplete");
            }
            else
            {
                alia_text_buffer_assign(ctx, text, "", 0);
            }
            break;
        case ALIA_PASS_KIND_EVENT:
            alia_text_buffer_printf(
                ctx, text, "%s", event_type_name(record.event.type));
            break;
        case ALIA_PASS_KIND_OUTPUT:
            if (record.output.flags & ALIA_OUTPUT_DRAW)
            {
                alia_text_buffer_printf(
                    ctx,
                    text,
                    "%u commands, %u elements",
                    record.output.command_count,
                    record.output.element_count);
            }
            else
            {
                alia_text_buffer_printf(
                    ctx,
                    text,
                    "%u elements, no drawing",
                    record.output.element_count);
            }
            break;
        case ALIA_PASS_KIND_RENDER:
            alia_text_buffer_printf(
                ctx,
                text,
                "surface %u, %s",
                record.render.surface,
                record.render.kind == ALIA_SURFACE_KIND_GPU ? "GPU"
                                                            : "native");
            break;
        default:
            alia_text_buffer_assign(ctx, text, "", 0);
            break;
    }
}

// entry in the listing of a frame's passes
struct listing_entry
{
    // kind of pass, or `ALIA_PASS_KIND_COUNT` for time outside of any pass
    uint8_t kind;
    // duration, in nanoseconds
    uint32_t ns;
    // the pass's record, or null for time outside of any pass
    alia_pass_record const* record;
};

// listing of a frame's passes (in the order they happened)
struct listing
{
    uint32_t count = 0;
    listing_entry entries[k_entry_capacity];
    // total time outside of any pass, in nanoseconds - This includes the gaps
    // that are too short to list.
    uint64_t unaccounted_ns = 0;
};

void
compose_listing(listing& out, pass_overlay_pipeline const& pipeline)
{
    out.count = 0;
    out.unaccounted_ns = 0;
    uint32_t cursor = 0;
    auto add_idle = [&](uint32_t until) {
        if (until <= cursor)
            return;
        out.unaccounted_ns += until - cursor;
        if (until - cursor >= k_min_listed_idle_ns)
        {
            out.entries[out.count++]
                = {ALIA_PASS_KIND_COUNT, until - cursor, nullptr};
        }
    };
    for (uint32_t i = 0; i != pipeline.pass_count; ++i)
    {
        pass_overlay_pass const& pass = pipeline.passes[i];
        add_idle(pass.start_ns);
        out.entries[out.count++]
            = {pass.record.kind,
               pass.end_ns > pass.start_ns ? pass.end_ns - pass.start_ns : 0,
               &pass.record};
        cursor = std::max(cursor, pass.end_ns);
    }
    add_idle(pipeline.total_ns);
}

// Bring the overlay's frames and figures up to date with `log`.
void
update(
    alia_pass_log const& log,
    pass_overlay_thresholds const& thresholds,
    pass_overlay_state& state)
{
    if (!take_new_frames(log, thresholds, state))
        return;
    update_median(state);
    state.figures = compute_figures(state, thresholds);
}

alia_srgba8
palette_color(ui_context ctx, alia_style_color_slot slot)
{
    return alia_palette_color_srgba(alia_palette_active(ctx), slot);
}

// Get the end of the range of colors (black or white, by channel) that lies
// beyond `base` when coming from `away_from`.
alia_srgba8
far_side(alia_srgba8 base, alia_srgba8 away_from)
{
    auto channel
        = [](uint8_t x, uint8_t y) -> uint8_t { return x >= y ? 255 : 0; };
    return {
        channel(base.r, away_from.r),
        channel(base.g, away_from.g),
        channel(base.b, away_from.b),
        base.a};
}

// Emit a bar that shows the passes of `pipeline` in the order that they
// happened, with time outside of any pass in the neutral color. Segments are
// sized by duration, except that short ones are widened so that they show,
// and gaps between passes that are too short to see are left out.
void
do_pipeline_bar(ui_context ctx, pass_overlay_pipeline const& pipeline)
{
    alia_instance_id const id
        = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    std::optional<alia_box> const leaf_box = leaf(
        ctx, width(k_bar_size.x) | height(k_bar_size.y) | FLUSH | CENTER_Y);
    if (!leaf_box || !alia_is_draw_pass(ctx) || pipeline.total_ns == 0)
        return;
    alia_box const box = *leaf_box;

    alia_palette const* const palette = alia_palette_active(ctx);
    alia_srgba8 const neutral = palette_color(ctx, ALIA_STYLE_COLOR_NEUTRAL);
    float const min_width = alia_px(ctx, k_min_segment_width);
    // Time between passes is only shown if it would be at least a segment
    // wide.
    uint32_t const min_idle_ns = uint32_t(
        float(pipeline.total_ns) * min_width / std::max(box.size.x, 1.f));

    struct segment
    {
        uint32_t ns;
        alia_srgba8 color;
    };
    segment segments[pass_overlay_pass_capacity * 2 + 1];
    int segment_count = 0;
    uint32_t cursor = 0;
    auto add_idle = [&](uint32_t until) {
        if (until > cursor && until - cursor >= min_idle_ns)
            segments[segment_count++] = {until - cursor, neutral};
    };
    for (uint32_t i = 0; i != pipeline.pass_count; ++i)
    {
        pass_overlay_pass const& pass = pipeline.passes[i];
        add_idle(pass.start_ns);
        uint32_t const start = std::max(pass.start_ns, cursor);
        uint32_t const end = std::max(pass.end_ns, start);
        segments[segment_count++]
            = {end - start, kind_color(palette, pass.record.kind)};
        cursor = end;
    }
    add_idle(pipeline.total_ns);
    if (segment_count == 0)
        return;

    // Short segments get the minimum width, and the rest share what's left in
    // proportion to their durations.
    float const gap = alia_px(ctx, k_segment_gap);
    float const available
        = std::max(box.size.x - gap * float(segment_count - 1), 0.f);
    uint64_t total_ns = 0;
    for (int i = 0; i != segment_count; ++i)
        total_ns += segments[i].ns;
    float const natural_scale
        = available / float(std::max<uint64_t>(total_ns, 1));
    int short_count = 0;
    uint64_t long_ns = 0;
    for (int i = 0; i != segment_count; ++i)
    {
        if (float(segments[i].ns) * natural_scale < min_width)
            ++short_count;
        else
            long_ns += segments[i].ns;
    }
    float const scale
        = std::max(available - min_width * float(short_count), 0.f)
        / float(std::max<uint64_t>(long_ns, 1));

    float const radius = alia_px(ctx, k_mark_radius);
    alia_z_index const z = alia_z(ctx, ALIA_Z_PLANE_CONTENT);
    float x = box.min.x;
    float const right = box.min.x + box.size.x;
    for (int i = 0; i != segment_count; ++i)
    {
        float const natural = float(segments[i].ns) * natural_scale;
        float const segment_width = std::min(
            natural < min_width ? min_width : float(segments[i].ns) * scale,
            std::max(right - x, 0.f));
        alia_draw_rounded_box(
            ctx,
            {id, uint32_t(i)},
            z,
            alia_box{{x, box.min.y}, {segment_width, box.size.y}},
            segments[i].color,
            std::min(radius, segment_width / 2));
        x += segment_width + gap;
    }
}

// Emit the timeline strip, which marks each frame in the timeline at the time
// it happened. Ordinary frames are merged into runs, and flagged frames are
// drawn on top.
void
do_timeline(
    ui_context ctx,
    pass_overlay_state const& state,
    pass_overlay_thresholds const& thresholds)
{
    alia_instance_id const id
        = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    std::optional<alia_box> const leaf_box
        = leaf(ctx, height(k_strip_height) | FLUSH | FILL_X);
    if (!leaf_box || !alia_is_draw_pass(ctx) || state.count == 0)
        return;
    alia_box const box = *leaf_box;

    alia_z_index const z = alia_z(ctx, ALIA_Z_PLANE_CONTENT);
    float const radius = alia_px(ctx, k_mark_radius);
    // Ordinary marks are at least a device pixel wide, so that each frame
    // shows as a tick unless frames are packed tighter than that.
    float const min_width = 1.f;
    int64_t const timeline_start = latest_end_us(state) - k_timeline_us;
    float const scale = box.size.x / float(k_timeline_us);
    auto x_of = [&](int64_t us) {
        return box.min.x + float(us - timeline_start) * scale;
    };

    uint32_t part = 0;
    uint32_t const begin = timeline_begin(state);

    // runs of frames (including flagged ones, which are covered later)
    alia_srgba8 const run_color = palette_color(ctx, ALIA_STYLE_COLOR_NEUTRAL);
    bool in_run = false;
    float run_start = 0.f;
    float run_end = 0.f;
    auto emit_run = [&]() {
        alia_draw_rounded_box(
            ctx,
            {id, part++},
            z,
            alia_box{
                {run_start, box.min.y}, {run_end - run_start, box.size.y}},
            run_color,
            std::min(radius, (run_end - run_start) / 2));
    };
    for (uint32_t i = begin; i != state.count; ++i)
    {
        pass_overlay_frame const& frame = frame_at(state, i);
        float const x = x_of(frame.start_us);
        float const end = std::max(x_of(frame_end_us(frame)), x + min_width);
        // Frames whose marks touch join a run.
        if (in_run && x <= run_end)
        {
            run_end = std::max(run_end, end);
            continue;
        }
        if (in_run)
            emit_run();
        in_run = true;
        run_start = x;
        run_end = end;
    }
    if (in_run)
        emit_run();

    // flagged frames
    alia_srgba8 const failure_color
        = palette_color(ctx, ALIA_STYLE_COLOR_DANGER);
    alia_srgba8 const outlier_color
        = alia_srgba8_with_alpha(failure_color, 150);
    float const overhang = alia_px(ctx, k_failure_overhang);
    alia_z_index const flag_z = alia_z(ctx, ALIA_Z_PLANE_ACCENT);
    for (uint32_t i = begin; i != state.count; ++i)
    {
        pass_overlay_frame const& frame = frame_at(state, i);
        frame_flag const flag = classify(state, thresholds, frame);
        if (flag == frame_flag::NONE)
            continue;
        float const x = x_of(frame.start_us);
        float const mark_width = std::max(
            x_of(frame_end_us(frame)) - x, alia_px(ctx, k_min_flag_width));
        alia_box const mark
            = flag == frame_flag::OVER_BUDGET
                ? alia_box{{x, box.min.y - overhang}, {mark_width, box.size.y + 2.f * overhang}}
                : alia_box{{x, box.min.y}, {mark_width, box.size.y}};
        alia_draw_rounded_box(
            ctx,
            {id, part++},
            flag_z,
            mark,
            flag == frame_flag::OVER_BUDGET ? failure_color : outlier_color,
            radius);
    }
}

// Format a duration given in nanoseconds as microseconds (without the unit).
alia_text_input_signal
format_duration(ui_context ctx, uint64_t ns)
{
    double const us = double(ns) / 1000.0;
    // Short durations get a decimal place, so that they don't all read as 0
    // or 1.
    return format(ctx, "{:.{}f}", us, us < 10.0 ? 1 : 0);
}

// Emit the unit of a time (which follows its number).
void
do_unit(ui_context ctx, alia_text_style const& style)
{
    text(ctx, "us", &style, FLUSH | BASELINE_Y);
}

// Emit a frame time, right-aligned in a slot of fixed width, followed by its
// unit.
void
do_time(
    ui_context ctx,
    alia_text_input_signal number,
    alia_text_style const& number_style,
    alia_text_style const& unit_style)
{
    row(ctx, gap(k_unit_gap), [&]() {
        row(ctx, width(k_number_width) | BASELINE_Y, [&]() {
            text(ctx, number, &number_style, FLUSH | GROW | ALIGN_RIGHT);
        });
        do_unit(ctx, unit_style);
    });
}

// styles for the text in a listing
struct listing_styles
{
    alia_text_style const* label;
    alia_text_style const* detail;
    // style for units and the total line
    alia_text_style const* muted;
};

// Emit a line of a listing with a label and a duration (followed by its unit).
void
do_listing_line(
    ui_context ctx,
    alia_text_input_signal label,
    alia_text_style const& label_style,
    alia_text_input_signal duration,
    listing_styles const& styles)
{
    text(ctx, label, &label_style, FLUSH | GROW | BASELINE_Y);
    row(ctx, gap(k_unit_gap), BASELINE_Y, [&]() {
        text(ctx, duration, styles.label, FLUSH | BASELINE_Y);
        do_unit(ctx, *styles.muted);
    });
}

// Emit the listing of the passes of `pipeline`. Each entry has a line with its
// swatch, label and duration, with any details on a fainter line below.
void
do_listing(
    ui_context ctx,
    pass_overlay_pipeline const& pipeline,
    listing_styles const& styles)
{
    // The pipeline only changes on refresh passes, so this is the same on
    // every pass.
    listing entries;
    compose_listing(entries, pipeline);

    alia_palette const* const palette = alia_palette_active(ctx);
    column(ctx, gap(4), FILL_X, [&]() {
        // The total comes first, so that it can't be mistaken for part of
        // the last entry.
        row(ctx, gap(k_entry_gap), FILL_X, [&]() {
            spacer(ctx, width(k_swatch_width));
            do_listing_line(
                ctx,
                alia_text_literal("total unaccounted"),
                *styles.muted,
                format_duration(ctx, entries.unaccounted_ns),
                styles);
        });
        // The entries are emitted as a fixed set of slots, so that the
        // structure of the overlay's content doesn't depend on the number of
        // passes.
        // TODO: Use keyed blocks for the entries instead.
        for (uint32_t i = 0; i != k_entry_capacity; ++i)
        {
            ALIA_IF (i < entries.count)
            {
                listing_entry const& entry = entries.entries[i];
                bool const is_pass = entry.kind < ALIA_PASS_KIND_COUNT;
                column(ctx, gap(1), FILL_X, [&]() {
                    row(ctx, gap(k_entry_gap), FILL_X, [&]() {
                        swatch(
                            ctx,
                            is_pass
                                ? kind_color(palette, entry.kind)
                                : palette_color(ctx, ALIA_STYLE_COLOR_NEUTRAL),
                            FLUSH | CENTER_Y);
                        do_listing_line(
                            ctx,
                            alia_text_literal(
                                is_pass ? alia_pass_kind_label(
                                              alia_pass_kind(entry.kind))
                                        : "unaccounted"),
                            *styles.label,
                            format_duration(ctx, entry.ns),
                            styles);
                    });
                    alia_kernel_context* const kernel = alia_ctx_kernel(ctx);
                    alia_text_buffer* const detail
                        = alia_use_text_buffer(kernel, k_detail_capacity);
                    if (entry.record)
                        describe_detail(kernel, detail, *entry.record);
                    else
                        alia_text_buffer_assign(kernel, detail, "", 0);
                    ALIA_IF (detail->length != 0)
                    {
                        row(ctx, gap(k_entry_gap), [&]() {
                            // This indents the details past the swatch.
                            spacer(ctx, width(k_swatch_width));
                            text(
                                ctx,
                                alia_text_buffer_signal(detail),
                                styles.detail,
                                FLUSH | BASELINE_Y);
                        });
                    }
                    ALIA_END
                });
            }
            ALIA_END
        }
    });
}

} // namespace

void
do_pass_overlay(
    alia_ui_context* raw_ctx,
    alia_pass_log const& log,
    pass_overlay_thresholds const& thresholds,
    pass_overlay_state& state,
    pass_overlay_fonts const& fonts)
{
    ui_context ctx{raw_ctx};

    // The overlay only changes on refresh passes, so that text layout always
    // matches the text. (The log only gains frames between frames anyway.)
    if (is_refresh_event(ctx))
        update(log, thresholds, state);

    auto detached = use_memory<alia_layout_detached>(ctx);
    if (detached.is_fresh())
        *detached = alia_layout_detached{};
    alia_element_id const panel_id = alia_element_use_id(alia_ctx_kernel(ctx));

    pass_overlay_figures const& figures = state.figures;
    alia_srgba8 const text_color = palette_color(ctx, ALIA_STYLE_COLOR_TEXT);
    alia_srgba8 const muted_color = alia_srgba8_with_alpha(text_color, 140);
    alia_srgba8 const danger_color
        = palette_color(ctx, ALIA_STYLE_COLOR_DANGER);
    alia_resolved_font const* const headline_font
        = fonts.headline ? fonts.headline : alia_font_active(ctx);
    alia_resolved_font const* const small_font
        = fonts.small ? fonts.small : alia_font_active(ctx);
    alia_text_style const latest_style
        = {.font = headline_font,
           .color = state.latest.frame.total_us > thresholds.budget_us
                      ? danger_color
                      : text_color};
    alia_text_style const worst_style
        = {.font = small_font,
           .color = figures.worst_over_budget ? danger_color : text_color};
    alia_text_style const muted_style
        = {.font = small_font, .color = muted_color};
    alia_text_style const label_style
        = {.font = small_font, .color = text_color};
    alia_text_style const detail_style = {
        .font = small_font, .color = alia_srgba8_with_alpha(text_color, 100)};
    listing_styles const styles = {&label_style, &detail_style, &muted_style};

    auto content = [&]() {
        column(ctx, gap(8), margin(12), [&]() {
            column(ctx, gap(8), FILL_X, [&]() {
                // The latest frame time reads "--" until there is one.
                alia_text_input_signal const latest_text
                    = as_text(ctx, state.latest.frame.total_us);
                row(ctx, gap(10), [&]() {
                    do_time(
                        ctx,
                        state.count != 0 ? latest_text
                                         : alia_text_literal("--"),
                        latest_style,
                        muted_style);
                    do_pipeline_bar(ctx, state.latest);
                });
                ALIA_IF (state.expanded)
                {
                    do_listing(ctx, state.latest, styles);
                }
                ALIA_END
            });
            ALIA_IF (figures.has_worst)
            {
                ALIA_IF (state.expanded)
                {
                    separator(ctx, FLUSH);
                }
                ALIA_END
                column(ctx, gap(8), FILL_X, [&]() {
                    row(ctx, gap(10), [&]() {
                        do_time(
                            ctx,
                            as_text(ctx, figures.worst.frame.total_us),
                            worst_style,
                            muted_style);
                        do_pipeline_bar(ctx, figures.worst);
                    });
                    ALIA_IF (state.expanded)
                    {
                        do_listing(ctx, figures.worst, styles);
                    }
                    ALIA_END
                });
            }
            ALIA_END
            ALIA_IF (state.expanded)
            {
                separator(ctx, FLUSH);
            }
            ALIA_END
            do_timeline(ctx, state, thresholds);
        });
    };

    if (is_refresh_event(ctx))
    {
        alia_layout_detached_begin(ctx, detached.ptr);
        content();
        alia_layout_detached_end(ctx);
        return;
    }

    // The overlay doesn't change local coordinates, so the bounds are in local
    // coordinates.
    alia_box const bounds = alia_geometry_push_overlay(ctx);
    alia_vec2f const size = alia_layout_detached_measure(ctx, detached.ptr);
    alia_layout_detached_assign(ctx, detached.ptr, size);
    float const inset = alia_px(ctx, k_overlay_inset);
    // The overlay is anchored to the bottom right corner, so that it grows
    // upward. This keeps the worst frame and the strip (at the bottom) still
    // while the latest frame changes.
    alia_vec2f const corner
        = {bounds.min.x + bounds.size.x - size.x - inset,
           bounds.min.y + bounds.size.y - size.y - inset};

    alia_geometry_push_z_offset(ctx, ALIA_Z_LAYER_SPACING);
    alia_geometry_push_translation(ctx, corner);

    alia_box const panel_box = {{0.f, 0.f}, size};
    // The panel takes the pointer, so that content underneath it doesn't
    // react to the pointer.
    alia_element_box_region(
        ctx, panel_id, &panel_box, ALIA_Z_PLANE_BACKGROUND, ALIA_REGION_MOUSE);

    // Clicking the panel toggles the listings. This is posted as an effect,
    // since the rest of this pass must see the same structure that the last
    // refresh emitted (or it would read placements meant for other content).
    if (alia_element_detect_click(ctx, panel_id, ALIA_BUTTON_LEFT))
    {
        bool const expanded = !state.expanded;
        alia_post_write(
            alia_ctx_kernel(ctx),
            &state.expanded,
            &expanded,
            sizeof(expanded),
            "toggle the pass log overlay's listings");
    }

    if (alia_is_draw_pass(ctx))
    {
        alia_draw_rounded_box(
            ctx,
            {panel_id.instance, 0},
            alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
            panel_box,
            alia_srgba8_with_alpha(
                far_side(
                    palette_color(ctx, ALIA_STYLE_COLOR_SURFACE), text_color),
                k_panel_alpha),
            alia_px(ctx, k_panel_radius));
    }

    alia_layout_detached_begin(ctx, detached.ptr);
    content();
    alia_layout_detached_end(ctx);

    alia_geometry_pop_translation(ctx);
    alia_geometry_pop_z(ctx);
    alia_geometry_pop_overlay(ctx);
}

} // namespace alia
