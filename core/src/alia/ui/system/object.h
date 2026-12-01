#pragma once

#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/routing.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/input/state.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/platform.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/abi/ui/trace.h>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/object.h>
#include <alia/ui/display/system.h>
#include <alia/ui/layout/system.h>
#include <alia/ui/styling/style_system.h>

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

    // interface to the host platform
    alia_platform_ops platform{};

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

    alia_input_state input;

    alia_layout_system layout;

    alia::style_system styling;

    // incremented when sizing inputs such as DPI or magnification change
    uint64_t metrics_revision = 0;
    // incremented when paint inputs such as the palette change
    uint64_t paint_revision = 0;

    // core icons - These sepcify fonts and codepoints for icons that are
    // referenced by core components.
    alia_ui_icon icons[ALIA_UI_ICON_COUNT]{};

    // optional MSDF text engine used by core widgets that render glyphs
    alia_msdf_text_engine* msdf_text_engine = nullptr;

    // typeface registry
    std::vector<alia_resolved_typeface> typefaces;

    // default font for each kind of surface - A typeface ID of
    // `ALIA_TYPEFACE_ID_INVALID` means that the default isn't set.
    alia_resolved_font default_fonts[ALIA_SURFACE_KIND_COUNT]{};

    // pending dispatch events (input and other queueable work)
    std::deque<alia_event> event_queue;

    alia_ui_refresh_policy refresh_policy{};

    // optional trace sink - This is NULL when tracing is off.
    alia_ui_trace_sink const* trace_sink = nullptr;
};

} // extern "C"

namespace alia {

using ui_system = alia_ui_system;

} // namespace alia
