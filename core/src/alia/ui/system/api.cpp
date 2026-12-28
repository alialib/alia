#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/work.h>
#include <alia/ui/pass_sink_internal.h>
#include <alia/ui/system/internal_api.h>
#include <alia/ui/system/work_internal.h>

#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/panic.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/layout/system.h>
#include <alia/abi/ui/old_styling/palette_generation.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/kernel/flow/dispatch.h>
#include <alia/kernel/timing.h>
#include <alia/ui/old_styling/descriptors_internal.h>
#include <alia/ui/system/object.h>

#include <cstring>

using namespace alia::operators;

namespace alia {

bool
ui_has_active_animations(ui_system const& ui)
{
    return !ui.kernel.animation.transitions.empty()
        || !ui.kernel.animation.flares.empty();
}

void
refresh_system(ui_system& sys);

bool
deliver_due_timers(ui_system& ui)
{
    size_t const delivered = alia::take_due_timers(
        ui.kernel, [&](alia_kernel_timer_request const& req) {
            alia_timer payload{
                .target = req.target, .fire_time = req.fire_time};
            alia_event event = alia_make_timer_event(payload);
            // The timer's pass must see what the last refresh emitted, laid
            // out. (An input event or an earlier timer in this update could
            // have changed state since then, and the refresh after an earlier
            // timer hasn't been laid out.)
            refresh_if_needed(ui);
            run_layout_resolve(ui);
            {
                alia::pass_record_builder pass(ui, ALIA_PASS_KIND_EVENT);
                if (pass.active())
                {
                    pass.record.event.type = event.type;
                    pass.record.event.target = req.target;
                }
                dispatch_event(ui, event);
            }
            refresh_system(ui);
        });
    return delivered != 0;
}

} // namespace alia

extern "C" {

alia_struct_spec
alia_ui_system_object_spec(void)
{
    return alia_struct_spec{
        .size = sizeof(alia_ui_system), .align = alignof(alia_ui_system)};
}

alia_ui_system*
alia_ui_system_init(
    void* object_storage,
    alia_ui_controller controller,
    alia_vec2i surface_size,
    alia_memory_ops memory_ops)
{
    ALIA_ASSERT(controller.fn != nullptr);
    ALIA_ASSERT(object_storage != nullptr);

    alia_ui_system* ui = new (object_storage) alia_ui_system;

    ui->controller = controller;
    alia::init_kernel(ui->kernel, memory_ops);

    alia_layout_system_init(&ui->layout, alia_kernel_memory(&ui->kernel));
    ui->surface_size = surface_size;

    ui->next_material_id = ALIA_BUILTIN_MATERIAL_COUNT;
    ui->native_ops = alia_native_ops_default();
    alia::init_display_system(*ui);

    // Reserve typeface ID 0 as the "invalid" sentinel so registered IDs map
    // directly to entry indices.
    ui->typefaces.push_back(
        alia_resolved_typeface{ALIA_TYPEFACE_ID_INVALID, 0, nullptr, nullptr});

    alia::style_descriptors_init(ui->styling);
    // Start with the default palette (completed from an empty spec), so that
    // the default styles have colors to resolve against even if the
    // application never sets a palette.
    alia_palette_complete(&ui->styling.environment.palette, nullptr);
    alia::style_catalog_init(ui->styling.styles, ui);
    alia_style_generate_defaults(ui, nullptr);

    return ui;
}

void
alia_ui_system_destroy(alia_ui_system* ui)
{
    if (!ui)
        return;

    alia::style_catalog_release(ui->styling.styles);
    alia::release_kernel(ui->kernel);
    ui->~alia_ui_system();
}

alia_memory_system*
alia_ui_memory(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    return alia_kernel_memory(&ui->kernel);
}

alia_memory_pool_id
alia_ui_pool(alia_ui_system* ui, alia_ui_pool_name name)
{
    ALIA_ASSERT(ui);
    switch (name)
    {
        case ALIA_UI_POOL_LAYOUT_NODES:
            return ui->layout.node_pool;
        case ALIA_UI_POOL_LAYOUT_SCRATCH:
            return ui->layout.scratch_pool;
        case ALIA_UI_POOL_LAYOUT_PLACEMENT:
            return ui->layout.placement_pool;
        case ALIA_UI_POOL_DRAW_COMMANDS:
            return ui->display.render.payload_pool;
        case ALIA_UI_POOL_STYLES:
            return ui->styling.styles.styles_pool;
    }
    alia_panic_info info = {
        .reason = ALIA_PANIC_API_MISUSE,
        .subsystem = "memory",
        .msg = "UI pool name",
    };
    alia_panic_now(&info);
    return 0;
}

void
alia_ui_system_update(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);

    alia_ui_system_begin_update(ui);
    while (alia_ui_work_step(ui) != ALIA_UI_WORK_STEP_IDLE)
        ;
    alia_ui_system_end_update(ui);
}

void
alia_ui_surface_set_size(alia_ui_system* ui, alia_vec2i new_size)
{
    ALIA_ASSERT(ui);

    if (ui->surface_size.x != new_size.x || ui->surface_size.y != new_size.y)
        ui->kernel.dirty = true;
    ui->surface_size = new_size;
}

alia_vec2i
alia_ui_surface_get_size(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    return ui->surface_size;
}

float
alia_ui_content_height(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    return ui->layout.content_height;
}

void
alia_ui_surface_set_dpi(alia_ui_system* ui, float dpi)
{
    ALIA_ASSERT(ui);
    if (ui->dpi != dpi)
    {
        ui->kernel.dirty = true;
        ++ui->metrics_revision;
    }
    ui->dpi = dpi;
}

float
alia_ui_surface_get_dpi(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    return ui->dpi;
}

void
alia_ui_set_magnification(alia_ui_system* ui, float magnification)
{
    ALIA_ASSERT(ui);
    if (ui->magnification != magnification)
    {
        ui->kernel.dirty = true;
        ++ui->metrics_revision;
    }
    ui->magnification = magnification;
}

float
alia_ui_get_magnification(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    return ui->magnification;
}

void
alia_ui_set_deactivation_log_capacity(alia_ui_system* ui, uint32_t capacity)
{
    ALIA_ASSERT(ui);
    alia_substrate_set_deactivation_log_capacity(
        &ui->kernel.substrate, capacity);
}

void
alia_ui_clear_caches(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    alia_substrate_clear_caches(&ui->kernel.substrate);
}

alia_kernel*
alia_ui_kernel(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    return &ui->kernel;
}

alia_style_environment const*
alia_ui_style_environment(alia_ui_system const* ui)
{
    ALIA_ASSERT(ui);
    return &ui->styling.environment;
}

void
alia_ui_set_palette(alia_ui_system* ui, alia_palette const* palette)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(palette);
    ALIA_ASSERT(!ui->in_pass);
    alia_palette& root = ui->styling.environment.palette;
    if (std::memcmp(&root, palette, sizeof(alia_palette)) == 0)
        return;
    root = *palette;
    ui->styling.palette_serial = alia::new_style_serial(ui->styling);
    ui->styling.environment_serial = alia::new_style_serial(ui->styling);
    ++ui->paint_revision;
    alia_kernel_mark_dirty(&ui->kernel);
}

void
alia_ui_set_style_var_for_mode(
    alia_ui_system* ui,
    alia_ui_lightness_mode mode,
    uint8_t index,
    float value)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(mode == ALIA_UI_LIGHT_MODE || mode == ALIA_UI_DARK_MODE);
    ALIA_ASSERT(index < ALIA_STYLE_VAR_COUNT);
    ALIA_ASSERT(!ui->in_pass);
    float& var = ui->styling.environment.vars[mode][index];
    if (var == value)
        return;
    var = value;
    ui->styling.environment_serial = alia::new_style_serial(ui->styling);
    ++ui->paint_revision;
    alia_kernel_mark_dirty(&ui->kernel);
}

void
alia_ui_set_style_var(alia_ui_system* ui, uint8_t index, float value)
{
    alia_ui_set_style_var_for_mode(ui, ALIA_UI_LIGHT_MODE, index, value);
    alia_ui_set_style_var_for_mode(ui, ALIA_UI_DARK_MODE, index, value);
}

alia_native_ops
alia_native_ops_default(void)
{
    alia_native_ops ops{};
    ops.root_surface_kind = ALIA_SURFACE_KIND_GPU;
    return ops;
}

void
alia_ui_system_set_native_ops(alia_ui_system* ui, alia_native_ops const* ops)
{
    ALIA_ASSERT(ui);
    ui->native_ops = ops ? *ops : alia_native_ops_default();
    ui->kernel.dirty = true;
}

alia_native_ops const*
alia_ui_system_get_native_ops(alia_ui_system const* ui)
{
    ALIA_ASSERT(ui);
    return &ui->native_ops;
}

void
alia_ui_system_set_renderer(
    alia_ui_system* ui, alia_surface_kind kind, alia_renderer_ops const* ops)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT);
    ui->renderers[kind] = ops ? *ops : alia_renderer_ops{};
}

alia_renderer_ops const*
alia_ui_system_get_renderer(alia_ui_system const* ui, alia_surface_kind kind)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT);
    return &ui->renderers[kind];
}

} // extern "C"

namespace alia {

bool
system_needs_refresh(ui_system& sys)
{
    // TODO
    // return sys.refresh_needed;
    (void) sys;
    return true;
}

void
refresh_system(ui_system& sys)
{
    // A refresh may take multiple passes. Each pass dispatches one REFRESH
    // event. If that pass marks the event incomplete (e.g. substrate
    // discovery), another pass is issued until the UI settles.
    int pass_index = 0;
    bool complete = false;
    while (true)
    {
        auto refresh_event = alia_make_refresh_event({.incomplete = false});
        {
            alia::pass_record_builder pass(sys, ALIA_PASS_KIND_REFRESH);
            dispatch_event(sys, refresh_event);
            if (pass.active())
            {
                ALIA_ASSERT(pass_index >= 0 && pass_index < 256);
                pass.record.refresh.index = static_cast<uint8_t>(pass_index);
                pass.record.refresh.incomplete
                    = as_refresh_event(refresh_event).incomplete;
            }
        }
        if (!as_refresh_event(refresh_event).incomplete)
        {
            complete = true;
            break;
        }
        ++pass_index;
        ALIA_ASSERT(pass_index < 100);
        if (pass_index >= 100)
            break;
    }

    // Blocks that the refresh stopped visiting are swept now, between passes,
    // rather than when each key scope or conditional ends, so that a key can
    // move to a scope that comes later in the pass. Only a complete refresh
    // visits everything that's still in use, so a refresh that gave up can't
    // be swept.
    if (complete)
        alia_substrate_sweep_system(&sys.kernel.substrate);
    sys.refresh_complete = complete;

    sys.kernel.dirty = false;
}

#if 0

static routable_widget_id
get_focus_successor(ui_system& ui, widget_id target)
{
    focus_successor_event event;
    event.target = target;
    // Initializing `just_saw_target` to true handles the cases where no widget
    // has focus or where the focus is on the last widget in the focus
    // sequence. The correct successor here is the very first widget, so by
    // initializing `just_saw_target` to true, we'll pick up that first widget
    // as the default answer to the query. (And in cases where another widget
    // is the correct successor, it'll overwrite that answer.)
    event.just_saw_target = true;

    dispatch_event(ui, event, FOCUS_SUCCESSOR_EVENT);

    return event.successor;
}

static routable_widget_id
get_focus_predecessor(ui_system& ui, widget_id target)
{
    focus_predecessor_event event;
    event.target = target;
    event.saw_target = false;

    dispatch_event(ui, event, FOCUS_PREDECESSOR_EVENT);

    return event.predecessor;
}

struct tooltip_overlay_state
{
    string message;
    layout_box generating_region;
    float opacity;
};

static void
do_tooltip_overlay(ui_context& ctx)
{
    auto& tooltip = alia_ctx_system(&ctx)->tooltip;

    scoped_data_block data_block(ctx, tooltip.data);

    // If there's an active tooltip message, but the tooltip system isn't enabled yet, we
    // need to make sure the UI continues updating so that we can display the tooltip when
    // necessary.
    if (!tooltip.enabled && !tooltip.message.empty())
        request_animation_refresh(ctx);

    // This is all written somewhat crudely (without using accessors) because the
    // utilities that would allow it to be written more elegantly are currently part of
    // CRADLE, not alia.

    auto current_state =
        tooltip_overlay_state{
            tooltip.message,
            tooltip.generating_region,
            tooltip.enabled && !tooltip.message.empty() ? 1.f : 0.f };

    auto smoothed_state =
        smooth_raw_value(ctx, current_state, animated_transition(default_curve, 200));

    alia_if (!smoothed_state.message.empty() && smoothed_state.opacity > 0)
    {
        floating_layout layout(ctx);

        scoped_surface_opacity scoped_opacity(ctx, smoothed_state.opacity);

        scoped_transformation transformation;
        if (!is_refresh_pass(ctx))
        {
            vector<2,int> position;
            // Decide how to align each axis of the tooltip.
            auto surface_size = layout_vector(alia_ctx_system(&ctx)->surface_size);
            // First get the region that generated the tooltip (plus a little padding).
            // We want to try to align the tooltip with this.
            auto generating_region =
                add_border(
                    smoothed_state.generating_region,
                    as_layout_size(alia_ctx_system(&ctx)->style.magnification * 2.5));
            auto lower_region_edge = get_low_corner(generating_region);
            auto upper_region_edge = get_high_corner(generating_region);
            // For the horizontal alignment, we prefer to align the left edge of the
            // tooltip with the left edge of the generating region.
            if (lower_region_edge[0] + layout.size()[0] <= surface_size[0] ||
                surface_size[0] - lower_region_edge[0] > upper_region_edge[0])
            {
                position[0] = lower_region_edge[0];
            }
            else
            {
                position[0] = upper_region_edge[0] - layout.size()[0];
            }
            // For the vertical alignment, we prefer to align the bottom edge of the
            // tooltip with the top edge of the generating region.
            if (lower_region_edge[1] > layout.size()[1] ||
                surface_size[1] - upper_region_edge[1] < lower_region_edge[1])
            {
                position[1] = lower_region_edge[1] - layout.size()[1];
            }
            else
            {
                position[1] = upper_region_edge[1];
            }
            // Set up our transformation to move the tooltip to that position.
            transformation.begin(*get_layout_traversal(ctx).geometry);
            transformation.set(translation_matrix(vector<2,double>(position)));
        }

        // If the string is short enough, just display it without wrapping.
        alia_if (smoothed_state.message.length() < 64)
        {
            panel p(ctx, text("tooltip"));
            do_text(ctx, in_ptr(&smoothed_state.message));
        }
        // Otherwise, create a panel of a fixed width and let it flow within that.
        alia_else
        {
            panel p(ctx, text("tooltip"), width(30, EM));
            do_flow_text(ctx, in_ptr(&smoothed_state.message));
        }
    }
}

static bool
issue_event(
    ui_system& system, ui_event& event,
    bool targeted, routing_region_ptr const& target = routing_region_ptr())
{
    ui_context ctx;
    ctx.system = &system;

    geometry_context geometry;
    ctx.geometry = &geometry;
    initialize(geometry,
        box<2,double>(make_vector<double>(0, 0),
            vector<2,double>(system.surface_size)));

    ctx.surface = system.surface.get();
    if (event.type == RENDER_EVENT || event.type == OVERLAY_RENDER_EVENT)
        set_subscriber(*alia_ctx_geometry(&ctx), *ctx.surface);

    layout_traversal layout;
    ctx.layout = &layout;

    scoped_layout_refresh slr;
    scoped_layout_traversal slt;
    if (is_refresh)
        slr.begin(system.layout, layout, system.dpi);
    else
        slt.begin(system.layout, layout, geometry, system.dpi);

    ctx.event = &event;

    ctx.active_cacher = 0;

    setup_initial_styling(ctx);

    ctx.validation.detection = 0;
    ctx.validation.reporting = 0;

    ctx.menu.active_container = 0;
    ctx.menu.next_ptr = 0;

    context_invoker fn;
    fn.system = &system;
    fn.ctx = &ctx;
    invoke_routed_traversal(fn, ctx.routing, data, targeted, target);

    // Do the tooltip overlay (if any).
    // Note that we only need refresh and render events for the tooltip overlay, and we
    // actually want it to render after the OVERLAY_RENDER_EVENT (if there is one).
    switch (event.type)
    {
     case RENDER_EVENT:
        // If there's an active overlay, do the rendering after that.
        if (is_valid(system.overlay_id))
            break;
        // intentional fallthrough
     case OVERLAY_RENDER_EVENT:
        event.category = RENDER_CATEGORY;
        event.type = RENDER_EVENT;
        // intentional fallthrough
     case REFRESH_EVENT:
        do_tooltip_overlay(ctx);
    }

    return fn.aborted;
}

layout_vector
measure_initial_ui(
    alia__shared_ptr<ui_controller> const& controller,
    ui_style const& style,
    alia__shared_ptr<surface> const& surface)
{
    ui_system tmp;
    tmp.controller = controller;
    tmp.style = style;
    tmp.surface = surface;

    refresh_event e;
    issue_event(tmp, e, false);

    return get_minimum_size(tmp.layout);
}

void issue_event(ui_system& system, ui_event& event)
{
    issue_event(system, event, false);
}

void issue_targeted_event(ui_system& system, ui_event& event,
    routable_widget_id const& target)
{
    issue_event(system, event, true, target.region);
}

void static
record_tooltip(ui_system& ui, mouse_hit_test_event const& hit_test)
{
    ui.tooltip.message = hit_test.tooltip_message;
    ui.tooltip.generating_region = hit_test.hit_box;
}

void static
update_tooltip(ui_system& ui)
{
    bool tooltips_enabled = ui.tooltip.enabled;

    // If the UI has been hovering over a widget with a tooltip for a while, enable
    // the tooltip overlay.
    if (!is_valid(ui.input.id_with_capture) && !ui.tooltip.message.empty() &&
        ui.millisecond_tick_count - ui.input.hover_start_time > 500)
    {
        tooltips_enabled = true;
    }
    // If the UI has been hovering over nothing for a while, disable the tooltip
    // overlay.
    if (ui.tooltip.message.empty() &&
        ui.millisecond_tick_count - ui.input.hover_start_time > 200)
    {
        tooltips_enabled = false;
    }

    // If the tooltip state has changed, refresh the UI.
    if (tooltips_enabled != ui.tooltip.enabled)
    {
        ui.tooltip.enabled = tooltips_enabled;
        refresh_ui(ui);
    }
}

void process_focus_loss(ui_system& ui, ui_time_type time)
{
    if (ui.input.window_has_focus)
    {
        if (is_valid(ui.input.focused_id))
        {
            focus_notification_event e(FOCUS_LOSS_EVENT,
                ui.input.focused_id.id);
            issue_targeted_event(ui, e, ui.input.focused_id);
        }
        ui.input.window_has_focus = false;
    }
}
void process_focus_gain(ui_system& ui, ui_time_type time)
{
    if (!ui.input.window_has_focus)
    {
        if (is_valid(ui.input.focused_id))
        {
            focus_notification_event e(FOCUS_GAIN_EVENT,
                ui.input.focused_id.id);
            issue_targeted_event(ui, e, ui.input.focused_id);
        }
        ui.input.window_has_focus = true;
    }
}

void
advance_focus(ui_system& ui)
{
    set_focus(ui, get_focus_successor(ui, ui.input.widget_with_focus.id));
}

void
regress_focus(ui_system& ui)
{
    set_focus(ui, get_focus_predecessor(ui, ui.input.widget_with_focus.id));
}

void
clear_focus(ui_system& ui)
{
    ui.input.widget_with_focus = routable_widget_id{};
}

#endif

void
set_element_with_capture(ui_system& ui, alia_element_id element)
{
    // If there was an active element before, but we're removing it, this means
    // that the mouse is starting to hover over whatever it's over.
    if (alia_element_id_is_valid(ui.input.element_with_capture)
        && !alia_element_id_is_valid(element))
    {
        // TODO
        // ui.input.hover_start_time = ui.tick_count;
    }

    ui.input.element_with_capture = std::move(element);
}

void
set_element_under_pointer(ui_system& ui, alia_element_id element)
{
    // If no element has capture and the pointer is moving to a different
    // element, this marks the start of a hover.
    if (!alia_element_id_is_valid(ui.input.element_with_capture)
        && ui.input.element_under_pointer != element)
    {
        ui.input.hover_start_time = ui.kernel.tick_count;
    }

    ui.input.element_under_pointer = std::move(element);
}

#if 0

void set_system_style(ui_system& system,
    alia__shared_ptr<style_tree> const& style)
{
    system.style.styles = style;
    on_ui_style_change(system);
}

#endif

} // namespace alia
