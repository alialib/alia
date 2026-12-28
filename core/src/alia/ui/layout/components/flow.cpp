#include <alia/abi/base/geometry/box.h>
#include <alia/abi/base/geometry/edge_offsets.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/utilities/emission.h>
#include <alia/abi/ui/layout/utilities/flow.h>
#include <alia/abi/ui/layout/utilities/line.h>
#include <alia/abi/ui/layout/utilities/placement.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/layout.hpp>

using namespace alia::operators;

namespace alia {

// A flow plays one of two roles. Normally, it does its own layout: it collects
// a stream of fragments from its content, breaks them into lines and places
// them. When it's inside another flow, the outer flow does all that, and the
// nested flow only adds its content to the outer flow's stream.
//
// The stream can also include control fragments, which aren't content but
// affect how the content around them is laid out. A nested flow emits a gap
// control between each pair of children. If it has padding or reports its
// boxes, it also puts a pair of run controls around its content, and if it has
// its own line gap or minimum line height, a pair of context controls.

struct flow_layout_node
{
    alia_layout_node base;
    alia_layout_flags_t flags;
    alia_layout_node* first_child;
    float gap;
    float line_gap;
    float minimum_line_height;
    alia_edge_offsets padding;
};

// TODO: This is sketchy.
static alia_layout_container*
flow_as_container(flow_layout_node* node)
{
    return reinterpret_cast<alia_layout_container*>(node);
}

static flow_layout_node const*
flow_from_node(alia_layout_node* node)
{
    return reinterpret_cast<flow_layout_node*>(node);
}

// Does the flow need its own line gap and minimum line height? (An empty flow
// has no lines to apply them to.)
static bool
flow_needs_context_scope(flow_layout_node const& flow)
{
    return flow.first_child != nullptr
        && (flow.line_gap != 0.f || flow.minimum_line_height != 0.f);
}

// Does the flow need to mark its content as a run (when it's nested)? It does
// if there's padding to apply to it or if it has to find it again (to report
// its boxes).
static bool
flow_needs_run_scope(flow_layout_node const& flow)
{
    return (flow.flags & ALIA_REPORT_BOX) != 0
        || !alia_edge_offsets_equal(flow.padding, alia_edge_offsets{});
}

// the line that a flow's fragments make up if it's wide enough for all of them
struct flow_single_line
{
    // Can there be one? (This is false if there are explicit breaks, if
    // nothing anchors the line or if its height depends on more than its
    // fragments.)
    bool possible = false;
    // the same as in `flow_line_wrapper_state`
    int first_anchor_index = 0;
    int anchor_end_index = 0;
    float anchored_width = 0.f;
    alia_line_requirements line = {};
};

// result of breaking a flow's fragments into lines (without its own padding)
struct flow_wrapped_size
{
    float height = 0.f;
    // baseline of the first line
    float ascent = 0.f;
    alia_baseline_role baseline_role = ALIA_BASELINE_ROLE_NONE;
};

struct flow_scratch
{
    int fragment_count = 0;
    // width of the widest fragment (with the padding of the runs that it's in)
    float max_fragment_width = 0;
    // width of the widest line if lines only break where they have to
    float max_line_width = 0;
    // (Neither of these includes the flow's own padding.)
    // the children whose widths depend on the flow's
    alia_flow_flexible_child* first_flexible_child = nullptr;
    flow_single_line single_line;
    // what the last vertical measurement came up with and the content width
    // that it was for - Assigning boxes starts from these if the flow gets the
    // width that it was measured at (as it almost always does).
    float measured_content_width = 0.f;
    flow_wrapped_size measured_size;
    alia_arena_marker scratch_end = {};
};

struct flow_line_wrapper_context
{
    alia_flow_fragment const* fragments;
    int fragment_count;
    float available_width;
};

struct flow_context_frame
{
    float line_gap;
    float minimum_line_height;
    float cumulative_line_gap;
    float cumulative_minimum_line_height;
};

static int constexpr FLOW_CONTEXT_STACK_CAPACITY = 16;

static void
flow_context_stack_seed_root(flow_context_frame* stack, int& depth)
{
    stack[0] = flow_context_frame{
        .line_gap = 0.f,
        .minimum_line_height = 0.f,
        .cumulative_line_gap = 0.f,
        .cumulative_minimum_line_height = 0.f};
    depth = 1;
}

struct flow_line_wrapper_state
{
    float current_x = 0.f;

    // "Anchors" are fragments that are not suppressed at the ends of the line.
    // The portion of the line that is said to be "anchored" is the part that
    // lies between anchors. (e.g., Words in a paragraph are anchors. The
    // spaces between words are not anchors, but spaces that happen to land
    // between words on the same line are still part of the "anchored" part of
    // the line.)
    bool have_anchors = false;
    // anchored fragments of the line, as the half-open range
    // [first_anchor_index, anchor_end_index) - This is empty until a fragment
    // that can end a line is folded in.
    int first_anchor_index = 0;
    int anchor_end_index = 0;
    float anchored_width = 0.f;

    alia_line_requirements line = {0};

    // stack[0] is a permanent root frame (zero limits); depth is always >= 1.
    flow_context_frame context_stack[FLOW_CONTEXT_STACK_CAPACITY];
    int context_depth = 0;

    // maximum `line_gap` / `minimum_line_height` values among all contexts
    // active at any point on the current line
    float line_max_line_gap = 0.f;
    float line_max_minimum_line_height = 0.f;

    alia_flow_layout_run_frame run_stack[ALIA_FLOW_LAYOUT_RUN_STACK_CAPACITY];
    int run_depth = 0;
};

void
seed_flow_line_wrapper_state(flow_line_wrapper_state& state)
{
    flow_context_stack_seed_root(state.context_stack, state.context_depth);
    alia_flow_layout_run_stack_seed_root(state.run_stack, &state.run_depth);
}

static void
flow_record_line_context_limits(
    flow_line_wrapper_state& state, flow_context_frame const& frame)
{
    state.line_max_line_gap
        = alia_max(state.line_max_line_gap, frame.cumulative_line_gap);
    state.line_max_minimum_line_height = alia_max(
        state.line_max_minimum_line_height,
        frame.cumulative_minimum_line_height);
}

static flow_context_frame
make_flow_context_frame(
    flow_context_frame const& parent,
    float line_gap,
    float minimum_line_height)
{
    return flow_context_frame{
        .line_gap = line_gap,
        .minimum_line_height = minimum_line_height,
        .cumulative_line_gap = alia_max(parent.cumulative_line_gap, line_gap),
        .cumulative_minimum_line_height = alia_max(
            parent.cumulative_minimum_line_height, minimum_line_height)};
}

template<bool kMeasurePass>
static void
flow_apply_horizontal_control(
    alia_flow_fragment const* fragment,
    bool is_at_line_start,
    float& current_x,
    alia_flow_layout_run_frame* run_stack,
    int& run_depth,
    flow_line_wrapper_state* layout_state)
{
    if constexpr (kMeasurePass)
        ALIA_ASSERT(layout_state != nullptr);

    switch (fragment->kind)
    {
        case ALIA_FLOW_FRAGMENT_KIND_GAP:
            if (is_at_line_start)
                return;
            current_x += fragment->gap.gap;
            if constexpr (kMeasurePass)
            {
                if (layout_state->have_anchors)
                {
                    layout_state->anchored_width
                        = current_x
                        + alia_flow_layout_run_total_right(
                              run_stack, run_depth);
                }
            }
            break;
        case ALIA_FLOW_FRAGMENT_KIND_CONTEXT_PUSH:
            if constexpr (kMeasurePass)
            {
                ALIA_ASSERT(layout_state->context_depth >= 1);
                ALIA_ASSERT(
                    layout_state->context_depth < FLOW_CONTEXT_STACK_CAPACITY);
                int const depth = layout_state->context_depth;
                flow_context_frame const frame = make_flow_context_frame(
                    layout_state->context_stack[depth - 1],
                    fragment->context.line_gap,
                    fragment->context.minimum_line_height);
                layout_state->context_stack[depth] = frame;
                ++layout_state->context_depth;
                flow_record_line_context_limits(*layout_state, frame);
            }
            break;
        case ALIA_FLOW_FRAGMENT_KIND_CONTEXT_POP:
            if constexpr (kMeasurePass)
            {
                ALIA_ASSERT(layout_state->context_depth > 1);
                --layout_state->context_depth;
            }
            break;
        case ALIA_FLOW_FRAGMENT_KIND_RUN_PUSH:
            alia_flow_layout_run_push(
                run_stack, &run_depth, fragment->run.offsets, &current_x);
            break;
        case ALIA_FLOW_FRAGMENT_KIND_RUN_POP:
            alia_flow_layout_run_pop(run_stack, &run_depth, &current_x);
            break;
        default:
            ALIA_ASSERT(false);
            break;
    }
}

static void
flow_finalize_line(
    flow_line_wrapper_state const& state, alia_line_requirements* line)
{
    alia_layout_line_finalize_height_with_minimum(
        line, state.line_max_minimum_line_height);
}

static void
flow_reset_line(flow_line_wrapper_state& state)
{
    state.have_anchors = false;
    state.first_anchor_index = 0;
    state.anchor_end_index = 0;
    state.anchored_width = 0.f;
    state.line_max_line_gap = 0.f;
    state.line_max_minimum_line_height = 0.f;
    flow_record_line_context_limits(
        state, state.context_stack[state.context_depth - 1]);
    state.current_x = alia_flow_layout_run_line_start_offset(
        state.run_stack, state.run_depth);
    alia_layout_line_reset(&state.line);
}

// Count the fragments for the flow's content, including the gaps between its
// children and its context controls (but not its run controls).
static alia_flow_emission_counts
flow_count_content_emissions(
    alia_measurement_context* ctx, flow_layout_node const& flow)
{
    alia_flow_emission_counts totals = {0};
    int child_count = 0;
    for (alia_layout_node* child = flow.first_child; child != nullptr;
         child = child->next_sibling)
    {
        ++child_count;
        totals = alia_flow_emission_counts_add(
            totals, alia_count_flow_emissions(ctx, child));
    }
    return alia_flow_emission_counts_add_control_fragments(
        totals,
        alia_flow_inter_child_gap_count(child_count)
            + (flow_needs_context_scope(flow)
                   ? alia_flow_context_scope_control_count()
                   : 0));
}

// Emit what `flow_count_content_emissions` counts.
static void
flow_emit_content_fragments(
    alia_measurement_context* ctx,
    flow_layout_node const& flow,
    alia_flow_fragment_emitter* emitter)
{
    if (flow_needs_context_scope(flow))
    {
        alia_flow_emit_context_push_control(
            emitter, flow.line_gap, flow.minimum_line_height);
    }

    bool first_child = true;
    for (alia_layout_node* child = flow.first_child; child != nullptr;
         child = child->next_sibling, first_child = false)
    {
        if (!first_child)
            alia_flow_emit_gap_control(emitter, flow.gap);
        alia_emit_flow_fragments(ctx, child, emitter);
    }

    if (flow_needs_context_scope(flow))
        alia_flow_emit_context_pop_control(emitter);
}

// Have the flow's children read the placements of the fragments that
// `flow_emit_content_fragments` emitted.
static void
flow_read_content_placements(
    alia_placement_context* ctx,
    flow_layout_node const& flow,
    alia_flow_fragment_reader* reader)
{
    if (flow_needs_context_scope(flow))
        alia_layout_skip_flow_context_push_fragment(reader);

    bool first_child = true;
    for (alia_layout_node* child = flow.first_child; child != nullptr;
         child = child->next_sibling, first_child = false)
    {
        if (!first_child)
            alia_layout_skip_flow_gap_fragment(reader);
        alia_layout_read_fragment_placements(ctx, child, reader);
    }

    if (flow_needs_context_scope(flow))
        alia_layout_skip_flow_context_pop_fragment(reader);
}

// Fold a fragment into the requirements of its line. `padding` is the total
// padding of the runs that it's in.
static void
flow_fold_in_fragment(
    alia_line_requirements* line,
    alia_flow_fragment const& fragment,
    alia_edge_offsets const& padding)
{
    alia_flow_fragment_content_payload const& content = fragment.content;
    line->height = alia_max(
        line->height, content.size.y + padding.top + padding.bottom);
    alia_layout_line_fold_in_baseline(
        line,
        fragment.baseline_role,
        content.ascent + padding.top,
        content.descent + padding.bottom);
}

static void
process_flow_control_fragment(
    flow_line_wrapper_context const& ctx,
    flow_line_wrapper_state& state,
    alia_flow_fragment const* fragment,
    int fragment_index,
    bool is_at_line_start)
{
    (void) ctx;
    (void) fragment_index;
    flow_apply_horizontal_control<true>(
        fragment,
        is_at_line_start,
        state.current_x,
        state.run_stack,
        state.run_depth,
        &state);
}

// Can the fragment hang over the end of its line? Spaces and explicit breaks
// can, since they're invisible there. If they wrapped instead, a space at the
// end of a full line would leave the break after it on a line of its own.
static bool
flow_fragment_can_hang(alia_flow_fragment const& fragment)
{
    return (fragment.flags & ALIA_FLOW_FRAGMENT_OMIT_FROM_BOUNDS) != 0
        || (fragment.flags & ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_EDGES)
               == ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_EDGES;
}

template<class OnWrap>
void
process_flow_fragment(
    flow_line_wrapper_context const& ctx,
    flow_line_wrapper_state& state,
    alia_flow_fragment const* fragment,
    int fragment_index,
    OnWrap&& on_wrap)
{
    if (alia_flow_fragment_is_control(fragment))
    {
        process_flow_control_fragment(
            ctx, state, fragment, fragment_index, !state.have_anchors);
        return;
    }

    float fragment_width = fragment->content.size.x;

    // Is there anything on this line that the fragment could wrap away from?
    bool const can_wrap = state.have_anchors;

    if (!state.have_anchors)
    {
        if (fragment->flags & ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_START)
            return;
        // Otherwise, this is the first anchor on this line.
        state.have_anchors = true;
        state.first_anchor_index = fragment_index;
        state.anchor_end_index = fragment_index;
    }

    float x_at_fragment = state.current_x;
    float const end_of_run_edge_offsets
        = alia_flow_layout_run_total_right(state.run_stack, state.run_depth);
    // Note that we only allow wrapping to occur if we already had anchors.
    // Otherwise, a fragment that's wider than the flow would leave an empty
    // line before it. (Flows are normally at least as wide as their widest
    // fragment, but they can be given less than that.)
    if (can_wrap
        && x_at_fragment + fragment_width + end_of_run_edge_offsets
               > ctx.available_width + ALIA_LAYOUT_FIT_TOLERANCE
        && !flow_fragment_can_hang(*fragment))
    {
        flow_finalize_line(state, &state.line);
        on_wrap(false);
        flow_reset_line(state);
        // We're at the start of a new line now, so we need to again apply the
        // start-of-line suppression/anchor logic.
        if (fragment->flags & ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_START)
            return;
        state.have_anchors = true;
        state.first_anchor_index = fragment_index;
        state.anchor_end_index = fragment_index;
        x_at_fragment = state.current_x;
    }

    flow_fold_in_fragment(
        &state.line, *fragment, state.run_stack[state.run_depth - 1].total);

    state.current_x = x_at_fragment + fragment_width;

    // Update the anchor tracking.
    if (!(fragment->flags & ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_END))
    {
        state.anchor_end_index = fragment_index + 1;
        state.anchored_width = state.current_x + end_of_run_edge_offsets;
    }

    if (fragment->flags & ALIA_FLOW_FRAGMENT_BREAK_AFTER)
    {
        flow_finalize_line(state, &state.line);
        on_wrap(true);
        flow_reset_line(state);
    }
}

// Get the width of the flow itself for a given width of content. (Padding can
// be negative.)
static float
flow_padded_width(flow_layout_node const& flow, float content_width)
{
    return alia_max(
        0.f, content_width + flow.padding.left + flow.padding.right);
}

// Get the height of the flow itself for a given height of content.
static float
flow_padded_height(flow_layout_node const& flow, float content_height)
{
    return alia_max(
        0.f, content_height + flow.padding.top + flow.padding.bottom);
}

alia_horizontal_requirements
flow_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    (void) main_axis;
    auto& flow = *flow_from_node(node);
    auto& scratch = claim_scratch<flow_scratch>(ctx->scratch);

    // Count the total number of fragments that will be emitted. Note that the
    // layout protocol requires that these functions don't touch the scratch
    // space.
    alia_flow_emission_counts const totals
        = flow_count_content_emissions(ctx, flow);
    scratch.fragment_count = totals.fragment_count;

    // Allocate our fragment array. (Again, note that we are at the start of
    // our scratch space.)
    alia_flow_fragment* fragments = arena_alloc_array<alia_flow_fragment>(
        ctx->scratch, totals.fragment_count);
    // Reserve space for the fragment placements.
    arena_alloc_array<alia_flow_fragment_placement>(
        ctx->scratch, totals.fragment_count);

    // Invoke the children to emit their fragments.
    alia_flow_fragment_emitter emitter
        = {.fragments = fragments,
           .fragment_count = 0,
           .next_flexible_child = &scratch.first_flexible_child};
    flow_emit_content_fragments(ctx, flow, &emitter);

    // Mark the end of the scratch space for this overall node.
    scratch.scratch_end = alia_arena_mark(&ctx->scratch);

    // Compute the maximum widths of any fragment and of any line, and work out
    // what it looks like if it's all on one line. (The latter two have to
    // treat fragments as `process_flow_fragment` does.)
    // TODO: Add a flag that bypasses this computation and allows the flow to
    // be smaller than its largest fragment.
    float max_fragment_width = 0;
    float max_line_width = 0;
    bool have_anchors = false;
    alia_flow_flexible_child* flexible_child = scratch.first_flexible_child;
    alia_flow_layout_run_frame run_stack[ALIA_FLOW_LAYOUT_RUN_STACK_CAPACITY];
    int run_depth = 0;
    alia_flow_layout_run_stack_seed_root(run_stack, &run_depth);
    float current_x = 0.f;
    // The heights of flexible children aren't known yet.
    bool can_be_single_line = scratch.first_flexible_child == nullptr;
    flow_single_line single_line;
    for (int i = 0; i < totals.fragment_count; ++i)
    {
        auto const& fragment = fragments[i];
        switch (fragment.kind)
        {
            case ALIA_FLOW_FRAGMENT_KIND_RUN_PUSH:
                alia_flow_layout_run_push(
                    run_stack, &run_depth, fragment.run.offsets, &current_x);
                break;
            case ALIA_FLOW_FRAGMENT_KIND_RUN_POP:
                alia_flow_layout_run_pop(run_stack, &run_depth, &current_x);
                break;
            case ALIA_FLOW_FRAGMENT_KIND_GAP:
                if (have_anchors)
                {
                    current_x += fragment.gap.gap;
                    single_line.anchored_width
                        = current_x
                        + alia_flow_layout_run_total_right(
                              run_stack, run_depth);
                }
                break;
            case ALIA_FLOW_FRAGMENT_KIND_CONTEXT_PUSH:
                // This can make lines taller than their fragments.
                can_be_single_line = false;
                break;
            case ALIA_FLOW_FRAGMENT_KIND_CONTENT: {
                float min_width = fragment.content.size.x;
                if (fragment.flags & ALIA_FLOW_FRAGMENT_FLEXIBLE)
                {
                    ALIA_ASSERT(
                        flexible_child && flexible_child->fragment_index == i);
                    min_width = flexible_child->min_width;
                    flexible_child->run_padding
                        = alia_flow_layout_content_horizontal_extent(
                            0.f, run_stack, run_depth);
                    flexible_child = flexible_child->next;
                }
                max_fragment_width = alia_max(
                    max_fragment_width,
                    alia_flow_layout_content_horizontal_extent(
                        min_width, run_stack, run_depth));
                if (!have_anchors
                    && (fragment.flags
                        & ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_START))
                {
                    break;
                }
                if (!have_anchors)
                {
                    single_line.first_anchor_index = i;
                    single_line.anchor_end_index = i;
                }
                have_anchors = true;
                current_x += fragment.content.size.x;
                flow_fold_in_fragment(
                    &single_line.line,
                    fragment,
                    run_stack[run_depth - 1].total);
                if (!(fragment.flags
                      & ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_END))
                {
                    single_line.anchor_end_index = i + 1;
                    single_line.anchored_width
                        = current_x
                        + alia_flow_layout_run_total_right(
                              run_stack, run_depth);
                }
                if (!flow_fragment_can_hang(fragment))
                {
                    max_line_width = alia_max(
                        max_line_width,
                        current_x
                            + alia_flow_layout_run_total_right(
                                run_stack, run_depth));
                }
                if (fragment.flags & ALIA_FLOW_FRAGMENT_BREAK_AFTER)
                {
                    have_anchors = false;
                    can_be_single_line = false;
                    current_x = alia_flow_layout_run_line_start_offset(
                        run_stack, run_depth);
                }
                break;
            }
            default:
                break;
        }
    }
    scratch.max_fragment_width = max_fragment_width;
    scratch.max_line_width = alia_max(max_line_width, max_fragment_width);
    if (can_be_single_line && have_anchors)
    {
        single_line.possible = true;
        alia_layout_line_finalize_height(&single_line.line);
        scratch.single_line = single_line;
    }

    return alia_horizontal_requirements{
        .min_size = flow_padded_width(flow, scratch.max_fragment_width),
        .natural_size = flow_padded_width(flow, scratch.max_line_width),
        .growth_factor = alia_resolve_growth_factor(flow.flags)};
}

// Get the width that the flow takes in `available_width` if it doesn't fill
// it.
static float
flow_fitted_width(
    flow_layout_node const& flow,
    flow_scratch const& scratch,
    float available_width)
{
    return alia_layout_fit_size(
        flow_padded_width(flow, scratch.max_fragment_width),
        flow_padded_width(flow, scratch.max_line_width),
        available_width);
}

// Measure the flexible children at the widths that they get when the flow's
// content is `available_width` wide, and complete their fragments. This moves
// the scratch pointer.
static void
flow_measure_flexible_children(
    alia_measurement_context* ctx,
    flow_scratch const& scratch,
    alia_flow_fragment* fragments,
    float available_width)
{
    for (alia_flow_flexible_child const* child = scratch.first_flexible_child;
         child != nullptr;
         child = child->next)
    {
        float const width = alia_layout_fit_size(
            child->min_width,
            child->natural_width,
            available_width - child->run_padding);
        alia_arena_jump(&ctx->scratch, child->scratch);
        alia_vertical_requirements const y
            = alia_measure_vertical(ctx, ALIA_MAIN_AXIS_X, child->node, width);
        alia_flow_fragment& fragment = fragments[child->fragment_index];
        fragment.baseline_role = y.baseline_role;
        fragment.content = alia_layout_content_metrics{
            .size = alia_vec2f_make(width, y.natural_size),
            .ascent = y.ascent,
            .descent = y.descent};
    }
}

// Get the width that's left for the content of a flow that's `width` wide.
static float
flow_content_width(flow_layout_node const& flow, float width)
{
    return width - flow.padding.left - flow.padding.right;
}

// Does all of the flow's content go on a single line?
static bool
flow_has_single_line(flow_scratch const& scratch, float content_width)
{
    return scratch.single_line.possible
        && scratch.max_line_width <= content_width + ALIA_LAYOUT_FIT_TOLERANCE;
}

// Get the ascent that a flow reports if this is its first line.
static float
flow_first_line_ascent(
    alia_layout_flags_t flags, alia_line_requirements const& line)
{
    // If the line is taller than its baseline group, this is where the group
    // lands in it. Content that isn't aligned by its baseline is at the top of
    // the line.
    return line.baseline_role == ALIA_BASELINE_ROLE_ALIGNED
             ? alia_resolve_baseline(
                   flags, line.height, line.ascent, line.descent)
             : line.ascent;
}

static flow_wrapped_size
flow_measure_wrapped_size(
    alia_layout_flags_t flags,
    flow_scratch const& scratch,
    alia_flow_fragment const* fragments,
    float available_width)
{
    if (flow_has_single_line(scratch, available_width))
    {
        alia_line_requirements const& line = scratch.single_line.line;
        return flow_wrapped_size{
            .height = line.height,
            .ascent = flow_first_line_ascent(flags, line),
            .baseline_role = line.baseline_role};
    }

    int const fragment_count = scratch.fragment_count;
    flow_line_wrapper_context wrapper_ctx
        = {.fragments = fragments,
           .fragment_count = fragment_count,
           .available_width = available_width};

    flow_line_wrapper_state state;
    seed_flow_line_wrapper_state(state);

    bool wrapping_has_occurred = false;
    flow_wrapped_size wrapped;
    float current_line_gap = 0;

    auto on_wrap = [&](bool is_explicit_break) {
        (void) is_explicit_break;
        flow_finalize_line(state, &state.line);
        wrapped.height += current_line_gap;
        current_line_gap = state.line_max_line_gap;
        if (!wrapping_has_occurred)
        {
            wrapped.ascent = flow_first_line_ascent(flags, state.line);
            wrapped.baseline_role = state.line.baseline_role;
            wrapping_has_occurred = true;
        }
        wrapped.height += state.line.height;
    };

    for (int i = 0; i < fragment_count; ++i)
        process_flow_fragment(wrapper_ctx, state, &fragments[i], i, on_wrap);
    // A final line without anchors (e.g., after a trailing break) is no line
    // at all, unless it's the only one, in which case the flow still gets
    // its height. (`flow_assign_boxes` has to agree with this.)
    if (state.have_anchors || !wrapping_has_occurred)
        on_wrap(true);
    return wrapped;
}

alia_vertical_requirements
flow_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& flow = *flow_from_node(node);
    auto& scratch = use_scratch<flow_scratch>(ctx->scratch);

    alia_flow_fragment* fragments = arena_alloc_array<alia_flow_fragment>(
        ctx->scratch, scratch.fragment_count);

    auto const assignment = alia_resolve_container_x(
        alia_resolve_alignment_flags(flow.flags, main_axis),
        assigned_width,
        flow_fitted_width(flow, scratch, assigned_width));

    float const content_width = flow_content_width(flow, assignment.size);

    // Most children were already measured when they emitted their fragments,
    // so this has to jump over the scratch space that they'd use. (That also
    // jumps over the fragment placements, which aren't needed here either.)
    flow_measure_flexible_children(ctx, scratch, fragments, content_width);
    alia_arena_jump(&ctx->scratch, scratch.scratch_end);

    auto const wrapped = flow_measure_wrapped_size(
        flow.flags, scratch, fragments, content_width);
    scratch.measured_content_width = content_width;
    scratch.measured_size = wrapped;
    float const height = flow_padded_height(flow, wrapped.height);
    float const ascent = wrapped.ascent + flow.padding.top;

    return alia_vertical_requirements{
        .min_size = height,
        .natural_size = height,
        .growth_factor = alia_resolve_growth_factor(flow.flags),
        .ascent = ascent,
        .descent = height - ascent,
        .baseline_role = alia_resolve_baseline_role(
            flow.flags, main_axis, wrapped.baseline_role)};
}

// position within the fragment stream, along with the runs that are active
// there
struct flow_run_cursor
{
    int index = 0;
    alia_flow_layout_run_frame stack[ALIA_FLOW_LAYOUT_RUN_STACK_CAPACITY];
    int depth = 0;
};

// Place the fragments of a line. The lines have to be placed in order, all
// with the same `cursor`.
static void
flow_place_line(
    alia_flow_fragment const* fragments,
    alia_flow_fragment_placement* placements,
    flow_run_cursor& cursor,
    int first_fragment_index,
    int end_fragment_index,
    alia_vec2f position,
    float baseline,
    float spacer_padding)
{
    alia_flow_layout_replay_run_stack(
        fragments,
        cursor.index,
        first_fragment_index,
        cursor.stack,
        &cursor.depth);
    cursor.index = end_fragment_index;
    position.x
        += alia_flow_layout_run_line_start_offset(cursor.stack, cursor.depth);

    for (int i = first_fragment_index; i < end_fragment_index; ++i)
    {
        alia_flow_fragment const& fragment = fragments[i];
        if (alia_flow_fragment_is_control(&fragment))
        {
            flow_apply_horizontal_control<false>(
                &fragment,
                i == first_fragment_index,
                position.x,
                cursor.stack,
                cursor.depth,
                nullptr);
            placements[i]
                = {.flags = ALIA_FLOW_FRAGMENT_PLACEMENT_SUPPRESSED,
                   .position = {0, 0},
                   .baseline = 0.f};
            continue;
        }

        float const spacer_extra
            = (fragment.flags & ALIA_FLOW_FRAGMENT_EXPANDABLE)
                ? spacer_padding
                : 0.f;

        float const top = cursor.stack[cursor.depth - 1].total.top;
        placements[i]
            = {.flags = i == first_fragment_index
                          ? ALIA_FLOW_FRAGMENT_PLACEMENT_STARTS_LINE
                          : 0u,
               .position = {position.x, position.y + top},
               .baseline = baseline - top};

        position.x += fragment.content.size.x + spacer_extra;
    }
}

// Mark the fragments in the half-open range [start, end) as not being on any
// line.
static void
flow_suppress_fragments(
    alia_flow_fragment_placement* placements, int start, int end)
{
    for (int i = start; i < end; ++i)
    {
        placements[i]
            = {.flags = ALIA_FLOW_FRAGMENT_PLACEMENT_SUPPRESSED,
               .position = {0, 0},
               .baseline = 0.f};
    }
}

// Place a flow's fragments when they all go on a single line.
static void
flow_place_single_line(
    alia_layout_flags_t flags,
    flow_scratch const& scratch,
    alia_flow_fragment const* fragments,
    alia_flow_fragment_placement* placements,
    alia_box content_box)
{
    flow_single_line const& single = scratch.single_line;
    // The line is also the last one, so it's justified as an incomplete line.
    // That never puts space between items, so their number doesn't matter.
    alia_layout_line_justification_spacing const spacing
        = alia_layout_justify_line(
            alia_layout_justify_flags_for_incomplete_line(flags),
            content_box.size.x - single.anchored_width,
            1);

    flow_run_cursor cursor;
    alia_flow_layout_run_stack_seed_root(cursor.stack, &cursor.depth);

    flow_suppress_fragments(placements, 0, single.first_anchor_index);
    flow_place_line(
        fragments,
        placements,
        cursor,
        single.first_anchor_index,
        single.anchor_end_index,
        {content_box.min.x + spacing.before_items, content_box.min.y},
        alia_resolve_baseline(
            flags,
            single.line.height,
            single.line.ascent,
            single.line.descent),
        spacing.between_items);
    flow_suppress_fragments(
        placements, single.anchor_end_index, scratch.fragment_count);
}

// Break a flow's fragments into lines, and place them.
static void
flow_place_lines(
    alia_layout_flags_t flags,
    alia_flow_fragment const* fragments,
    int fragment_count,
    alia_flow_fragment_placement* placements,
    alia_box content_box)
{
    flow_line_wrapper_context wrapper_ctx
        = {.fragments = fragments,
           .fragment_count = fragment_count,
           .available_width = content_box.size.x};

    flow_line_wrapper_state state;
    seed_flow_line_wrapper_state(state);

    flow_run_cursor cursor;
    alia_flow_layout_run_stack_seed_root(cursor.stack, &cursor.depth);

    float current_y = content_box.min.y;
    float current_line_gap = 0;

    int first_suppressed_fragment_index = 0;

    auto on_wrap = [&](bool is_explicit_break) {
        flow_finalize_line(state, &state.line);
        current_y += current_line_gap;
        current_line_gap = state.line_max_line_gap;

        flow_suppress_fragments(
            placements,
            first_suppressed_fragment_index,
            state.first_anchor_index);

        // Count the number of expandable fragments on the line.
        int expandable_count = 0;
        for (int i = state.first_anchor_index; i < state.anchor_end_index; ++i)
        {
            if (fragments[i].flags & ALIA_FLOW_FRAGMENT_EXPANDABLE)
            {
                ALIA_ASSERT(!alia_flow_fragment_is_control(&fragments[i]));
                ++expandable_count;
            }
        }

        alia_layout_line_justification_spacing line_spacing
            = alia_layout_justify_line(
                is_explicit_break
                    ? alia_layout_justify_flags_for_incomplete_line(flags)
                    : flags,
                content_box.size.x - state.anchored_width,
                // +1 because this parameter represents the number of items,
                // not the expandable spaces between them.
                expandable_count + 1);

        float const line_baseline = alia_resolve_baseline(
            flags, state.line.height, state.line.ascent, state.line.descent);

        flow_place_line(
            fragments,
            placements,
            cursor,
            state.first_anchor_index,
            state.anchor_end_index,
            {content_box.min.x + line_spacing.before_items, current_y},
            line_baseline,
            line_spacing.between_items);

        first_suppressed_fragment_index = state.anchor_end_index;

        current_y += state.line.height;
    };

    for (int i = 0; i < fragment_count; ++i)
        process_flow_fragment(wrapper_ctx, state, &fragments[i], i, on_wrap);
    // Process the final line. If nothing anchors it, there's nothing to place
    // on it. (Its fragments are all suppressed below.)
    if (state.have_anchors)
        on_wrap(true);

    flow_suppress_fragments(
        placements, first_suppressed_fragment_index, fragment_count);
}

void
flow_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& flow = *flow_from_node(node);
    auto& scratch = use_scratch<flow_scratch>(ctx->scratch);

    alia_flow_fragment* fragments = arena_alloc_array<alia_flow_fragment>(
        ctx->scratch, scratch.fragment_count);
    alia_flow_fragment_placement* placements
        = arena_alloc_array<alia_flow_fragment_placement>(
            ctx->scratch, scratch.fragment_count);

    alia_layout_flags_t const flags
        = alia_resolve_alignment_flags(flow.flags, main_axis);
    auto const x_placement = alia_resolve_container_x(
        flags, box.size.x, flow_fitted_width(flow, scratch, box.size.x));
    // Wrap at the assigned width before resolving Y so the flow's own
    // alignment uses its actual height.
    float const content_width = flow_content_width(flow, x_placement.size);
    auto const wrapped
        = content_width == scratch.measured_content_width
            ? scratch.measured_size
            : flow_measure_wrapped_size(
                  flow.flags, scratch, fragments, content_width);
    auto const y_placement = alia_resolve_container_y(
        flags,
        box.size.y,
        baseline,
        flow_padded_height(flow, wrapped.height),
        wrapped.ascent + flow.padding.top);
    alia_box const outer_box
        = {{box.min.x + x_placement.offset, box.min.y + y_placement.offset},
           {x_placement.size, y_placement.size}};
    alia_box const content_box = alia_box_shrink(outer_box, flow.padding);

    if ((flow.flags & ALIA_REPORT_BOX) != 0)
    {
        *arena_alloc<uint32_t>(ctx->arena) = 1;
        *arena_alloc<alia_box>(ctx->arena) = outer_box;
    }

    if (flow_has_single_line(scratch, content_width))
    {
        flow_place_single_line(
            flow.flags, scratch, fragments, placements, content_box);
    }
    else
    {
        flow_place_lines(
            flow.flags,
            fragments,
            scratch.fragment_count,
            placements,
            content_box);
    }

    alia_flow_fragment_reader reader
        = {.fragments = fragments,
           .placements = placements,
           .fragment_count = scratch.fragment_count,
           .index = 0};
    flow_read_content_placements(ctx, flow, &reader);
}

// FLOW PROTOCOL - This is how a nested flow takes part in an outer one.

alia_flow_emission_counts
flow_count_flow_emissions(
    alia_measurement_context* ctx, alia_layout_node* node)
{
    auto& flow = *flow_from_node(node);
    alia_flow_emission_counts const counts
        = flow_count_content_emissions(ctx, flow);
    return flow_needs_run_scope(flow)
             ? alia_flow_emission_counts_with_run_scope(counts)
             : counts;
}

void
flow_emit_flow_fragments(
    alia_measurement_context* ctx,
    alia_layout_node* node,
    alia_flow_fragment_emitter* emitter)
{
    auto& flow = *flow_from_node(node);
    if (flow_needs_run_scope(flow))
        alia_flow_emit_run_push_control(emitter, flow.padding);
    flow_emit_content_fragments(ctx, flow, emitter);
    if (flow_needs_run_scope(flow))
        alia_flow_emit_run_pop_control(emitter);
}

// Call `fn` with each box that a run occupies. There's one for each line that
// it has content on. `start` is the index of the run's push control.
template<class Fn>
static void
flow_for_each_run_box(
    alia_flow_fragment const* fragments,
    alia_flow_fragment_placement const* placements,
    int start,
    Fn&& fn)
{
    alia_box line_box = {};
    bool have_line = false;
    auto flush_line = [&]() {
        if (have_line)
            fn(line_box);
        have_line = false;
    };

    // This only tracks the runs from this one inward, so the totals are the
    // distances from the content to the edges of this run.
    alia_flow_layout_run_frame stack[ALIA_FLOW_LAYOUT_RUN_STACK_CAPACITY];
    int depth = 0;
    alia_flow_layout_run_stack_seed_root(stack, &depth);

    int i = start;
    do
    {
        alia_flow_fragment const& fragment = fragments[i];
        alia_flow_fragment_placement const& placement = placements[i];
        alia_flow_layout_replay_run_stack(fragments, i, i + 1, stack, &depth);
        ++i;

        if (alia_flow_fragment_is_control(&fragment)
            || (placement.flags & ALIA_FLOW_FRAGMENT_PLACEMENT_SUPPRESSED)
                   != 0)
        {
            continue;
        }

        if ((placement.flags & ALIA_FLOW_FRAGMENT_PLACEMENT_STARTS_LINE) != 0)
            flush_line();

        if ((fragment.flags & ALIA_FLOW_FRAGMENT_OMIT_FROM_BOUNDS) != 0)
            continue;

        alia_flow_fragment_content_payload const& content = fragment.content;
        // Content that isn't aligned by its baseline is at the top of the
        // line.
        float const y_offset
            = fragment.baseline_role == ALIA_BASELINE_ROLE_ALIGNED
                ? placement.baseline - content.ascent
                : 0.f;
        alia_box const box = alia_box_expand(
            alia_box{
                placement.position + alia_vec2f{0.f, y_offset}, content.size},
            stack[depth - 1].total);
        line_box = have_line ? alia_box_union(line_box, box) : box;
        have_line = true;
    } while (depth > 1);

    flush_line();
}

// Report the boxes that a run occupies (see `flow_for_each_run_box`).
static void
flow_report_run_boxes(
    alia_placement_context* ctx,
    alia_flow_fragment const* fragments,
    alia_flow_fragment_placement const* placements,
    int start)
{
    // The boxes are read as an array, so they have to be allocated together,
    // which means counting them first.
    uint32_t box_count = 0;
    flow_for_each_run_box(
        fragments, placements, start, [&](alia_box const&) { ++box_count; });

    *arena_alloc<uint32_t>(ctx->arena) = box_count;
    alia_box* next_box = arena_alloc_array<alia_box>(ctx->arena, box_count);
    flow_for_each_run_box(
        fragments, placements, start, [&](alia_box const& box) {
            *next_box++ = box;
        });
}

void
flow_read_fragment_placements(
    alia_placement_context* ctx,
    alia_layout_node* node,
    alia_flow_fragment_reader* reader)
{
    auto& flow = *flow_from_node(node);
    if ((flow.flags & ALIA_REPORT_BOX) != 0)
    {
        flow_report_run_boxes(
            ctx, reader->fragments, reader->placements, reader->index);
    }
    if (flow_needs_run_scope(flow))
        alia_layout_skip_flow_run_push_fragment(reader);
    flow_read_content_placements(ctx, flow, reader);
    if (flow_needs_run_scope(flow))
        alia_layout_skip_flow_run_pop_fragment(reader);
}

alia_layout_node_vtable flow_vtable = {
    flow_measure_horizontal,
    flow_measure_vertical,
    flow_assign_boxes,
    flow_count_flow_emissions,
    flow_emit_flow_fragments,
    flow_read_fragment_placements,
};

} // namespace alia

extern "C" {

struct alia_layout_flow_scope
{
    alia::flow_layout_node* node;
};

void
alia_layout_flow_begin(
    alia_ui_context* ctx,
    alia_layout_flags_t flags,
    alia_edge_offsets padding,
    float gap,
    float line_gap,
    float minimum_line_height)
{
    if (alia::is_refresh_event(*ctx))
    {
        auto& scope
            = alia::stack_push<alia_layout_flow_scope>(alia_ctx_kernel(ctx));
        auto& emission = alia_ctx_layout(ctx)->emission;
        auto* node = alia::arena_alloc<alia::flow_layout_node>(emission.arena);
        scope.node = node;
        new (node) alia::flow_layout_node{
            .base = {.vtable = &alia::flow_vtable, .next_sibling = 0},
            .flags = flags,
            .first_child = 0,
            .gap = alia_px(ctx, gap),
            .line_gap = alia_px(ctx, line_gap),
            .minimum_line_height = alia_px(ctx, minimum_line_height),
            .padding
            = alia_edge_offsets_scale(padding, alia_ctx_geometry(ctx)->scale)};
        alia_layout_container_activate(ctx, alia::flow_as_container(node));
    }
}

void
alia_layout_flow_end(alia_ui_context* ctx)
{
    if (alia::is_refresh_event(*ctx))
    {
        auto& scope
            = alia::stack_pop<alia_layout_flow_scope>(alia_ctx_kernel(ctx));
        alia_layout_container_deactivate(
            ctx, alia::flow_as_container(scope.node));
    }
}

} // extern "C"
