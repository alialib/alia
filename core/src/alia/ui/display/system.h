#pragma once

#include <alia/abi/base/geometry.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/display/output.h>

struct alia_display_list_builder;

namespace alia {

// storage for one kind of display list - The arrays of the stored display
// list live in these pools, which are never released while idle, so the
// display list stays valid until the next display list of the same kind is
// built.
struct display_buffer
{
    alia_memory_pool_id scope_pool = 0;
    alia_memory_pool_id scope_item_pool = 0;
    alia_memory_pool_id clip_pool = 0;
    alia_memory_pool_id scroll_pool = 0;
    alia_memory_pool_id surface_pool = 0;
    alia_memory_pool_id element_pool = 0;
    // pool for the arrays that are produced when the display list is
    // finished (resolved placements and deactivated ranges)
    alia_memory_pool_id finish_pool = 0;
    // whether this buffer stores draw commands
    bool stores_draw_commands = false;
    // pools for draw commands - These are only registered for buffers that
    // store draw commands.
    alia_memory_pool_id header_pool = 0;
    alia_memory_pool_id payload_pool = 0;

    // the stored display list - This is only valid when `list.revision` is
    // nonzero.
    alia_display_list list{};

    // sequence number of the next substrate deactivation log entry that this
    // kind of display list hasn't reported yet
    uint32_t deactivation_cursor = 0;

    // inputs that the display list depended on
    alia_vec2i surface_size{0, 0};
    uint64_t metrics_revision = 0;
    uint64_t paint_revision = 0;
};

struct display_system
{
    // scratch pool for per-scope build state (shared by all builds)
    alia_memory_pool_id frame_pool = 0;
    // the latest display list that was built for rendering, which has both
    // elements and draw commands
    display_buffer render;
    // the latest display list that was built for hit testing before an event,
    // which only has elements
    display_buffer hit_test;
    // whichever of the two was built most recently
    display_buffer* latest = nullptr;
    // revision for the next display list
    uint64_t next_revision = 1;
    // state of the output pass in progress (if any)
    alia_output_context* active_output = nullptr;
};

// Register the pools for the display system of `ui`.
void
init_display_system(alia_ui_system& ui);

// Build a display list into the appropriate buffer and return it. `flags` is
// a set of ALIA_OUTPUT_* flags. If the display list includes draw commands,
// this also applies the cursor that the output pass requested and synchronizes
// the native layer.
alia_display_list const&
build_display_list(alia_ui_system& ui, alia_output_flags_t flags);

// Determine if the stored display list for rendering is up to date with the
// surface size and display metrics of `ui`.
bool
render_list_is_current(alia_ui_system const& ui);

} // namespace alia
