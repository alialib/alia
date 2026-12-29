#include <alia/test/layout/layout_test_helpers.hpp>
#include <alia/test/ui/ui_system_rig.hpp>

#include <alia/abi/base/memory.h>
#include <alia/abi/ui/layout/detached.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/work.h>
#include <alia/impl/events.hpp>
#include <alia/kernel/substrate.hpp>
#include <alia/ui/layout/api.hpp>

#include <doctest/doctest.h>

#include <cstring>
#include <vector>

using namespace alia;
using namespace alia::layout_test;

namespace {

// a UI that uses each kind of layout that does something unusual with scratch
// memory or placements - It records the boxes that its last pass saw.
struct chunk_test_ui
{
    // number of times that everything is repeated
    int section_count = 0;
    std::vector<alia_box> boxes;
    std::vector<alia_layout_detached> popups;
    alia::test::ui_system_rig rig;

    explicit chunk_test_ui(alia_memory_ops ops)
        : popups(1000),
          rig(
              {300, 200},
              [this](alia_ui_context* ctx) { controller(ui_context{ctx}); },
              ops)
    {
    }

    void
    run_leaf(ui_context ctx, alia_vec2f size)
    {
        alia_box box = {};
        test_leaf(ctx, size, NO_FLAGS, &box);
        if (!is_refresh_event(ctx))
            boxes.push_back(box);
    }

    void
    run_section(ui_context ctx, int index)
    {
        // Rows of a grid are measured before the column that they're in, and
        // they jump back to their own scratch memory.
        grid(ctx, [&](auto handle) {
            for (int row = 0; row != 3; ++row)
            {
                grid_row(ctx, handle, [&] {
                    run_leaf(ctx, {10.f + float(index % 7), 10.f});
                    run_leaf(ctx, {20.f, 10.f + float(row)});
                });
            }
        });
        // This wraps, and the nested flow reports an array of boxes. The
        // columns are measured in the middle of measuring the flow.
        flow(ctx, [&] {
            run_leaf(ctx, {90.f + float(index % 50), 10.f});
            alia_layout_box_array lines{};
            flow(ctx, report_boxes(lines) | padding(2.f), [&] {
                if (!is_refresh_event(ctx))
                {
                    boxes.insert(
                        boxes.end(), lines.boxes, lines.boxes + lines.count);
                }
                for (int i = 0; i != 6; ++i)
                {
                    column(ctx, [&] {
                        run_leaf(ctx, {60.f, 5.f});
                        run_leaf(ctx, {40.f, float(i)});
                    });
                }
            });
        });
    }

    // Do a popup. It's laid out while its pass is still reading the boxes of
    // everything else.
    void
    run_popup(ui_context ctx, int index)
    {
        alia_layout_detached& popup = popups[index];
        if (!is_refresh_event(ctx))
        {
            alia_vec2f const size
                = alia_layout_detached_measure(ctx, &popup, {200.f, 200.f});
            alia_layout_detached_assign(ctx, &popup, size);
        }
        alia_layout_detached_begin(ctx, &popup);
        column(ctx, [&] {
            for (int i = 0; i != 8; ++i)
                run_leaf(ctx, {float(10 + index % 9), float(i)});
        });
        alia_layout_detached_end(ctx);
    }

    void
    controller(ui_context ctx)
    {
        boxes.clear();
        column(ctx, [&] {
            key_scope(ctx, [&](alia_substrate_key_scope* sections) {
                key_scope(ctx, [&](alia_substrate_key_scope* popup_scope) {
                    for (int i = 0; i != section_count; ++i)
                    {
                        alia_id_view const id = alia_id_make_i32(i);
                        keyed_block(
                            ctx, sections, id, [&] { run_section(ctx, i); });
                        if (i % 10 == 0)
                        {
                            keyed_block(ctx, popup_scope, id, [&] {
                                run_popup(ctx, i);
                            });
                        }
                    }
                });
            });
        });
    }

    void
    update(int new_section_count)
    {
        section_count = new_section_count;
        alia_ui_mark_dirty(rig.ui);
        alia_ui_system_update(rig.ui);
    }
};

} // namespace

TEST_CASE("layout doesn't depend on where chunks end")
{
    // Without virtual memory, the pools for layout add chunks as they grow.
    // Freed ones are overwritten, so anything that still refers to one shows
    // up as a difference from a UI whose pools grow in place.
    static alia_memory_ops const system = alia_memory_ops_system();
    alia_memory_ops chunked_ops = system;
    chunked_ops.vm = nullptr;
    chunked_ops.heap.free
        = [](void* user, void* ptr, size_t size, size_t alignment) {
              if (ptr)
                  std::memset(ptr, 0xcd, size);
              system.heap.free(user, ptr, size, alignment);
          };
    chunk_test_ui in_place(system);
    chunk_test_ui chunked(chunked_ops);

    // Each of these needs more memory than the ones before it, so the chunks
    // end in different places.
    for (int section_count : {1, 5, 17, 60, 130, 131, 300, 700, 20})
    {
        CAPTURE(section_count);
        in_place.update(section_count);
        chunked.update(section_count);

        REQUIRE(in_place.boxes.size() >= size_t(section_count) * 20);
        REQUIRE(in_place.boxes.size() == chunked.boxes.size());
        int differences = 0;
        for (size_t i = 0; i != in_place.boxes.size(); ++i)
        {
            if (std::memcmp(
                    &in_place.boxes[i], &chunked.boxes[i], sizeof(alia_box))
                != 0)
                ++differences;
        }
        CHECK(differences == 0);
    }

    // Make sure that this did what it's meant to.
    alia_memory_system* const memory = alia_ui_memory(chunked.rig.ui);
    for (alia_ui_pool_name name :
         {ALIA_UI_POOL_LAYOUT_NODES,
          ALIA_UI_POOL_LAYOUT_SCRATCH,
          ALIA_UI_POOL_LAYOUT_PLACEMENT})
    {
        CHECK(
            alia_memory_pool_query(memory, alia_ui_pool(chunked.rig.ui, name))
                .peak_used
            > 64 * 1024);
    }
}
