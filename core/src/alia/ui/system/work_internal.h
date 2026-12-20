#pragma once

#include <alia/abi/kernel/events.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/work.h>
#include <alia/ui/system/object.h>

namespace alia {

// Deliver an event for each timer that can fire now. Return true if any
// were delivered.
bool
deliver_due_timers(ui_system& ui);

// Determine if `ui` needs a refresh before the next input event or draw. This
// depends on its state tracking mode (see `alia_ui_state_tracking`).
bool
needs_refresh(ui_system& ui);

// Refresh `ui` if it needs it (see `needs_refresh`).
void
refresh_if_needed(ui_system& ui);

// Check (in development builds) that the most recent refresh of `ui`
// completed, since the caller is about to read its output.
void
check_refresh_complete(ui_system& ui);

void
run_layout_resolve(ui_system& ui);

// Bring the drawn display list and the element under the pointer up to date at
// the end of an update.
void
finalize_update(ui_system& ui);

void
update_element_under_pointer(ui_system& ui);

void
deliver_queued_event(ui_system& ui, alia_event& event);

bool
drain_one_queued_event(ui_system& ui);

void
drain_event_queue(ui_system& ui);

} // namespace alia
