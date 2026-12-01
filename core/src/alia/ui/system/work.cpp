#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/layout/system.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/work.h>
#include <alia/impl/events.hpp>
#include <alia/kernel/flow/dispatch.h>
#include <alia/ui/system/internal_api.h>
#include <alia/ui/system/work_internal.h>
#include <alia/ui/trace_internal.h>

using namespace alia;
using namespace alia::operators;

namespace alia {

namespace {

alia_element_id
get_mouse_target(alia_ui_system* ui)
{
    return alia_element_id_is_valid(ui->input.element_with_capture)
             ? ui->input.element_with_capture
             : ui->input.hot_element;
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
timer_is_due(ui_system const& ui)
{
    if (ui.kernel.timer_requests.empty())
        return false;
    auto const& top = ui.kernel.timer_requests.top();
    return static_cast<int64_t>(ui.kernel.tick_count - top.fire_time) >= 0;
}

bool
evaluate_refresh_hook_policy(ui_system& ui, alia_ui_refresh_hook_policy mode)
{
    switch (mode)
    {
        case ALIA_UI_REFRESH_NEVER:
            return false;
        case ALIA_UI_REFRESH_IF_DIRTY:
            return ui.kernel.dirty;
        case ALIA_UI_REFRESH_ALWAYS:
        default:
            return true;
    }
}

void
apply_refresh_hook_policy(ui_system& ui, alia_ui_refresh_hook_policy mode)
{
    if (evaluate_refresh_hook_policy(ui, mode))
        refresh_system(ui);
}

void
run_layout_resolve(ui_system& ui)
{
    alia::trace_pass_builder trace(ui, ALIA_TRACE_PASS_LAYOUT);
    alia_layout_system_resolve(
        &ui.layout, alia_vec2i_to_vec2f(ui.surface_size));
}

void
update_hot_from_pointer(ui_system& ui)
{
    if (ui.input.mouse_inside_window)
    {
        alia_mouse_hit_test_result hit{};
        alia_ui_mouse_hit_test(
            &ui, ui.input.mouse_position.x, ui.input.mouse_position.y, &hit);
        if (alia_element_id_is_valid(hit.target.id))
            set_hot_element(ui, hit.target.id);
        else
            set_hot_element(ui, alia_element_id{});
    }
    else
    {
        set_hot_element(ui, alia_element_id{});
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

    apply_refresh_hook_policy(ui, ui.refresh_policy.before_input);
    run_layout_resolve(ui);
    // Hit testing and event delivery need elements that reflect everything
    // that previous events changed.
    build_display_list(ui, ALIA_OUTPUT_ELEMENTS);

    apply_pointer_state_from_event(ui, ev);
    update_hot_from_pointer(ui);
    {
        alia::trace_pass_builder trace(ui, ALIA_TRACE_PASS_EVENT);
        deliver_queued_event(ui, ev);
        if (trace.active())
        {
            trace.pass.event.type = ev.type;
            trace.pass.event.target = ev.target;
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
    if (evaluate_refresh_hook_policy(ui, ui.refresh_policy.before_draw))
        refresh_system(ui);
    run_layout_resolve(ui);

    // Speculatively build the display list (elements and draw commands)
    // assuming that the hot element hasn't changed. Building synchronizes the
    // platform, so hit-testing afterward confirms the guess. If it was wrong,
    // build it again so that hover styling matches what's under the pointer.
    alia_element_id const hot_before = ui.input.hot_element;
    build_display_list(ui, ALIA_OUTPUT_DRAW);
    update_hot_from_pointer(ui);
    if (!alia_element_id_equal(hot_before, ui.input.hot_element))
        build_display_list(ui, ALIA_OUTPUT_DRAW);
}

} // namespace alia

extern "C" {

void
alia_ui_system_poll_clock(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    ui->kernel.tick_count = alia::steady_clock_now_ns();
}

void
alia_ui_system_begin_update(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);

    alia_ui_system_poll_clock(ui);

    ++ui->kernel.timer_event_cycle;
    ui->kernel.update_timer_cycle = ui->kernel.timer_event_cycle;

    // TODO: This really doesn't belong here.
    if (ui->event_queue.empty())
        alia::apply_refresh_hook_policy(*ui, ui->refresh_policy.before_draw);
}

alia_ui_work_step_kind
alia_ui_work_step(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);

    if (alia::drain_one_queued_event(*ui))
        return ALIA_UI_WORK_STEP_INPUT;

    if (alia::timer_is_due(*ui))
    {
        alia::process_due_timers(
            *ui, ui->kernel.tick_count, ui->kernel.update_timer_cycle);
        return ALIA_UI_WORK_STEP_TIMER;
    }

    return ALIA_UI_WORK_STEP_IDLE;
}

void
alia_ui_system_end_update(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    alia::finalize_update(*ui);
}

bool
alia_ui_needs_tick(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    if (!ui->event_queue.empty())
        return true;
    if (alia::timer_is_due(*ui))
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

    if (!ui->kernel.timer_requests.empty())
    {
        *out_wake_ns = ui->kernel.timer_requests.top().fire_time;
        return true;
    }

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
alia_ui_set_refresh_policy(
    alia_ui_system* ui, alia_ui_refresh_policy const* policy)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(policy);
    ui->refresh_policy = *policy;
}

} // extern "C"
