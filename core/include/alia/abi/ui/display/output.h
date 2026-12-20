#ifndef ALIA_ABI_UI_DISPLAY_OUTPUT_H
#define ALIA_ABI_UI_DISPLAY_OUTPUT_H

#include <alia/abi/kernel/routing.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/input/constants.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_display_list_builder alia_display_list_builder;

// why the system chose the cursor target for an output pass
typedef uint8_t alia_cursor_reason_t;

enum
{
    ALIA_CURSOR_REASON_NONE = 0,
    // element is hovered (under the pointer, with nothing captured)
    ALIA_CURSOR_REASON_HOVER = 1,
    // element has pointer capture
    ALIA_CURSOR_REASON_CAPTURE = 2,
};

// `alia_output_context` holds the state of an output pass. The OUTPUT event
// only says that an output pass is running. Everything that the pass works
// with is here, and it's available through `alia_ctx_output`.
typedef struct alia_output_context
{
    // flags for this pass - These are normalized so that DRAW implies
    // ELEMENTS.
    alia_output_flags_t flags;
    // why `cursor_target` was chosen
    alia_cursor_reason_t cursor_reason;
    // cursor requested by the cursor target - This is filled in during the
    // pass and applied afterward.
    alia_cursor_t cursor;
    // element that owns the mouse cursor for this pass - The system sets this
    // according to what has capture and what is under the pointer. It's only
    // set in passes that output draw commands, since the cursor is only
    // applied after those.
    alia_element_id cursor_target;
    // display list builder (private to the core)
    alia_display_list_builder* builder;
} alia_output_context;

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DISPLAY_OUTPUT_H */
