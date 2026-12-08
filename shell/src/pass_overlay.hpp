#pragma once

#include <alia/abi/ui/context.h>
#include <alia/abi/ui/system/pass_log.h>
#include <alia/abi/ui/text.h>

#include <cstddef>
#include <cstdint>

namespace alia {

// number of frames that the pass log overlay keeps - This must cover the
// overlay's timeline at any frame rate that matters.
inline constexpr uint32_t pass_overlay_frame_capacity = 1024;

// number of passes that the pass log overlay keeps for a frame (which matches
// the pass log's default number of records per frame)
inline constexpr uint32_t pass_overlay_pass_capacity = 32;

// number of flagged frames whose passes the pass log overlay keeps
inline constexpr uint32_t pass_overlay_flagged_capacity = 16;

// summary of one frame from the pass log
struct pass_overlay_frame
{
    // start of the frame, in microseconds since the overlay's time origin
    int64_t start_us = 0;
    // duration of the frame, in microseconds
    uint32_t total_us = 0;
};

// one pass within a frame, with times in nanoseconds from the start of the
// frame
struct pass_overlay_pass
{
    uint32_t start_ns = 0;
    uint32_t end_ns = 0;
    // the pass's record from the log (for its kind and details)
    alia_pass_record record = {};
};

// frame from the pass log along with its passes (in the order they happened)
struct pass_overlay_pipeline
{
    pass_overlay_frame frame;
    // duration of the frame, in nanoseconds
    uint32_t total_ns = 0;
    uint32_t pass_count = 0;
    pass_overlay_pass passes[pass_overlay_pass_capacity];
};

// thresholds for flagging frames in the pass log overlay
struct pass_overlay_thresholds
{
    // frame time budget, in microseconds - Frames over it are failures.
    uint32_t budget_us = 16667;
    // multiple of the median frame time beyond which a frame is an outlier
    float outlier_ratio = 4.f;
};

// figures that the pass log overlay shows
struct pass_overlay_figures
{
    // whether any frame in the timeline is flagged (and has its passes kept)
    bool has_worst = false;
    // the slowest such frame
    pass_overlay_pipeline worst;
    // whether `worst` is over the budget (rather than just an outlier)
    bool worst_over_budget = false;
};

// state of the pass log overlay
struct pass_overlay_state
{
    // ring of recent frames - The oldest is at `first`.
    pass_overlay_frame frames[pass_overlay_frame_capacity];
    uint32_t first = 0;
    uint32_t count = 0;
    // index (within the log) of the next frame to take from the log
    uint64_t next_log_index = 0;
    // steady clock reading that the overlay measures time from - This is the
    // start of the first frame that it saw.
    alia_nanosecond_count origin = 0;
    // median frame time over the timeline, in microseconds
    uint32_t median_us = 0;
    // number of frames in the timeline
    uint32_t timeline_count = 0;

    // the latest frame
    pass_overlay_pipeline latest;
    // ring of recent frames that were flagged when they were taken from the
    // log - The log only keeps the passes of its most recent frames, so the
    // overlay keeps its own copies of the ones that it may show as the worst.
    pass_overlay_pipeline flagged[pass_overlay_flagged_capacity];
    uint32_t flagged_next = 0;
    uint32_t flagged_count = 0;

    // figures that are currently shown
    pass_overlay_figures figures;

    // whether the overlay is expanded to list the passes of its frames
    bool expanded = false;
};

// fonts for the pass log overlay - NULL selects the active font.
struct pass_overlay_fonts
{
    // font for the headline frame time
    alia_resolved_font const* headline = nullptr;
    // font for everything else (the worst frame time and the units)
    alia_resolved_font const* small = nullptr;
};

// Emit the pass log overlay, which summarizes recent frames from `log` in the
// bottom right corner of the current surface (above all other content).
void
do_pass_overlay(
    alia_ui_context* ctx,
    alia_pass_log const& log,
    pass_overlay_thresholds const& thresholds,
    pass_overlay_state& state,
    pass_overlay_fonts const& fonts);

} // namespace alia
