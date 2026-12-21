#pragma once

#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/input/state.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/pass_sink.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/object.h>
#include <alia/ui/display/system.h>
#include <alia/ui/layout/system.h>
#include <alia/ui/old_styling/style_system.h>

#include <cstdint>
#include <deque>
#include <vector>

extern "C" {

struct alia_ui_system
{
    // persistent kernel state for this UI
    alia_kernel kernel;

    // next material ID to hand out from `alia_material_alloc_ids`
    alia_draw_material_id next_material_id;

    alia_ui_controller controller{};

    // interface to the native layer
    alia_native_ops native_ops{};

    // renderers, indexed by surface kind
    alia_renderer_ops renderers[ALIA_SURFACE_KIND_COUNT]{};

    // display lists
    alia::display_system display;

    // alia__shared_ptr<alia::surface> surface;
    alia_vec2i surface_size;
    float dpi;
    // UI magnification (independent of DPI)
    float magnification = 1;

    // std::shared_ptr<os_interface> os;

    // std::shared_ptr<window_interface> window;

    alia_input_state input = alia_input_state_default();

    alia_layout_system layout;

    alia::style_system styling;

    // incremented when sizing inputs such as DPI or magnification change
    uint64_t metrics_revision = 0;
    // incremented when paint inputs such as the palette change
    uint64_t paint_revision = 0;

    // whether the most recent refresh completed - The output of an incomplete
    // refresh (e.g., the layout tree) can refer to fields that discovery
    // discarded at the end of its pass, so nothing may read it until a
    // refresh completes. Development builds check this.
    bool refresh_complete = true;

    // whether the controller is running (i.e., a pass is in progress) - Some
    // (mutating) system APIs are only allowed to be called outside of a pass,
    // so this is used to check that.
    bool in_pass = false;

    // glyph for each standard icon on each kind of surface
    alia_icon
        standard_icons[ALIA_SURFACE_KIND_COUNT][ALIA_STANDARD_ICON_COUNT]{};

    // typeface registry
    std::vector<alia_resolved_typeface> typefaces;

    // default font for each kind of surface - A typeface ID of
    // `ALIA_TYPEFACE_ID_INVALID` means that the default isn't set.
    alia_resolved_font default_fonts[ALIA_SURFACE_KIND_COUNT]{};

    // pending dispatch events (input and other queueable work)
    std::deque<alia_event> event_queue;

    // how the system learns about changes to the app state that the UI
    // observes
    alia_ui_state_tracking state_tracking = ALIA_UI_STATE_UNTRACKED;

    // optional pass sink - This is NULL when passes aren't being recorded.
    alia_ui_pass_sink const* pass_sink = nullptr;
};

} // extern "C"

namespace alia {

using ui_system = alia_ui_system;

} // namespace alia
