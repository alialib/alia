#pragma once

#include <alia/abi/kernel/events.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/work.h>
#include <alia/ui/system/object.h>

namespace alia {

alia_nanosecond_count
steady_clock_now_ns();

// Deliver an event for each timer that can fire now. Return true if any
// were delivered.
bool
deliver_due_timers(ui_system& ui);

bool
evaluate_refresh_hook_policy(ui_system& ui, alia_ui_refresh_hook_policy mode);

void
apply_refresh_hook_policy(ui_system& ui, alia_ui_refresh_hook_policy mode);

void
run_layout_resolve(ui_system& ui);

// Bring the drawn display list and the hot element up to date at the end of
// an update.
void
finalize_update(ui_system& ui);

void
update_hot_from_pointer(ui_system& ui);

void
deliver_queued_event(ui_system& ui, alia_event& event);

bool
drain_one_queued_event(ui_system& ui);

void
drain_event_queue(ui_system& ui);

} // namespace alia
