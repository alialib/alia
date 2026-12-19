// Benchmarks of the layout system.
//
// Each scenario is a component function that emits layout nodes and consumes
// their boxes, and it's timed in three phases:
//
// - refresh: emitting the nodes
// - resolve: measuring them and assigning their boxes
// - spatial: walking the same function again to consume the boxes, as input
//   and output passes do
//
// Nothing is drawn, and there's no input, so a phase's time is that of the
// layout system plus the substrate that text uses.
//
// Times are per leaf, so that scenarios of different sizes can be compared. A
// leaf is whatever the scenario counts as its content: a box, or a word of
// text. The scenarios all have on the order of a thousand.
//
// There are two kinds of scenarios. Most of them repeat a single kind of node,
// so that the cost of a change can be traced to it. The ones under `app/` are
// made to look like the screens of an application, so they show what a change
// means in practice.
//
// Before the times, this prints some numbers for each scenario that are the
// same on every run: the memory that its layout takes and the height that it
// comes out at. If the height changes between two builds, then the scenario
// isn't doing the same work in both, so comparing its times can mislead.
//
// `scripts/compare_benchmarks.py` compares two builds of this. See there (and
// `alia_benchmark_placements` in CMakeLists.txt) for how code and data layouts
// are accounted for. `ALIA_BENCHMARK_LAYOUT_SEED` gives the machine stack and
// the harness's allocation a random offset.

#define ANKERL_NANOBENCH_IMPLEMENT
#include "bench_common.hpp"

#include <alia/test/layout/layout_fixture.hpp>
#include <alia/test/ui/word_text_engine.hpp>

#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/layout/flags.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/text.h>
#include <alia/ui/layout/system.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <random>
#include <string>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace {

// CONTENT

void
leaf(
    alia_ui_context* ctx,
    float width,
    float height,
    alia_layout_flags_t flags = ALIA_DEFAULT_LAYOUT)
{
    alia_box box;
    if (alia_layout_leaf(
            ctx,
            alia_layout_content_metrics_make(alia_vec2f{width, height}),
            flags,
            &box))
    {
        ankerl::nanobench::doNotOptimizeAway(box);
    }
}

// Emit something that's laid out like a checkbox.
void
control(alia_ui_context* ctx)
{
    if (alia_layout_context_is_refresh(ctx))
    {
        alia_layout_control_leaf_emit(ctx, alia_vec2f{28.f, 28.f}, 0);
    }
    else
    {
        alia_box const box = alia_layout_consume_box(ctx);
        ankerl::nanobench::doNotOptimizeAway(box);
    }
}

void
text(
    alia_ui_context* ctx,
    char const* content,
    alia_layout_flags_t flags = ALIA_DEFAULT_LAYOUT)
{
    alia_text(ctx, flags, alia_text_literal(content), nullptr);
}

char const ten_words[] = "the quick brown fox jumps over a very lazy dog";

char const fifty_words[]
    = "Layout nodes are emitted into a buffer during the refresh pass and "
      "resolved in three phases which measure the widths that they need then "
      "assign those widths and measure the heights that result and finally "
      "assign a box to every node so that later passes can walk the same tree";

void
paragraph(alia_ui_context* ctx, char const* content, alia_layout_flags_t flags)
{
    alia_layout_flow_begin(ctx, flags, alia_edge_offsets{}, 0.f, 0.f, 0.f);
    text(ctx, content);
    alia_layout_flow_end(ctx);
}

// Emit something that's laid out like a labeled checkbox with a label that can
// wrap. (The label has ten words.)
void
labeled_control(alia_ui_context* ctx)
{
    alia_layout_row_begin(ctx, ALIA_FILL_X, 0.f);
    control(ctx);
    alia_layout_margin_begin(ctx, alia_edge_offsets{0.f, 4.f, 4.f, 4.f});
    paragraph(ctx, ten_words, ALIA_GROW | ALIA_BASELINE_Y);
    alia_layout_margin_end(ctx);
    alia_layout_row_end(ctx);
}

// Emit something that's laid out like a button.
void
button(alia_ui_context* ctx, char const* label)
{
    alia_layout_inset_begin(
        ctx,
        alia_edge_offsets{12.f, 12.f, 6.f, 6.f},
        ALIA_BASELINE_Y | ALIA_REPORT_BOX);
    if (!alia_layout_context_is_refresh(ctx))
    {
        alia_box const box = alia_layout_consume_box(ctx);
        ankerl::nanobench::doNotOptimizeAway(box);
    }
    text(ctx, label);
    alia_layout_inset_end(ctx);
}

// SINGLE NODE TYPES

// rows of fixed content in a column
void
rows(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, 0, 0.f);
    for (int i = 0; i != 250; ++i)
    {
        alia_layout_row_begin(ctx, 0, 4.f);
        for (int j = 0; j != 4; ++j)
            leaf(ctx, 20.f, float(10 + (i + j) % 8));
        alia_layout_row_end(ctx);
    }
    alia_layout_column_end(ctx);
}

// the same rows, but with half of the content growing to fill them
void
growing_rows(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, 0, 0.f);
    for (int i = 0; i != 250; ++i)
    {
        alia_layout_row_begin(ctx, 0, 4.f);
        for (int j = 0; j != 4; ++j)
        {
            leaf(
                ctx,
                20.f,
                float(10 + (i + j) % 8),
                (j & 1) ? ALIA_GROW | ALIA_FILL_X : 0);
        }
        alia_layout_row_end(ctx);
    }
    alia_layout_column_end(ctx);
}

// rows and columns nested 16 deep, with a leaf at each level
void
nested_level(alia_ui_context* ctx, int depth)
{
    if (depth == 0)
        return;
    if (depth & 1)
        alia_layout_row_begin(ctx, 0, 0.f);
    else
        alia_layout_column_begin(ctx, 0, 0.f);
    leaf(ctx, 10.f, 10.f);
    nested_level(ctx, depth - 1);
    if (depth & 1)
        alia_layout_row_end(ctx);
    else
        alia_layout_column_end(ctx);
}

void
deep_nesting(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, 0, 0.f);
    for (int i = 0; i != 64; ++i)
        nested_level(ctx, 16);
    alia_layout_column_end(ctx);
}

// leaves that are each inside of four wrappers
void
wrappers(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, 0, 0.f);
    for (int i = 0; i != 1000; ++i)
    {
        alia_layout_margin_begin(ctx, alia_edge_offsets_make_uniform(4.f));
        alia_layout_growth_override_begin(ctx, 0.f);
        alia_layout_min_size_begin(ctx, alia_vec2f{40.f, 12.f});
        alia_layout_inset_begin(ctx, alia_edge_offsets_make_uniform(2.f), 0);
        leaf(ctx, 20.f, 10.f);
        alia_layout_inset_end(ctx);
        alia_layout_min_size_end(ctx);
        alia_layout_growth_override_end(ctx);
        alia_layout_margin_end(ctx);
    }
    alia_layout_column_end(ctx);
}

void
grid(alia_ui_context* ctx, void*)
{
    alia_layout_grid_handle const handle = alia_layout_grid_begin(ctx, 0);
    for (int i = 0; i != 100; ++i)
    {
        alia_layout_grid_row_begin(ctx, handle, 0);
        for (int j = 0; j != 10; ++j)
            leaf(ctx, float(20 + (i * j) % 30), 10.f, j == 5 ? ALIA_GROW : 0);
        alia_layout_grid_row_end(ctx);
    }
    alia_layout_grid_end(ctx);
}

void
zstacks(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, 0, 0.f);
    for (int i = 0; i != 333; ++i)
    {
        alia_layout_zstack_begin(ctx, 0);
        leaf(ctx, 100.f, 20.f, ALIA_FILL);
        leaf(ctx, 20.f, 10.f, ALIA_CENTER_X | ALIA_CENTER_Y);
        leaf(ctx, 10.f, 10.f, ALIA_ALIGN_RIGHT | ALIA_ALIGN_TOP);
        alia_layout_zstack_end(ctx);
    }
    alia_layout_column_end(ctx);
}

// FLOWS

void
begin_flow(alia_ui_context* ctx, float padding = 0.f)
{
    alia_layout_flow_begin(
        ctx, 0, alia_edge_offsets_make_uniform(padding), 4.f, 4.f, 0.f);
}

void
flow_of_leaves(alia_ui_context* ctx, void*)
{
    begin_flow(ctx);
    for (int i = 0; i != 1000; ++i)
        leaf(ctx, float(20 + i % 30), 10.f);
    alia_layout_flow_end(ctx);
}

// a flow with padded flows nested in it, like styled spans in text
void
flow_of_spans(alia_ui_context* ctx, void*)
{
    begin_flow(ctx);
    for (int i = 0; i != 250; ++i)
    {
        begin_flow(ctx, 2.f);
        for (int j = 0; j != 4; ++j)
            leaf(ctx, float(20 + (i + j) % 30), 10.f);
        alia_layout_flow_end(ctx);
    }
    alia_layout_flow_end(ctx);
}

// a flow whose children are rows, which it can't break
void
flow_of_rows(alia_ui_context* ctx, void*)
{
    begin_flow(ctx);
    for (int i = 0; i != 250; ++i)
    {
        alia_layout_row_begin(ctx, 0, 4.f);
        for (int j = 0; j != 4; ++j)
            leaf(ctx, float(20 + (i + j) % 30), 10.f);
        alia_layout_row_end(ctx);
    }
    alia_layout_flow_end(ctx);
}

// flows and rows nested in each other, 8 of each - Flows measure rows on their
// own, so this would show a cost that multiplies with each level.
void
nested_flow_level(alia_ui_context* ctx, int depth)
{
    begin_flow(ctx);
    leaf(ctx, 20.f, 10.f);
    if (depth > 1)
    {
        alia_layout_row_begin(ctx, 0, 4.f);
        leaf(ctx, 20.f, 10.f);
        nested_flow_level(ctx, depth - 1);
        alia_layout_row_end(ctx);
    }
    else
    {
        leaf(ctx, 20.f, 10.f);
    }
    alia_layout_flow_end(ctx);
}

void
nested_flows_of_rows(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, 0, 0.f);
    for (int i = 0; i != 64; ++i)
        nested_flow_level(ctx, 8);
    alia_layout_column_end(ctx);
}

// cards that are each a column
void
block_flow_of_cards(alia_ui_context* ctx, void*)
{
    alia_layout_block_flow_begin(ctx, 0, 8.f, 8.f, 0.f);
    for (int i = 0; i != 250; ++i)
    {
        alia_layout_column_begin(ctx, ALIA_GROW, 4.f);
        for (int j = 0; j != 4; ++j)
            leaf(ctx, float(100 + (i + j) % 30), 10.f);
        alia_layout_column_end(ctx);
    }
    alia_layout_block_flow_end(ctx);
}

// TEXT

void
paragraphs(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, 0, 8.f);
    for (int i = 0; i != 20; ++i)
        paragraph(ctx, fifty_words, 0);
    alia_layout_column_end(ctx);
}

// single lines of text, which aren't in flows
void
single_lines(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, 0, 0.f);
    for (int i = 0; i != 100; ++i)
        text(ctx, ten_words);
    alia_layout_column_end(ctx);
}

void
labeled_controls(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, 0, 0.f);
    for (int i = 0; i != 100; ++i)
        labeled_control(ctx);
    alia_layout_column_end(ctx);
}

// APPLICATION SCREENS

// a navigation sidebar beside a long page of settings
void
settings_screen(alia_ui_context* ctx, void*)
{
    alia_layout_row_begin(ctx, ALIA_GROW, 0.f);

    alia_layout_min_size_begin(ctx, alia_vec2f{240.f, 0.f});
    alia_layout_inset_begin(
        ctx, alia_edge_offsets_make_uniform(16.f), ALIA_FILL);
    alia_layout_column_begin(ctx, 0, 4.f);
    for (int i = 0; i != 20; ++i)
    {
        alia_layout_row_begin(ctx, 0, 8.f);
        leaf(ctx, 16.f, 16.f, ALIA_CENTER_Y);
        text(ctx, "Preferences", ALIA_GROW);
        leaf(ctx, 8.f, 8.f, ALIA_CENTER_Y);
        alia_layout_row_end(ctx);
    }
    alia_layout_column_end(ctx);
    alia_layout_inset_end(ctx);
    alia_layout_min_size_end(ctx);

    alia_layout_inset_begin(
        ctx, alia_edge_offsets_make_uniform(24.f), ALIA_GROW | ALIA_FILL);
    alia_layout_column_begin(ctx, 0, 16.f);
    for (int i = 0; i != 10; ++i)
    {
        alia_layout_column_begin(ctx, 0, 8.f);
        text(ctx, "Section");
        paragraph(ctx, fifty_words, 0);
        labeled_control(ctx);
        labeled_control(ctx);
        alia_layout_row_begin(ctx, 0, 8.f);
        text(ctx, "Volume");
        leaf(ctx, 100.f, 32.f, ALIA_GROW | ALIA_FILL_X);
        text(ctx, "50%");
        alia_layout_row_end(ctx);
        alia_layout_column_end(ctx);
    }
    alia_layout_column_end(ctx);
    alia_layout_inset_end(ctx);

    alia_layout_row_end(ctx);
}

// a toolbar above a table
void
table_screen(alia_ui_context* ctx, void*)
{
    alia_layout_column_begin(ctx, ALIA_GROW, 8.f);

    alia_layout_row_begin(ctx, 0, 8.f);
    text(ctx, "Builds", ALIA_GROW);
    for (int i = 0; i != 5; ++i)
        button(ctx, "Action");
    alia_layout_row_end(ctx);

    alia_layout_grid_handle const handle = alia_layout_grid_begin(ctx, 0);
    for (int i = 0; i != 100; ++i)
    {
        alia_layout_grid_row_begin(ctx, handle, ALIA_FILL_X);
        control(ctx);
        text(ctx, (i % 3) ? "main" : "feature/natural-sizes");
        paragraph(ctx, ten_words, ALIA_GROW | ALIA_BASELINE_Y);
        text(ctx, (i % 5) ? "Passed" : "Failed");
        button(ctx, "Open");
        alia_layout_grid_row_end(ctx);
    }
    alia_layout_grid_end(ctx);

    alia_layout_column_end(ctx);
}

// cards that wrap, with text that wraps within them
void
dashboard_screen(alia_ui_context* ctx, void*)
{
    alia_layout_inset_begin(
        ctx, alia_edge_offsets_make_uniform(24.f), ALIA_FILL);
    alia_layout_block_flow_begin(ctx, ALIA_FILL_X, 16.f, 16.f, 0.f);
    for (int i = 0; i != 40; ++i)
    {
        alia_layout_min_size_begin(ctx, alia_vec2f{280.f, 0.f});
        alia_layout_inset_begin(
            ctx,
            alia_edge_offsets_make_uniform(16.f),
            ALIA_GROW | ALIA_FILL | ALIA_REPORT_BOX);
        if (!alia_layout_context_is_refresh(ctx))
        {
            alia_box const box = alia_layout_consume_box(ctx);
            ankerl::nanobench::doNotOptimizeAway(box);
        }
        alia_layout_column_begin(ctx, 0, 8.f);
        alia_layout_row_begin(ctx, 0, 8.f);
        leaf(ctx, 20.f, 20.f, ALIA_CENTER_Y);
        text(ctx, "Deployment", ALIA_GROW);
        button(ctx, "Edit");
        alia_layout_row_end(ctx);
        paragraph(ctx, ten_words, 0);
        alia_layout_flow_begin(ctx, 0, alia_edge_offsets{}, 6.f, 6.f, 0.f);
        for (int j = 0; j != 5; ++j)
        {
            alia_layout_inset_begin(
                ctx, alia_edge_offsets{8.f, 8.f, 2.f, 2.f}, ALIA_BASELINE_Y);
            text(ctx, "stable");
            alia_layout_inset_end(ctx);
        }
        alia_layout_flow_end(ctx);
        alia_layout_column_end(ctx);
        alia_layout_inset_end(ctx);
        alia_layout_min_size_end(ctx);
    }
    alia_layout_block_flow_end(ctx);
    alia_layout_inset_end(ctx);
}

// HARNESS

struct scenario
{
    char const* name;
    void (*fn)(alia_ui_context*, void*);
    // number of boxes and words in it
    uint32_t leaf_count;
    float available_width;
};

scenario const scenarios[] = {
    {"container/rows", rows, 1000, 1000.f},
    {"container/growing_rows", growing_rows, 1000, 1000.f},
    {"container/deep_nesting", deep_nesting, 1024, 1000.f},
    {"container/wrappers", wrappers, 1000, 1000.f},
    {"container/grid", grid, 1000, 1000.f},
    {"container/zstacks", zstacks, 999, 1000.f},
    {"flow/leaves", flow_of_leaves, 1000, 600.f},
    {"flow/spans", flow_of_spans, 1000, 600.f},
    {"flow/rows", flow_of_rows, 1000, 600.f},
    {"flow/nested_rows", nested_flows_of_rows, 1024, 1000.f},
    {"flow/block_cards", block_flow_of_cards, 1000, 1000.f},
    {"text/paragraphs", paragraphs, 1000, 600.f},
    // the same paragraphs in so much space that they don't wrap
    {"text/paragraphs_wide", paragraphs, 1000, 10'000.f},
    {"text/single_lines", single_lines, 1000, 1000.f},
    {"text/labeled_controls", labeled_controls, 1100, 300.f},
    {"app/settings", settings_screen, 60 + 10 * (1 + 50 + 22 + 3), 1000.f},
    {"app/table", table_screen, 6 + 100 * (1 + 1 + 10 + 1 + 1), 1000.f},
    {"app/dashboard", dashboard_screen, 40 * (3 + 10 + 5), 1000.f},
};

size_t
pool_peak(alia_layout_system const& system, alia_memory_pool_id pool)
{
    alia_memory_pool_stats const stats
        = alia_memory_pool_query(system.memory, pool);
    return stats.peak_used > stats.used ? stats.peak_used : stats.used;
}

// Print the numbers for `s` that don't depend on time. Return false if it
// didn't lay anything out.
bool
report_shape(scenario const& s, layout_fixture* fixture)
{
    alia_layout_system const& system = *layout_fixture_layout_system(fixture);
    float const height = system.content_height;
    std::printf(
        "%-24s  %6u  %10.1f  %13.1f  %15.1f  %8.1f\n",
        s.name,
        unsigned(s.leaf_count),
        double(layout_fixture_node_arena_stats(fixture).used) / s.leaf_count,
        double(pool_peak(system, system.scratch_pool)) / s.leaf_count,
        double(system.placement.high_water) / s.leaf_count,
        double(height));
    return height > 0.f;
}

// Set up `s` in a new fixture, and call `fn` with it. Return false if
// something goes wrong.
template<class Fn>
bool
with_scenario(scenario const& s, Fn&& fn)
{
    // Each scenario gets its own fixture, since the fixture's root block
    // keeps the type that its first refresh discovers.
    layout_fixture* fixture = layout_fixture_create();
    if (!fixture)
        return false;

    alia::test::word_text_engine engine;
    engine.character_width = 7.f;
    float const font_size = 14.f;
    layout_fixture_set_font(
        fixture,
        alia_resolved_font{
            .typeface
            = {.id = 1,
               .generation = 0,
               .engine = &engine.base,
               .engine_handle = nullptr},
            .size = font_size,
            .metrics = alia::test::word_text_engine::metrics_for(font_size)});

    alia_vec2f const available{s.available_width, 800.f};
    layout_fixture_run_refresh_impl(fixture, s.fn, nullptr);
    layout_fixture_resolve(fixture, available);

    bool const success = fn(fixture, available);
    layout_fixture_destroy(fixture);
    return success;
}

int
run_benchmarks(int argc, char** argv)
{
    std::printf(
        "%-24s  %6s  %10s  %13s  %15s  %8s\n",
        "scenario",
        "leaves",
        "node bytes",
        "scratch bytes",
        "placement bytes",
        "height");
    for (scenario const& s : scenarios)
    {
        bool const success
            = with_scenario(s, [&](layout_fixture* fixture, alia_vec2f) {
                  return report_shape(s, fixture);
              });
        if (!success)
        {
            std::fprintf(stderr, "%s didn't lay anything out.\n", s.name);
            return 1;
        }
    }
    std::printf("(The bytes are per leaf.)\n\n");

    // The scenarios are big enough that a few iterations are plenty.
    ankerl::nanobench::Bench bench = make_bench(10);
    bench.title("layout").unit("leaf");
    for (scenario const& s : scenarios)
    {
        bench.batch(s.leaf_count);
        std::string const prefix = std::string(s.name) + "/";
        bool const success = with_scenario(
            s, [&](layout_fixture* fixture, alia_vec2f available) {
                bench.run(prefix + "refresh", [&] {
                    layout_fixture_run_refresh_impl(fixture, s.fn, nullptr);
                });
                bench.run(prefix + "resolve", [&] {
                    layout_fixture_resolve(fixture, available);
                });
                bench.run(prefix + "spatial", [&] {
                    layout_fixture_run_spatial_impl(fixture, s.fn, nullptr);
                });
                return true;
            });
        if (!success)
            return 1;
    }

    ankerl::nanobench::render(
        ankerl::nanobench::templates::csv(), bench, std::cout);
    if (!benchmark_smoke_mode())
    {
        std::ofstream json_out(
            argc > 1 ? argv[1] : "layout_benchmark_results.json");
        bench.render(ankerl::nanobench::templates::json(), json_out);
    }
    return 0;
}

} // namespace

int
main(int argc, char** argv)
{
    char const* const seed = std::getenv("ALIA_BENCHMARK_LAYOUT_SEED");
    if (seed && std::atoi(seed) > 0)
    {
        std::minstd_rand random(std::strtoul(seed, nullptr, 10));
        // Use up to 4 KiB of the stack and of the heap before running the
        // benchmarks. The pointers are volatile so that the space isn't
        // optimized away. (The heap's is never freed.)
        size_t const depth = 16 * (1 + random() % 256);
#if defined(_MSC_VER)
        void* volatile stack_offset = _alloca(depth);
#else
        void* volatile stack_offset = __builtin_alloca(depth);
#endif
        void* volatile heap_offset = std::malloc(16 * (1 + random() % 256));
        (void) stack_offset;
        (void) heap_offset;
    }
    return run_benchmarks(argc, argv);
}
