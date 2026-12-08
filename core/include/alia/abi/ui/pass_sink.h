#ifndef ALIA_ABI_UI_PASS_SINK_H
#define ALIA_ABI_UI_PASS_SINK_H

#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/display/surface.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_ui_system alia_ui_system;

// The following lists the kinds of passes that the UI system reports to its
// pass sink.
#define ALIA_PASS_KINDS(X)                                                    \
    X(REFRESH,                                                                \
      "refresh",                                                              \
      "one refresh pass of a (possibly multi-pass) refresh")                  \
    X(EVENT, "event", "delivery of one event")                                \
    X(LAYOUT, "layout", "resolution of the layout")                           \
    X(OUTPUT, "output", "building of the display list")                       \
    X(RENDER, "render", "rendering of one surface")

#define ALIA_DEFINE_PASS_KIND(name, label, description) ALIA_PASS_KIND_##name,
typedef enum alia_pass_kind
{
    ALIA_PASS_KINDS(ALIA_DEFINE_PASS_KIND) ALIA_PASS_KIND_COUNT
} alia_pass_kind;
#undef ALIA_DEFINE_PASS_KIND

// Get the short label for a pass kind (as a static string). This is "unknown"
// for a value outside the enum, so it's safe to call on any record's kind.
char const*
alia_pass_kind_label(alia_pass_kind kind);

// record of one timed pass within a frame
typedef struct alia_pass_record
{
    // readings of the steady clock (`alia_steady_clock_now`) at the start and
    // end of the pass
    alia_nanosecond_count start;
    alia_nanosecond_count end;
    // kind of pass - This holds an `alia_pass_kind` value.
    uint8_t kind;
    union
    {
        struct
        {
            // 0-based index among the passes of the enclosing refresh
            uint8_t index;
            bool incomplete;
        } refresh;
        struct
        {
            alia_event_type type;
            alia_element_id target;
        } event;
        struct
        {
            // flags of the output pass
            alia_output_flags_t flags;
            uint32_t scope_count;
            uint32_t command_count;
            uint32_t element_count;
        } output;
        struct
        {
            // index of the surface within the display list
            uint32_t surface;
            // kind of the surface
            alia_surface_kind kind;
        } render;
    };
} alia_pass_record;

// optional sink for records of the passes that a UI system runs - All
// callbacks may be NULL. The UI system reports its passes through `record`.
// The host marks where frames begin and end, since it's the host that decides
// when work happens. Passes that run outside of a frame are still reported,
// and what to do with them is up to the sink.
typedef struct alia_ui_pass_sink
{
    void* user;
    void (*frame_begin)(void* user);
    void (*frame_end)(void* user);
    void (*record)(void* user, alia_pass_record const* record);
} alia_ui_pass_sink;

// Install or clear the pass sink. `sink` may be NULL, in which case the UI
// system skips all work related to recording passes (including reading the
// clock). The pointed-to sink must remain valid as long as it's installed.
void
alia_ui_set_pass_sink(alia_ui_system* ui, alia_ui_pass_sink const* sink);

// Get the installed pass sink, or NULL if there is none.
alia_ui_pass_sink const*
alia_ui_get_pass_sink(alia_ui_system const* ui);

// Mark the beginning of a frame in the pass sink (if one is installed).
void
alia_ui_pass_sink_frame_begin(alia_ui_system* ui);

// Mark the end of a frame in the pass sink (if one is installed).
void
alia_ui_pass_sink_frame_end(alia_ui_system* ui);

// Report `record` to the pass sink (if one is installed). Hosts can use this
// to record their own work.
void
alia_ui_pass_sink_record(alia_ui_system* ui, alia_pass_record const* record);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_PASS_SINK_H */
