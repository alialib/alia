#include <alia/kernel/flow/dispatch.h>

#include <alia/abi/base/arena.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/kernel/effects.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/style_catalog.h>
#include <alia/impl/base/arena.hpp>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/ui/display/builder.h>
#include <alia/ui/system/object.h>

#include <cstring>

namespace alia {

// TODO: Separate the kernel and UI aspects of this.
void
invoke_controller(ui_system& sys, event_traversal& events)
{
    bool const refresh = events.event->category == ALIA_CATEGORY_REFRESH;
    // Output passes use the output state that `build_display_list` set up.
    alia_output_context* output
        = events.event->type == ALIA_EVENT_OUTPUT
            ? sys.display.active_output
            : nullptr;
    alia_memory_system* memory = &sys.kernel.memory;

    alia_layout_context layout = {};
    layout.system = &sys.layout;
    if (refresh)
    {
        // This replaces the whole layout tree.
        alia_memory_clear_pool(memory, sys.layout.node_pool);
        layout.emission.next_ptr = &sys.layout.root.first_child;
        layout.emission.arena
            = alia_memory_open_arena(memory, sys.layout.node_pool);
    }
    else
    {
        layout.placement
            = alia_memory_open_arena(memory, sys.layout.placement_pool);
    }

    alia_stack pass_stack
        = alia_memory_open_stack(memory, sys.kernel.stack_pool);

    alia_substrate_traversal substrate_traversal;
    substrate_traversal_init(
        substrate_traversal,
        sys.kernel.substrate,
        alia_memory_open_arena(memory, sys.kernel.substrate_discovery_pool),
        refresh);

    alia_ui_context ctx = {};
    ctx.kernel.object = &sys.kernel;
    ctx.kernel.substrate = &substrate_traversal;
    ctx.kernel.events = &events;
    ctx.kernel.refresh = refresh;
    ctx.kernel.stack = &pass_stack;
    ctx.kernel.tick_count = sys.kernel.tick_count;
    ctx.kernel.scratch
        = alia_memory_open_arena(memory, sys.kernel.scratch_pool);

    alia_box clip_box = {{0, 0}, alia_vec2i_to_vec2f(sys.surface_size)};
    alia_box* clip_pointer = arena_new<alia_box>(ctx.kernel.scratch);
    *clip_pointer = clip_box;
    ctx.geometry = {
        .scale = sys.magnification * sys.dpi / 96.0f,
        .offset = {0, 0},
        .clip = {
            .box = clip_box,
            .pointer = clip_pointer,
            .id = 0,
        },
        .next_clip_id = 1,
        .z_base = ALIA_DEFAULT_Z_BASE,
        .surface_kind = sys.native_ops.root_surface_kind,
        .surface_caps
        = sys.native_ops.root_surface_kind == ALIA_SURFACE_KIND_NATIVE
            ? sys.native_ops.native_surface_caps
            : 0,
        .surface_box = clip_box,
    };

    ALIA_ASSERT(sys.styling.styles.defaults);

    ctx.system = &sys;
    ctx.style.overrides = nullptr;
    // The active font starts out as the default font for the root surface's
    // kind. If there isn't one, there's no active font until something pushes
    // one (see `alia_font_push`), and using text before then is a programming
    // error that triggers an assertion.
    ctx.style.text.font
        = alia_ui_default_font(&sys, sys.native_ops.root_surface_kind);
    // The root palette starts out active, and the text and focus colors are
    // initialized from its roles.
    ctx.style.palette = &sys.styling.environment.palette;
    ctx.style.palette_serial = sys.styling.palette_serial;
    ctx.style.vars = alia_style_vars_for_palette(
        &sys.styling.environment, &sys.styling.environment.palette);
    // The root resolved style table persists across passes, so it's checked
    // against the root environment here.
    ctx.style.environment_serial = sys.styling.environment_serial;
    ctx.style.resolved_styles = &sys.styling.styles.root_table;
    alia::resolved_style_table_activate(
        sys.styling.styles.root_table, sys.styling.environment_serial);
    ctx.style.text.color
        = alia_palette_color_srgba(ctx.style.palette, ALIA_STYLE_COLOR_TEXT);
    ctx.style.focus.color
        = alia_palette_color_srgba(ctx.style.palette, ALIA_STYLE_COLOR_FOCUS);
    alia_style_apply_seeds(&ctx.style, &sys.styling.environment.seeds);
    ctx.style.environment = &sys.styling.environment;
    ctx.input = &sys.input;
    ctx.layout = &layout;
    ctx.output = output;
    ctx.id.metrics = alia_id_make_u64(sys.metrics_revision);
    ctx.id.paint = alia_id_make_u64(sys.paint_revision);

    // The root block's slot is a dynamic one that belongs to the system, since
    // the block's contents are whatever the controller does.
    alia_substrate_begin_block(
        alia_ctx_kernel(&ctx),
        &sys.kernel.substrate.root_mount,
        &sys.kernel.substrate.root_slot,
        ALIA_SITE("root"));

    sys.in_pass = true;
    sys.controller.fn(sys.controller.user_data, &ctx);
    sys.in_pass = false;

    alia_substrate_end_block(alia_ctx_kernel(&ctx));

    alia_run_effects(alia_ctx_kernel(&ctx));

    // This cleans up the fields of any blocks that were discovered in this
    // pass, so it has to come after anything that might refer to them.
    substrate_traversal_finish(substrate_traversal);

    if (refresh)
    {
        *layout.emission.next_ptr = 0;
        alia_memory_commit_arena(
            memory, sys.layout.node_pool, &layout.emission.arena);
        alia_memory_trim(
            memory, sys.layout.node_pool, ALIA_MEMORY_RETAIN_USED);
    }
    else
    {
        alia_memory_discard(memory, sys.layout.placement_pool);
    }

    alia_memory_commit_arena(
        memory, sys.kernel.scratch_pool, &ctx.kernel.scratch);
    alia_memory_trim(memory, sys.kernel.scratch_pool, ALIA_MEMORY_RETAIN_PEAK);

    alia_memory_commit_arena(
        memory,
        sys.kernel.substrate_discovery_pool,
        &substrate_traversal.scratch);
    alia_memory_trim(
        memory, sys.kernel.substrate_discovery_pool, ALIA_MEMORY_RETAIN_PEAK);

    alia_memory_commit_stack(memory, sys.kernel.stack_pool, &pass_stack);
    alia_memory_trim(memory, sys.kernel.stack_pool, ALIA_MEMORY_RETAIN_PEAK);
}

namespace {

void
route_event_(
    ui_system& sys, event_traversal& traversal, component_container* target)
{
    // In order to construct the path to the target, we start at the target
    // and follow the 'parent' pointers until we reach the root. We do this
    // via recursion so that the path can be constructed entirely on the
    // stack.
    // TODO: Construct the path in scratch space instead.
    if (target)
    {
        event_routing_path path_node;
        path_node.rest = event_path_to_target(traversal);
        path_node.node = target;
        traversal.path_to_target = &path_node;
        route_event_(sys, traversal, target->parent.get());
    }
    else
    {
        invoke_controller(sys, traversal);
    }
}

} // namespace

namespace detail {

// Set up the event traversal so that it will route the control flow to the
// given target. (And also invoke the traversal.)
//
// :target can be null, in which case the event will be routed through the
// entire component tree.
//
void
route_event(
    ui_system& sys, event_traversal& traversal, component_container* target)
{
    // printf("CODE: %08x\n", traversal.type_code);
    route_event_(sys, traversal, target);
}

} // namespace detail

} // namespace alia
