#include <alia/ui/display/system.h>

#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/events.h>
#include <alia/abi/ui/input/pointer.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/impl/events.hpp>
#include <alia/kernel/flow/dispatch.h>
#include <alia/ui/display/builder.h>
#include <alia/ui/pass_sink_internal.h>
#include <alia/ui/system/object.h>
#include <alia/ui/system/work_internal.h>

#include <algorithm>

namespace alia {

namespace {

// Register a pool for one of the arrays of a display list. Everything refers
// to the entries of those by index (or offset) while the list is being built,
// so they can move.
alia_memory_pool_id
register_pool(alia_memory_system* memory, char const* name)
{
    return alia_memory_register_pool(memory, name, ALIA_MEMORY_POOL_BUFFER, 0);
}

void
register_render_pools(alia_memory_system* memory, display_buffer& buffer)
{
    buffer.stores_draw_commands = true;
    buffer.scope_pool = register_pool(memory, "display/render/scopes");
    buffer.scope_item_pool
        = register_pool(memory, "display/render/scope_items");
    buffer.clip_pool = register_pool(memory, "display/render/clips");
    buffer.scroll_pool = register_pool(memory, "display/render/scrolls");
    buffer.surface_pool = register_pool(memory, "display/render/surfaces");
    buffer.element_pool = register_pool(memory, "display/render/elements");
    buffer.finish_pool = register_pool(memory, "display/render/finish");
    buffer.header_pool = register_pool(memory, "display/render/commands");
    buffer.payload_pool = register_pool(memory, "display/render/payloads");
}

void
register_hit_test_pools(alia_memory_system* memory, display_buffer& buffer)
{
    buffer.stores_draw_commands = false;
    buffer.scope_pool = register_pool(memory, "display/hit_test/scopes");
    buffer.scope_item_pool
        = register_pool(memory, "display/hit_test/scope_items");
    buffer.clip_pool = register_pool(memory, "display/hit_test/clips");
    buffer.scroll_pool = register_pool(memory, "display/hit_test/scrolls");
    buffer.surface_pool = register_pool(memory, "display/hit_test/surfaces");
    buffer.element_pool = register_pool(memory, "display/hit_test/elements");
    buffer.finish_pool = register_pool(memory, "display/hit_test/finish");
}

void
commit_pool(
    alia_memory_system* memory,
    alia_memory_pool_id pool,
    alia_growable_buffer& buffer)
{
    alia_memory_commit_buffer(memory, pool, &buffer);
    alia_memory_trim(memory, pool, ALIA_MEMORY_RETAIN_PEAK);
}

alia_surface_caps_t
root_surface_caps(alia_native_ops const& native_ops)
{
    return native_ops.root_surface_kind == ALIA_SURFACE_KIND_NATIVE
             ? native_ops.native_surface_caps
             : 0;
}

// deactivations that were copied into a growable buffer
struct taken_deactivations
{
    // offset in the buffer - This is only meaningful if `count` isn't 0.
    alia_offset offset;
    uint32_t count;
};

// Copy the deactivations that `buffer` hasn't seen yet into `storage` and
// advance the buffer's cursor. Then trim the substrate's log to whichever
// buffer's cursor is further behind.
taken_deactivations
take_deactivations(
    alia_ui_system& ui, display_buffer& buffer, alia_growable_buffer& storage)
{
    alia_substrate_system* substrate = &ui.kernel.substrate;

    uint32_t count = 0;
    alia_instance_id_range const* ranges = alia_substrate_read_deactivations(
        substrate, buffer.deactivation_cursor, &count);

    // Retracted entries (with a count of 0) are left out.
    uint32_t live_count = 0;
    for (uint32_t i = 0; i != count; ++i)
    {
        if (ranges[i].count != 0)
            ++live_count;
    }

    taken_deactivations taken = {.offset = 0, .count = live_count};
    if (live_count != 0)
    {
        taken.offset = alia_growable_buffer_alloc(
            &storage,
            ALIA_MIN_ALIGNED_SIZE(
                sizeof(alia_instance_id_range) * live_count));
        auto* copy = static_cast<alia_instance_id_range*>(
            alia_growable_buffer_ptr(&storage, taken.offset));
        std::copy_if(
            ranges, ranges + count, copy, [](alia_instance_id_range const& r) {
                return r.count != 0;
            });
    }

    uint32_t const end = alia_substrate_deactivation_log_end(substrate);
    buffer.deactivation_cursor = end;
    // Sequence numbers wrap, so cursors are compared by how far they are
    // behind the end.
    uint32_t const render = ui.display.render.deactivation_cursor;
    uint32_t const hit_test = ui.display.hit_test.deactivation_cursor;
    alia_substrate_trim_deactivation_log(
        substrate, end - render > end - hit_test ? render : hit_test);

    return taken;
}

} // namespace

void
init_display_system(alia_ui_system& ui)
{
    alia_memory_system* memory = alia_ui_memory(&ui);
    register_render_pools(memory, ui.display.render);
    register_hit_test_pools(memory, ui.display.hit_test);
    ui.display.frame_pool = register_pool(memory, "display/build_state");
    ui.display.latest = nullptr;
    ui.display.next_revision = 1;
    ui.display.active_output = nullptr;
    // Both kinds of display list start with the deactivations that happen
    // from here on.
    uint32_t const log_end
        = alia_substrate_deactivation_log_end(&ui.kernel.substrate);
    ui.display.render.deactivation_cursor = log_end;
    ui.display.hit_test.deactivation_cursor = log_end;
}

alia_display_list const&
build_display_list(alia_ui_system& ui, alia_output_flags_t flags)
{
    check_refresh_complete(ui);
    if ((flags & ALIA_OUTPUT_DRAW) != 0)
        flags |= ALIA_OUTPUT_ELEMENTS;
    bool const drawing = (flags & ALIA_OUTPUT_DRAW) != 0;
    // The record covers the whole build (including finishing the list and
    // syncing the native layer), not just the output event.
    pass_record_builder pass(ui, ALIA_PASS_KIND_OUTPUT);
    display_buffer& buffer = drawing ? ui.display.render : ui.display.hit_test;
    alia_memory_system* memory = alia_ui_memory(&ui);

    alia_display_list_builder builder{};
    builder.scopes = alia_memory_open_buffer(memory, buffer.scope_pool);
    builder.build_state
        = alia_memory_open_buffer(memory, ui.display.frame_pool);
    builder.scope_items
        = alia_memory_open_buffer(memory, buffer.scope_item_pool);
    builder.clips = alia_memory_open_buffer(memory, buffer.clip_pool);
    builder.scrolls = alia_memory_open_buffer(memory, buffer.scroll_pool);
    builder.surfaces = alia_memory_open_buffer(memory, buffer.surface_pool);
    builder.elements = alia_memory_open_buffer(memory, buffer.element_pool);
    if (buffer.stores_draw_commands)
    {
        builder.headers = alia_memory_open_buffer(memory, buffer.header_pool);
        builder.payloads
            = alia_memory_open_buffer(memory, buffer.payload_pool);
    }
    builder_begin(
        builder,
        flags,
        alia_vec2i_to_vec2f(ui.surface_size),
        ui.native_ops.root_surface_kind,
        root_surface_caps(ui.native_ops));

    alia_output_context output = {
        .flags = builder.flags,
        .cursor_reason = ALIA_CURSOR_REASON_NONE,
        .cursor = ALIA_CURSOR_DEFAULT,
        .cursor_target = {},
        .builder = &builder,
    };
    if (drawing)
    {
        if (alia_element_id_is_valid(ui.input.element_with_capture))
        {
            output.cursor_target = ui.input.element_with_capture;
            output.cursor_reason = ALIA_CURSOR_REASON_CAPTURE;
        }
        else if (alia_element_id_is_valid(ui.input.element_under_pointer))
        {
            output.cursor_target = ui.input.element_under_pointer;
            output.cursor_reason = ALIA_CURSOR_REASON_HOVER;
        }
    }

    alia_cursor_t resolved_cursor = ALIA_CURSOR_DEFAULT;
    {
        alia_event event = alia_make_output_event(alia_nil{});
        ui.display.active_output = &output;
        dispatch_event(ui, event);
        ui.display.active_output = nullptr;
        resolved_cursor = output.cursor;
        if (pass.active())
        {
            pass.record.output.flags = builder.flags;
            pass.record.output.scope_count = builder.scope_count;
            pass.record.output.command_count = builder.command_count;
            pass.record.output.element_count = builder.element_count;
        }
    }

    // Everything that's produced when the display list is finished shares
    // one pool. `builder_finish` can make that pool move, so the pointer to
    // the deactivations has to wait until after it.
    alia_growable_buffer finish
        = alia_memory_open_buffer(memory, buffer.finish_pool);
    taken_deactivations const deactivations
        = take_deactivations(ui, buffer, finish);
    buffer.list = builder_finish(builder, finish, ui.display.next_revision++);
    if (deactivations.count != 0)
    {
        buffer.list.deactivated = static_cast<alia_instance_id_range const*>(
            alia_growable_buffer_ptr(&finish, deactivations.offset));
        buffer.list.deactivated_count = deactivations.count;
    }

    commit_pool(memory, buffer.scope_pool, builder.scopes);
    commit_pool(memory, buffer.scope_item_pool, builder.scope_items);
    alia_memory_discard(memory, ui.display.frame_pool);
    commit_pool(memory, buffer.clip_pool, builder.clips);
    commit_pool(memory, buffer.scroll_pool, builder.scrolls);
    commit_pool(memory, buffer.surface_pool, builder.surfaces);
    commit_pool(memory, buffer.element_pool, builder.elements);
    if (buffer.stores_draw_commands)
    {
        commit_pool(memory, buffer.header_pool, builder.headers);
        commit_pool(memory, buffer.payload_pool, builder.payloads);
    }
    commit_pool(memory, buffer.finish_pool, finish);

    buffer.surface_size = ui.surface_size;
    buffer.metrics_revision = ui.metrics_revision;
    buffer.paint_revision = ui.paint_revision;
    ui.display.latest = &buffer;

    if (drawing)
    {
        if (ui.input.current_cursor != resolved_cursor)
        {
            ui.input.current_cursor = resolved_cursor;
            if (ui.native_ops.set_cursor)
                ui.native_ops.set_cursor(ui.native_ops.user, resolved_cursor);
        }
    }

    if (ui.native_ops.sync
        && (buffer.list.flags & ui.native_ops.sync_flags)
               == ui.native_ops.sync_flags)
    {
        ui.native_ops.sync(ui.native_ops.user, &buffer.list);
    }

    return buffer.list;
}

bool
render_list_is_current(alia_ui_system const& ui)
{
    display_buffer const& buffer = ui.display.render;
    return buffer.list.revision != 0
        && buffer.surface_size.x == ui.surface_size.x
        && buffer.surface_size.y == ui.surface_size.y
        && buffer.metrics_revision == ui.metrics_revision
        && buffer.paint_revision == ui.paint_revision;
}

} // namespace alia

extern "C" {

void
alia_ui_build_display_list(alia_ui_system* ui, alia_output_flags_t flags)
{
    ALIA_ASSERT(ui);
    alia::build_display_list(*ui, flags);
}

alia_display_list const*
alia_ui_latest_display_list(
    alia_ui_system const* ui, alia_output_flags_t flags)
{
    ALIA_ASSERT(ui);
    if ((flags & ALIA_OUTPUT_DRAW) != 0)
    {
        alia::display_buffer const& render = ui->display.render;
        return render.list.revision != 0 ? &render.list : nullptr;
    }
    return ui->display.latest ? &ui->display.latest->list : nullptr;
}

alia_surface_index
alia_display_list_find_surface(
    alia_display_list const* list, alia_instance_id id)
{
    ALIA_ASSERT(list);
    for (alia_surface_index i = 0; i != list->surface_count; ++i)
    {
        if (alia_instance_id_equal(list->surfaces[i].id, id))
            return i;
    }
    return ALIA_SURFACE_INDEX_NONE;
}

void
alia_ui_render(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    if (!alia::render_list_is_current(*ui))
        alia::finalize_update(*ui);

    alia_display_list const& list = ui->display.render.list;
    for (alia_surface_index i = 0; i != list.surface_count; ++i)
    {
        alia_surface_kind const kind = list.surfaces[i].kind;
        if (kind >= ALIA_SURFACE_KIND_COUNT)
            continue;
        alia_renderer_ops const& renderer = ui->renderers[kind];
        if (!renderer.render)
            continue;
        alia::pass_record_builder pass(*ui, ALIA_PASS_KIND_RENDER);
        if (pass.active())
        {
            pass.record.render.surface = i;
            pass.record.render.kind = kind;
        }
        renderer.render(renderer.user, &list, i);
    }
}

} // extern "C"
