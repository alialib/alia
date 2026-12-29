#include <alia/abi/base/clock.h>
#include <alia/abi/panic.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/layout/system.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/work.h>
#include <alia/impl/events.hpp>
#include <alia/kernel/flow/dispatch.h>
#include <alia/kernel/timing.h>
#include <alia/ui/pass_sink_internal.h>
#include <alia/ui/system/internal_api.h>
#include <alia/ui/system/work_internal.h>

using namespace alia;
using namespace alia::operators;

namespace alia {

namespace {

alia_element_id
get_mouse_target(alia_ui_system* ui)
{
    return alia_element_id_is_valid(ui->input.element_with_capture)
             ? ui->input.element_with_capture
             : ui->input.element_under_pointer;
}

void
apply_pointer_state_from_event(alia_ui_system& ui, alia_event const& ev)
{
    switch (ev.type)
    {
        case ALIA_EVENT_MOUSE_MOTION: {
            auto const& m = as_mouse_motion_event(ev);
            ui.input.mouse_position = {m.x, m.y};
            ui.input.mouse_inside_window = true;
            break;
        }
        case ALIA_EVENT_MOUSE_PRESS: {
            auto const& b = as_mouse_press_event(ev);
            ui.input.mouse_position = {b.x, b.y};
            ui.input.mouse_inside_window = true;
            break;
        }
        case ALIA_EVENT_MOUSE_RELEASE: {
            auto const& b = as_mouse_release_event(ev);
            ui.input.mouse_position = {b.x, b.y};
            ui.input.mouse_inside_window = true;
            break;
        }
        case ALIA_EVENT_DOUBLE_CLICK: {
            auto const& b = as_double_click_event(ev);
            ui.input.mouse_position = {b.x, b.y};
            ui.input.mouse_inside_window = true;
            break;
        }
        // Scroll input carries its own position, since the pointer may not
        // have reported moving there first (e.g., after content moved under
        // it, or when a platform reports the wheel without a motion event).
        case ALIA_EVENT_SCROLL_INPUT: {
            auto const& s = as_scroll_input_event(ev);
            ui.input.mouse_position = s.position;
            ui.input.mouse_inside_window = true;
            break;
        }
        default:
            break;
    }
}

} // namespace

bool
needs_refresh(ui_system& ui)
{
    // When the app's state is untracked, it could have changed at any time.
    return ui.state_tracking == ALIA_UI_STATE_UNTRACKED || ui.kernel.dirty;
}

void
refresh_if_needed(ui_system& ui)
{
    if (needs_refresh(ui))
        refresh_system(ui);
}

void
check_refresh_complete(ui_system& ui)
{
#if ALIA_DEVELOPMENT
    if (!ui.refresh_complete)
    {
        char const* const message
            = "The output of an incomplete refresh was read (e.g., by layout "
              "or a display list build) before a refresh completed";
        alia_panic_info const info = {
            .reason = ALIA_PANIC_API_MISUSE,
            .subsystem = "ui",
            .msg = message,
        };
        alia_panic_now(&info);
    }
#else
    (void) ui;
#endif
}

void
run_layout_resolve(ui_system& ui)
{
    check_refresh_complete(ui);
    alia::pass_record_builder pass(ui, ALIA_PASS_KIND_LAYOUT);
    alia_layout_system_resolve(
        &ui.layout, alia_vec2i_to_vec2f(ui.surface_size));
}

void
update_element_under_pointer(ui_system& ui)
{
    if (ui.input.mouse_inside_window)
    {
        alia_mouse_hit_test_result hit{};
        alia_ui_mouse_hit_test(
            &ui, ui.input.mouse_position.x, ui.input.mouse_position.y, &hit);
        if (alia_element_id_is_valid(hit.target.id))
            set_element_under_pointer(ui, hit.target.id);
        else
            set_element_under_pointer(ui, alia_element_id{});
    }
    else
    {
        set_element_under_pointer(ui, alia_element_id{});
    }
}

void
deliver_queued_event(ui_system& ui, alia_event& ev)
{
    switch (ev.type)
    {
        case ALIA_EVENT_MOUSE_MOTION:
            dispatch_targeted_event(ui, ev, get_mouse_target(&ui));
            if (ui.input.mouse_button_state != 0)
                ui.input.dragging = true;
            break;

        case ALIA_EVENT_MOUSE_PRESS: {
            auto target = get_mouse_target(&ui);
            if (alia_element_id_is_valid(target))
                dispatch_targeted_event(ui, ev, target);
            auto const& b = as_mouse_press_event(ev);
            ui.input.last_mouse_press_time[unsigned(b.button)]
                = ui.kernel.tick_count;
            ui.input.mouse_button_state |= 1 << unsigned(b.button);
            ui.input.keyboard_interaction = false;
            break;
        }

        case ALIA_EVENT_MOUSE_RELEASE: {
            auto target = get_mouse_target(&ui);
            if (alia_element_id_is_valid(target))
                dispatch_targeted_event(ui, ev, target);
            auto const& b = as_mouse_release_event(ev);
            ui.input.mouse_button_state &= ~(1 << unsigned(b.button));
            if (ui.input.mouse_button_state == 0)
            {
                set_element_with_capture(ui, alia_element_id{});
                ui.input.dragging = false;
            }
            break;
        }

        case ALIA_EVENT_DOUBLE_CLICK: {
            auto target = get_mouse_target(&ui);
            if (alia_element_id_is_valid(target))
                dispatch_targeted_event(ui, ev, target);
            auto const& b = as_double_click_event(ev);
            ui.input.mouse_button_state |= 1 << unsigned(b.button);
            ui.input.keyboard_interaction = false;
            break;
        }

        case ALIA_EVENT_SCROLL_INPUT: {
            alia_scroll_input_hit_test_result hit{};
            alia_ui_scroll_input_hit_test(
                &ui,
                ui.input.mouse_position.x,
                ui.input.mouse_position.y,
                &hit);
            if (alia_element_id_is_valid(hit.target.id))
                dispatch_targeted_event(ui, ev, hit.target.id);
            break;
        }

        case ALIA_EVENT_KEY_PRESS:
            dispatch_targeted_event(ui, ev, ui.input.element_with_focus);
            if (!as_key_press_event(ev).acknowledged)
            {
                alia_key_input const& k = as_key_press_event(ev);
                alia_event global = alia_make_global_key_press_event(
                    {.key = k.key, .acknowledged = false});
                dispatch_event(ui, global);
            }
            break;

        case ALIA_EVENT_GLOBAL_KEY_PRESS:
            dispatch_event(ui, ev);
            break;

        case ALIA_EVENT_KEY_RELEASE:
            dispatch_targeted_event(ui, ev, ui.input.element_with_focus);
            if (!as_key_release_event(ev).acknowledged)
            {
                alia_key_input const& k = as_key_release_event(ev);
                alia_event global = alia_make_global_key_release_event(
                    {.key = k.key, .acknowledged = false});
                dispatch_event(ui, global);
            }
            break;

        case ALIA_EVENT_GLOBAL_KEY_RELEASE:
            dispatch_event(ui, ev);
            break;

        default:
            break;
    }
}

bool
drain_one_queued_event(ui_system& ui)
{
    if (ui.event_queue.empty())
        return false;

    alia_event ev = ui.event_queue.front();
    ui.event_queue.pop_front();

    refresh_if_needed(ui);
    run_layout_resolve(ui);
    // Hit testing and event delivery need elements that reflect everything
    // that previous events changed.
    build_display_list(ui, ALIA_OUTPUT_ELEMENTS);

    apply_pointer_state_from_event(ui, ev);
    update_element_under_pointer(ui);
    {
        alia::pass_record_builder pass(ui, ALIA_PASS_KIND_EVENT);
        deliver_queued_event(ui, ev);
        if (pass.active())
        {
            pass.record.event.type = ev.type;
            pass.record.event.target = ev.target;
        }
    }

    return true;
}

void
drain_event_queue(ui_system& ui)
{
    while (drain_one_queued_event(ui))
        ;
}

void
finalize_update(ui_system& ui)
{
    refresh_if_needed(ui);
    run_layout_resolve(ui);

    // Speculatively build the display list (elements and draw commands)
    // assuming that the element under the pointer hasn't changed. Building
    // synchronizes the native layer, so hit-testing afterward confirms the
    // guess. If it was wrong, build it again so that hover styling matches
    // what's under the pointer.
    alia_element_id const under_pointer_before
        = ui.input.element_under_pointer;
    build_display_list(ui, ALIA_OUTPUT_DRAW);
    update_element_under_pointer(ui);
    if (!alia_element_id_equal(
            under_pointer_before, ui.input.element_under_pointer))
        build_display_list(ui, ALIA_OUTPUT_DRAW);
}

} // namespace alia

extern "C" {

void
alia_ui_system_poll_clock(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    ui->kernel.tick_count = alia_steady_clock_now();
}

void
alia_ui_system_begin_update(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);

    alia_ui_system_poll_clock(ui);

    alia::begin_timer_cycle(ui->kernel);

    // TODO: This really doesn't belong here.
    if (ui->event_queue.empty())
        alia::refresh_if_needed(*ui);
}

alia_ui_work_step_kind
alia_ui_work_step(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);

    if (alia::drain_one_queued_event(*ui))
        return ALIA_UI_WORK_STEP_INPUT;

    // Timers that were started during this update can't fire until the next
    // one (even if they're already due), so if those are the only ones that
    // are due, there's no work left to do now. (Otherwise, this would report
    // timer work forever.)
    if (alia::has_due_timers(ui->kernel) && alia::deliver_due_timers(*ui))
        return ALIA_UI_WORK_STEP_TIMER;

    return ALIA_UI_WORK_STEP_IDLE;
}

void
alia_ui_system_end_update(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    alia::finalize_update(*ui);
    // No pass is running now, so pools that needed more chunks during the
    // update can settle into single ones.
    alia_memory_consolidate(alia_ui_memory(ui));
}

bool
alia_ui_needs_tick(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    if (!ui->event_queue.empty())
        return true;
    if (alia::has_due_timers(ui->kernel))
        return true;
    if (ui->kernel.dirty)
        return true;
    return false;
}

bool
alia_ui_next_wake_ns(alia_ui_system* ui, alia_nanosecond_count* out_wake_ns)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(out_wake_ns);

    if (!ui->event_queue.empty())
    {
        *out_wake_ns = ui->kernel.tick_count;
        return true;
    }

    if (alia::next_timer_fire_time(ui->kernel, out_wake_ns))
        return true;

    return false;
}

void
alia_ui_enqueue_event(alia_ui_system* ui, alia_event const* event)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(event);
    ui->event_queue.push_back(*event);
}

void
alia_ui_mark_dirty(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    alia_kernel_mark_dirty(&ui->kernel);
}

void
alia_ui_set_state_tracking(alia_ui_system* ui, alia_ui_state_tracking tracking)
{
    ALIA_ASSERT(ui);
    ui->state_tracking = tracking;
}

} // extern "C"
