#pragma once

// a UI system without a window or a renderer, for benchmarks that measure
// whole UIs
//
// This replaces the global allocation functions (to count what goes through
// them), so it can only be included by one source file of an executable.

#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/input_processing.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/base/memory.h>
#include <alia/ui/display/system.h>
#include <alia/ui/system/internal_api.h>
#include <alia/ui/system/work_internal.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <new>
#include <utility>
#include <vector>

// ALLOCATION COUNTS

// what has been allocated so far, by Alia or by anything else that uses the
// global allocation functions - Alia's pools that are backed by virtual memory
// aren't included. (See `ui_memory` for those.)
struct allocation_counts
{
    // number of allocations
    uint64_t count = 0;
    // total size of the allocations, in bytes
    uint64_t bytes = 0;
};

inline allocation_counts total_allocations;

inline void
count_allocation(std::size_t size)
{
    ++total_allocations.count;
    total_allocations.bytes += size;
}

void*
operator new(std::size_t size)
{
    count_allocation(size);
    if (void* const p = std::malloc(size != 0 ? size : 1))
        return p;
    throw std::bad_alloc();
}

void
operator delete(void* p) noexcept
{
    std::free(p);
}

void
operator delete(void* p, std::size_t) noexcept
{
    std::free(p);
}

// Get the system's memory operations, but with heap allocations counted.
inline alia_memory_ops
counting_memory_ops()
{
    static alia_memory_ops const system = alia_memory_ops_system();
    alia_memory_ops ops = system;
    ops.heap.alloc = [](void* user, size_t size, size_t alignment) {
        count_allocation(size);
        return system.heap.alloc(user, size, alignment);
    };
    return ops;
}

// FONT

// Get the glyphs of a made-up font that has all of the printable ASCII
// characters. Their widths vary, as those of a real font do.
inline std::vector<alia_msdf_glyph>
make_benchmark_glyphs()
{
    std::vector<alia_msdf_glyph> glyphs;
    for (uint32_t c = 0x20; c != 0x7f; ++c)
    {
        float const advance = 0.3f + 0.05f * float(c * 7 % 9);
        alia_msdf_glyph glyph = {};
        glyph.unicode = c;
        glyph.advance = advance;
        glyph.visible = c != ' ';
        glyph.plane_right = advance;
        glyph.plane_top = 0.7f;
        glyph.atlas_right = 32.f;
        glyph.atlas_top = 32.f;
        glyphs.push_back(glyph);
    }
    return glyphs;
}

// Create a text engine with the made-up font, in a pool in `memory`. It's the
// engine that real UIs use on GPU surfaces, so its costs are real, but it
// doesn't need any files.
inline alia_msdf_text_engine*
make_benchmark_text_engine(alia_memory_system* memory)
{
    std::vector<alia_msdf_glyph> const glyphs = make_benchmark_glyphs();
    alia_msdf_font_description font = {};
    font.metrics = {
        .em_size = 1.f,
        .line_height = 1.2f,
        .ascender = 0.95f,
        .descender = -0.25f,
        .underline_y = -0.1f,
        .underline_thickness = 0.05f,
        .cap_height = 0.7f,
    };
    font.atlas = {
        .distance_range = 4.f,
        .distance_range_middle = 0.f,
        .font_size = 32.f,
        .width = 512.f,
        .height = 512.f,
    };
    font.glyphs = glyphs.data();
    font.glyph_count = glyphs.size();
    return alia_msdf_create_text_engine(memory, &font, 1);
}

// UI

// how long each stage of a frame took, in nanoseconds
struct frame_times
{
    // running component code and destroying what it no longer uses
    double refresh = 0;
    // measuring the layout nodes and assigning their boxes
    double layout = 0;
    // building the display list, which is what a renderer draws
    double output = 0;

    double
    total() const
    {
        return refresh + layout + output;
    }
};

// how much memory a UI is using, in bytes
struct ui_memory
{
    // blocks and everything else that persists between frames
    size_t persistent = 0;
    // layout nodes and the boxes that layout assigns to them
    size_t layout = 0;
};

// `headless_ui` owns a UI system that runs `controller`. It has no input, so
// nothing is hovered or animated until something is queued. The system refers
// back to it, so it can't be copied or moved.
class headless_ui
{
 public:
    alia_ui_system* ui = nullptr;

    // `raise_caps` makes room for very big UIs where some pools can't grow
    // (see `raise_pool_caps`).
    headless_ui(
        alia_vec2i size,
        std::function<void(alia_ui_context*)> controller,
        bool raise_caps = false)
        : controller_(std::move(controller)),
          storage_(alia_object_alloc(alia_ui_system_object_spec()))
    {
        ui = alia_ui_system_init(
            storage_,
            alia_ui_controller{
                .fn =
                    [](void* user, alia_ui_context* ctx) {
                        static_cast<headless_ui*>(user)->controller_(ctx);
                    },
                .user_data = this},
            size,
            counting_memory_ops());
        if (raise_caps)
            raise_pool_caps();
        engine_ = make_benchmark_text_engine(alia_ui_memory(ui));
        alia_ui_surface_set_dpi(ui, 96.f);
        // The benchmark says when its data changes, as an application that
        // cares about its performance would.
        alia_ui_set_state_tracking(ui, ALIA_UI_STATE_TRACKED);
        alia_ui_set_default_font(
            ui,
            ALIA_SURFACE_KIND_GPU,
            alia_font{
                .typeface = alia_msdf_register_typeface(ui, engine_, 0),
                .size = 14.f});
    }

    ~headless_ui()
    {
        // The engine is in the UI's memory, and the UI holds text that the
        // engine prepared.
        alia_ui_clear_caches(ui);
        alia_msdf_destroy_text_engine(engine_);
        alia_ui_system_destroy(ui);
        alia_object_free(storage_);
    }

    headless_ui(headless_ui const&) = delete;
    headless_ui&
    operator=(headless_ui const&) = delete;

    // Run a whole frame after a change to the data, and time its stages. These
    // are the ones that `alia_ui_system_update` runs when there's no input.
    frame_times
    run_frame()
    {
        using clock = std::chrono::steady_clock;
        alia_ui_system_poll_clock(ui);
        auto const start = clock::now();
        alia::refresh_system(*ui);
        auto const refreshed = clock::now();
        alia::run_layout_resolve(*ui);
        auto const resolved = clock::now();
        alia::build_display_list(*ui, ALIA_OUTPUT_DRAW);
        auto const finished = clock::now();
        auto const ns = [](clock::duration d) {
            return std::chrono::duration<double, std::nano>(d).count();
        };
        return {
            .refresh = ns(refreshed - start),
            .layout = ns(resolved - refreshed),
            .output = ns(finished - resolved)};
    }

    // Get the display list from the last frame.
    alia_display_list const&
    display_list() const
    {
        return *alia_ui_latest_display_list(ui, ALIA_OUTPUT_DRAW);
    }

    ui_memory
    memory() const
    {
        alia_memory_system* const system = alia_ui_memory(ui);
        auto const used = [&](alia_memory_pool_id pool) {
            return alia_memory_pool_query(system, pool).used;
        };
        return {
            .persistent = used(alia_kernel_pool(
                &ui->kernel, ALIA_KERNEL_POOL_SUBSTRATE_STORAGE)),
            .layout = used(alia_ui_pool(ui, ALIA_UI_POOL_LAYOUT_NODES))
                    + used(alia_ui_pool(ui, ALIA_UI_POOL_LAYOUT_PLACEMENT))};
    }

 private:
    // Make room for very big UIs where pools are backed by the heap (i.e., on
    // the web). The ones for layout can't grow there yet, and their default
    // cap of 1 MB is only enough for a table of about 2,400 rows.
    void
    raise_pool_caps()
    {
        if (alia_memory_ops_system().vm)
            return;
        alia_memory_system* const memory = alia_ui_memory(ui);
        for (int i = 0; i != ALIA_MEMORY_POOL_SLOT_COUNT; ++i)
        {
            auto const id = alia_memory_pool_id(i);
            alia_memory_pool_stats const stats
                = alia_memory_pool_query(memory, id);
            // The cap can only be set before a pool is first used.
            if (stats.registered && stats.reserved == 0 && stats.used == 0)
                alia_memory_set_cap(memory, id, 16 * 1024 * 1024);
        }
    }

    std::function<void(alia_ui_context*)> controller_;
    alia_msdf_text_engine* engine_;
    void* storage_;
};
