#ifndef ALIA_ABI_UI_LAYOUT_PROTOCOL_H
#define ALIA_ABI_UI_LAYOUT_PROTOCOL_H

#include <alia/abi/base/arena.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/ui/layout/metrics.h>

// Layout resolution consists of three phases:
// 1. Measure horizontal requirements.
// 2. Estimate widths and measure resulting vertical requirements.
// 3. Assign 2D boxes.
//
// All passes start at the root node and recurse through descendants. The
// scratch space is used to store intermediate results. Each pass starts with
// the scratch allocator reset to the start of the scratch space, but the data
// itself is preserved across passes within a single layout resolution. Each
// pass is required to walk the tree in the same order as the previous pass.
// (i.e., Individual nodes must (re-)allocate the same data every pass, in the
// same order, and they must recursively visit each child in the same order.)
//
// Note that nodes may be invoked multiple times in phase #2 if the
// parent/caller wants to measure the results for different widths. This is
// rare and the caller is responsible for ensuring that the node sees the same
// scratch offset each time. Phase #3 is only invoked once on an individual
// node during a layout resolution, but the width that's assigned may be
// different from the one that was last used to measure. (This is also
// unusual.)

ALIA_EXTERN_C_BEGIN

typedef struct alia_layout_node_vtable alia_layout_node_vtable;

typedef struct alia_layout_node
{
    alia_layout_node_vtable* vtable;
    struct alia_layout_node* next_sibling;
} alia_layout_node;

typedef struct alia_horizontal_requirements
{
    float min_size;
    // size that the node would like if there's room - This is never less than
    // `min_size`. A node that can't shrink reports the same value for both.
    float natural_size;
    float growth_factor;
} alia_horizontal_requirements;

// what a node's baseline means to its parent - A node can have a baseline
// without being aligned by it (e.g., text that's centered in a row). Its
// parent then ignores the baseline in lining up its children, but it can still
// use it as its own.
typedef uint8_t alia_baseline_role;
// The node has no baseline. (Its ascent and descent mean nothing.)
#define ALIA_BASELINE_ROLE_NONE ((alia_baseline_role) 0)
// The node has a baseline, but it isn't aligned by it.
#define ALIA_BASELINE_ROLE_AVAILABLE ((alia_baseline_role) 1)
// The node is aligned by its baseline.
#define ALIA_BASELINE_ROLE_ALIGNED ((alia_baseline_role) 2)

typedef struct alia_vertical_requirements
{
    float min_size;
    // size that the node would like at its assigned width, if there's room -
    // This is never less than `min_size`.
    float natural_size;
    float growth_factor;
    // distances from the baseline to the edges of the node (at its natural
    // size) - A node that's aligned by its baseline can't shrink without
    // invalidating these, so it reports its natural size as its minimum.
    float ascent;
    float descent;
    alia_baseline_role baseline_role;
} alia_vertical_requirements;

typedef struct alia_placement_context
{
    alia_bump_allocator scratch;
    alia_bump_allocator arena;
} alia_placement_context;

typedef struct alia_measurement_context
{
    alia_bump_allocator scratch;
    // If this is set, we are measuring the preferred size of the tree rather
    // than the minimum size.
    bool measure_preferred_size;
} alia_measurement_context;

typedef struct alia_line_requirements
{
    // height that the line's children need and the height that they'd like
    float height;
    float natural_height;
    // the largest ascent and descent of the children that are aligned by their
    // baselines - If there are none, these are from the first child that has a
    // baseline.
    float ascent;
    float descent;
    // strongest role of any child
    alia_baseline_role baseline_role;
} alia_line_requirements;

typedef struct alia_flow_emission_counts
{
    int fragment_count;
} alia_flow_emission_counts;

typedef uint16_t alia_flow_fragment_flags;

typedef uint8_t alia_flow_fragment_kind;

// Resolution within a flow layout container uses a different protocol
// involving a single stream of fragments. (Nested flows inject their fragments
// into the same stream. Non-flow containers are emitted as single fragments.)

// flow fragment kinds:
// `X(value, name)`
#define ALIA_FLOW_FRAGMENT_KINDS(X)                                           \
    /* CONTENT: a measurable/placable item (text token, leaf box, etc.) */    \
    X(0, CONTENT)                                                             \
    /* GAP: horizontal space between flow children */                         \
    X(1, GAP)                                                                 \
    /* CONTEXT_PUSH / CONTEXT_POP: push/pop - Nested flows emit these to */   \
    /* mark their scope within the stack of `line_gap` and */                 \
    /* `minimum_line_height` properties. */                                   \
    X(2, CONTEXT_PUSH)                                                        \
    X(3, CONTEXT_POP)                                                         \
    /* RUN_PUSH / RUN_POP: run scoping - Nested flows with padding emit */    \
    /* these around their content. The flow that does the layout applies */   \
    /* the padding, so the content's own fragments don't include it. */       \
    X(4, RUN_PUSH)                                                            \
    X(5, RUN_POP)

// clang-format off
enum
{
    #define X(value, name) ALIA_FLOW_FRAGMENT_KIND_##name = value,
    ALIA_FLOW_FRAGMENT_KINDS(X)
    #undef X
};
// clang-format on

// content fragment flags
// `X(value, name)`
#define ALIA_FLOW_FRAGMENT_FLAGS(X)                                           \
    X((1u << 0), OMIT_FROM_BOUNDS)                                            \
    X((1u << 1), EXPANDABLE)                                                  \
    X((1u << 2), SUPPRESS_AT_LINE_START)                                      \
    X((1u << 3), SUPPRESS_AT_LINE_END)                                        \
    X((1u << 4), BREAK_AFTER)                                                 \
    /* FLEXIBLE: The fragment is for a child whose width depends on the */    \
    /* width of the flow (see `alia_flow_flexible_child`). */                 \
    X((1u << 5), FLEXIBLE)

// clang-format off
enum
{
    #define X(value, name) ALIA_FLOW_FRAGMENT_##name = value,
    ALIA_FLOW_FRAGMENT_FLAGS(X)
    #undef X

    ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_EDGES =
        ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_START |
        ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_END
};
// clang-format on

// Non-content "control" fragments carry these flags in addition to their kind.
// Layout treats them as non-anchors and omits them from bounds scans.
#define ALIA_FLOW_FRAGMENT_CONTROL_BASE_FLAGS                                 \
    (ALIA_FLOW_FRAGMENT_OMIT_FROM_BOUNDS                                      \
     | ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_START                              \
     | ALIA_FLOW_FRAGMENT_SUPPRESS_AT_LINE_END)

typedef alia_layout_content_metrics alia_flow_fragment_content_payload;

typedef struct alia_flow_fragment_gap_payload
{
    float gap;
} alia_flow_fragment_gap_payload;

typedef struct alia_flow_fragment_context_payload
{
    float line_gap;
    float minimum_line_height;
} alia_flow_fragment_context_payload;

typedef struct alia_flow_fragment_run_payload
{
    alia_edge_offsets offsets;
} alia_flow_fragment_run_payload;

typedef struct alia_flow_fragment
{
    alia_flow_fragment_flags flags;
    alia_flow_fragment_kind kind;
    // role of the content's baseline (if this is content)
    alia_baseline_role baseline_role;
    union
    {
        alia_flow_fragment_content_payload content;
        alia_flow_fragment_gap_payload gap;
        alia_flow_fragment_context_payload context;
        alia_flow_fragment_run_payload run;
    };
} alia_flow_fragment;

// `alia_flow_flexible_child` represents a child that a flow places as a single
// fragment, but whose minimum and natural widths differ. It gets its natural
// width, limited to the width of the flow, so its height can't be measured
// until the flow knows its own width. Until then, its fragment has its natural
// width and no height.
//
// These live in the layout scratch space, after that of the child itself.
typedef struct alia_flow_flexible_child
{
    alia_layout_node* node;
    // where the child's scratch space starts
    alia_arena_marker scratch;
    float min_width;
    float natural_width;
    // total horizontal padding of the runs that the child is in - The flow
    // fills this in.
    float run_padding;
    int fragment_index;
    // next one within the same flow, in the same order as their fragments
    struct alia_flow_flexible_child* next;
} alia_flow_flexible_child;

typedef struct alia_flow_fragment_emitter
{
    alia_flow_fragment* fragments;
    // number of fragments emitted so far
    int fragment_count;
    // where to link in the next flexible child
    alia_flow_flexible_child** next_flexible_child;
} alia_flow_fragment_emitter;

typedef uint32_t alia_flow_fragment_placement_flags;
#define ALIA_FLOW_FRAGMENT_PLACEMENT_FLAGS(X)                                 \
    /* SUPPRESSED: The fragment isn't on any line, so it has no position. */  \
    X((1u << 0), SUPPRESSED)                                                  \
    /* STARTS_LINE: The fragment is the first one on its line. */             \
    X((1u << 1), STARTS_LINE)

// clang-format off
enum
{
    #define X(value, name) ALIA_FLOW_FRAGMENT_PLACEMENT_##name = value,
    ALIA_FLOW_FRAGMENT_PLACEMENT_FLAGS(X)
    #undef X
};
// clang-format on

typedef struct alia_flow_fragment_placement
{
    alia_flow_fragment_placement_flags flags;
    // upper left corner of the space for the fragment (inside the padding of
    // any runs that it's in)
    alia_vec2f position;
    // baseline of the line, relative to `position`
    float baseline;
} alia_flow_fragment_placement;

typedef struct alia_flow_fragment_reader
{
    alia_flow_fragment const* fragments;
    alia_flow_fragment_placement const* placements;
    int fragment_count;
    int index;
} alia_flow_fragment_reader;

typedef uint8_t alia_main_axis_index;
#define ALIA_MAIN_AXIS_X 3
#define ALIA_MAIN_AXIS_Y 6

typedef struct alia_layout_node_vtable
{
    alia_horizontal_requirements (*measure_horizontal)(
        alia_measurement_context* ctx,
        alia_main_axis_index main_axis,
        alia_layout_node* node);

    alia_vertical_requirements (*measure_vertical)(
        alia_measurement_context* ctx,
        alia_main_axis_index main_axis,
        alia_layout_node* node,
        float assigned_width);

    void (*assign_boxes)(
        alia_placement_context* ctx,
        alia_main_axis_index main_axis,
        alia_layout_node* node,
        alia_box box,
        float baseline);

    // NOTE: This shouldn't move the scratch pointer.
    alia_flow_emission_counts (*count_flow_emissions)(
        alia_measurement_context* ctx, alia_layout_node* node);

    void (*emit_flow_fragments)(
        alia_measurement_context* ctx,
        alia_layout_node* node,
        alia_flow_fragment_emitter* emitter);

    void (*read_fragment_placements)(
        alia_placement_context* ctx,
        alia_layout_node* node,
        alia_flow_fragment_reader* reader);

} alia_layout_node_vtable;

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_LAYOUT_PROTOCOL_H */
