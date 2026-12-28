// Benchmarks of a table with a thousand keyed rows
//
// This is modeled on js-framework-benchmark
// (https://github.com/krausest/js-framework-benchmark), which compares web
// frameworks by how long they take to change a table. Each row has an ID, a
// label that selects the row when it's clicked and a button that removes it.
//
// Unlike the substrate and layout benchmarks, this runs a whole UI: component
// code written with the C++ API, the widget library, the MSDF text engine and
// a UI system. Only the window, the renderer and the font are missing.
//
// Each operation changes the application's data and then runs one frame, which
// is timed in three stages:
//
// - refresh: running the component code, including creating the new rows and
//   destroying the old ones
// - layout: measuring everything and assigning boxes
// - output: building the display list
//
// Changing the data isn't timed. Neither is drawing the display list. That
// also means that these times can't be compared with the ones that
// js-framework-benchmark publishes, which include updating the DOM and
// everything else that the browser does until it has painted.
//
// Note that nothing here skips rows that didn't change or that are scrolled
// out of view, since Alia can't do either yet.
//
// The operations are these. The names on the right are the ones that
// js-framework-benchmark uses.
//
// - `create`: create 1,000 rows                          (create rows)
// - `create_10k`: create 10,000 rows                     (create many rows)
// - `replace`: replace all of the rows with new ones     (replace all rows)
// - `append`: add 1,000 rows to the 1,000 that exist     (append rows)
// - `update`: change the label of every tenth row        (partial update)
// - `select`: highlight another row                      (select row)
// - `swap`: swap the second row and the second to last   (swap rows)
// - `remove`: remove a row from the middle               (remove row)
// - `clear`: remove all of the rows                      (clear rows)
// - `unchanged`: refresh without changing anything
// - `hover`: move the pointer from one row to another - This is an input
//   event, so it goes through a whole update, and only its total is timed.
//
// The exact sizes of the tables aren't always the same as in
// js-framework-benchmark.
//
// Before the times, this prints counts for each operation that don't depend
// on the machine's speed: how many allocations it makes, how much memory the
// UI is using afterwards and how much there is to draw. It also checks that
// each operation did what it was supposed to, and fails if one didn't.
//
// On the web, it also prints how big the heap gets and how much of it is
// unused.
//
// `scripts/compare_benchmarks.py` compares two builds of this.
// `ALIA_BENCHMARK_LAYOUT_SEED` gives the machine stack and the heap a random
// offset, as it does for the layout benchmarks.

#include "bench_common.hpp"
#include "headless_ui.hpp"

#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/events.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/kernel/actions/basic.hpp>
#include <alia/kernel/substrate.hpp>
#include <alia/kernel/text_buffer.hpp>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library/button.hpp>
#include <alia/ui/library/scroll_view.hpp>
#include <alia/ui/text.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#if defined(_MSC_VER) || defined(__EMSCRIPTEN__)
#include <malloc.h>
#endif

using namespace alia;

namespace {

// DATA

struct table_row
{
    int id;
    std::string label;
    // incremented whenever `label` changes
    uint64_t label_revision = 0;
};

struct table_data
{
    std::vector<table_row> rows;
    // ID of the selected row, or 0 if there is none
    int selected = 0;
    int next_id = 1;
    std::minstd_rand random;

    // Add `count` rows with new IDs and random labels to the end.
    void
    add_rows(int count)
    {
        static char const* const adjectives[]
            = {"pretty",   "large", "big",    "small",     "tall",
               "short",    "long",  "plain",  "elegant",   "easy",
               "handsome", "clean", "fancy",  "expensive", "cheap",
               "modern",   "quick", "narrow", "helpful",   "odd"};
        static char const* const colors[] = {
            "red",
            "yellow",
            "blue",
            "green",
            "pink",
            "brown",
            "purple",
            "white",
            "black",
            "orange"};
        static char const* const nouns[] = {
            "table",
            "chair",
            "house",
            "desk",
            "lamp",
            "sandwich",
            "car",
            "keyboard",
            "mouse",
            "pencil"};
        auto const pick = [&](auto const& words) {
            return words[random() % std::size(words)];
        };
        for (int i = 0; i != count; ++i)
        {
            std::string label = pick(adjectives);
            label += ' ';
            label += pick(colors);
            label += ' ';
            label += pick(nouns);
            rows.push_back({.id = next_id++, .label = std::move(label)});
        }
    }
};

// UI

// what the last refresh saw - This is only recorded while checking the
// operations, not while timing them.
struct row_probe
{
    struct entry
    {
        int row_id;
        alia_instance_id instance_id;
    };
    std::vector<entry> rows;
};

void
table_row_view(
    ui_context ctx, table_data& data, table_row const& r, row_probe* probe)
{
    alia_instance_id const instance_id
        = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    if (probe && is_refresh_event(ctx))
        probe->rows.push_back({r.id, instance_id});

    int const id = r.id;
    alia_box box{};
    inset(ctx, padding(2.f) | report_box(box), FILL_X, [&] {
        if (data.selected == id && alia_is_draw_pass(ctx))
        {
            alia_draw_box(
                ctx,
                {instance_id, 0},
                alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                box,
                {.fill_color = alia_palette_color_srgba(
                     alia_palette_active(ctx), ALIA_STYLE_COLOR_PRIMARY)});
        }
        row(ctx, FILL_X, [&] {
            text(ctx, as_text(ctx, id), width(80.f));
            button(
                ctx, callback([&data, id] { data.selected = id; }), GROW, [&] {
                    text(
                        ctx,
                        alia_text_input_signal_make(
                            r.label.data(),
                            r.label.size(),
                            alia_id_make_u64(r.label_revision)),
                        FLUSH);
                });
            button(ctx, "x", callback([&data, id] {
                       std::erase_if(data.rows, [id](table_row const& other) {
                           return other.id == id;
                       });
                   }));
        });
    });
}

void
table_view(ui_context ctx, table_data& data, row_probe* probe)
{
    if (probe && is_refresh_event(ctx))
        probe->rows.clear();
    scroll_view(ctx, SCROLL_VIEW_Y, GROW | FILL, [&] {
        column(ctx, FILL_X, [&] {
            key_scope(ctx, [&](alia_substrate_key_scope* scope) {
                for (table_row const& r : data.rows)
                {
                    keyed_block(ctx, scope, alia_id_make_i32(r.id), [&] {
                        table_row_view(ctx, data, r, probe);
                    });
                }
            });
        });
    });
}

// OPERATIONS

struct operation
{
    char const* name;
    // number of rows that the table has before the operation
    int row_count;
    // Make the change that's timed.
    void (*apply)(table_data& data);
    // Put `data` back into a state that `apply` can be applied to again. The
    // frame that follows isn't timed.
    void (*restore)(table_data& data);
    // number of rows that the table should have afterwards
    int expected_row_count;
};

void
append_to_labels(table_data& data, char const* suffix)
{
    for (size_t i = 0; i < data.rows.size(); i += 10)
    {
        data.rows[i].label += suffix;
        ++data.rows[i].label_revision;
    }
}

void
remove_from_labels(table_data& data, size_t length)
{
    for (size_t i = 0; i < data.rows.size(); i += 10)
    {
        std::string& label = data.rows[i].label;
        label.resize(label.size() - length);
        ++data.rows[i].label_revision;
    }
}

void
leave_alone(table_data&)
{
}

operation const operations[] = {
    {"create",
     0,
     [](table_data& data) { data.add_rows(1'000); },
     [](table_data& data) { data.rows.clear(); },
     1'000},
    {"create_10k",
     0,
     [](table_data& data) { data.add_rows(10'000); },
     [](table_data& data) { data.rows.clear(); },
     10'000},
    {"replace",
     1'000,
     [](table_data& data) {
         data.rows.clear();
         data.add_rows(1'000);
     },
     leave_alone,
     1'000},
    {"append",
     1'000,
     [](table_data& data) { data.add_rows(1'000); },
     [](table_data& data) {
         data.rows.erase(data.rows.begin() + 1'000, data.rows.end());
     },
     2'000},
    {"update",
     1'000,
     [](table_data& data) { append_to_labels(data, " !!!"); },
     [](table_data& data) { remove_from_labels(data, 4); },
     1'000},
    {"select",
     1'000,
     [](table_data& data) {
         data.selected
             = data.rows[data.selected == data.rows[1].id ? 2 : 1].id;
     },
     leave_alone,
     1'000},
    {"swap",
     1'000,
     [](table_data& data) { std::swap(data.rows[1], data.rows[998]); },
     leave_alone,
     1'000},
    {"remove",
     1'000,
     [](table_data& data) { data.rows.erase(data.rows.begin() + 500); },
     [](table_data& data) { data.add_rows(1); },
     999},
    {"clear",
     1'000,
     [](table_data& data) { data.rows.clear(); },
     [](table_data& data) { data.add_rows(1'000); },
     0},
    {"unchanged", 1'000, leave_alone, leave_alone, 1'000},
};

// the UI for one operation, with its data - Each operation gets its own, so
// that what ran before it doesn't matter.
struct table_fixture
{
    table_data data;
    row_probe probe;
    // whether `probe` is recorded
    bool probing = false;
    headless_ui ui;

    // `max_row_count` is the most rows that the table will have.
    table_fixture(int row_count, int max_row_count)
        : ui(
              {1000, 800},
              [this](alia_ui_context* ctx) {
                  table_view(
                      ui_context{ctx}, data, probing ? &probe : nullptr);
              },
              max_row_count > 2'400)
    {
        data.add_rows(row_count);
        ui.run_frame();
    }
};

// Get the most rows that the table has while `op` is run.
int
max_row_count(operation const& op)
{
    return (std::max) (op.row_count, op.expected_row_count);
}

// Get the center of the label button of the row at `index`, which must be
// visible.
alia_vec2f
label_center(table_fixture const& fixture, int index)
{
    // The elements are in the order that the rows emit them: the label button
    // and then the other button, for each row.
    alia_display_list const& list = fixture.ui.display_list();
    int remaining = index * 2;
    for (alia_element_index i = 0; i != list.element_count; ++i)
    {
        alia_display_element const& element = list.elements[i];
        if ((element.flags & ALIA_REGION_MOUSE) != 0 && remaining-- == 0)
        {
            alia_vec2f const origin = list.resolved[element.scope].origin;
            return {
                origin.x + element.box.min.x + element.box.size.x * 0.5f,
                origin.y + element.box.min.y + element.box.size.y * 0.5f};
        }
    }
    return {-1.f, -1.f};
}

// CHECKS

// Fail with `message` if `condition` is false.
bool
check(bool condition, char const* name, char const* message)
{
    if (!condition)
        std::fprintf(stderr, "%s: %s\n", name, message);
    return condition;
}

// Check that the UI shows the rows that are in the data, in the right order,
// and that rows that were there before (according to `before`) are still the
// same ones.
bool
check_rows(
    char const* name, table_fixture const& fixture, row_probe const& before)
{
    std::vector<table_row> const& rows = fixture.data.rows;
    std::vector<row_probe::entry> const& seen = fixture.probe.rows;
    if (!check(seen.size() == rows.size(), name, "wrong number of rows"))
        return false;
    std::vector<row_probe::entry> known = before.rows;
    auto const by_row_id
        = [](row_probe::entry const& a, row_probe::entry const& b) {
              return a.row_id < b.row_id;
          };
    std::sort(known.begin(), known.end(), by_row_id);
    for (size_t i = 0; i != rows.size(); ++i)
    {
        if (!check(seen[i].row_id == rows[i].id, name, "wrong order"))
            return false;
        auto const old
            = std::lower_bound(known.begin(), known.end(), seen[i], by_row_id);
        if (old != known.end() && old->row_id == seen[i].row_id
            && !check(
                alia_instance_id_equal(old->instance_id, seen[i].instance_id),
                name,
                "a row was created again"))
        {
            return false;
        }
    }
    return true;
}

// Check that the selected row (and nothing else) is highlighted.
bool
check_highlight(char const* name, table_fixture const& fixture)
{
    alia_display_list const& list = fixture.ui.display_list();
    for (row_probe::entry const& r : fixture.probe.rows)
    {
        alia_draw_id const highlight_id = {r.instance_id, 0};
        bool const highlighted = std::any_of(
            list.headers,
            list.headers + list.header_count,
            [&](alia_draw_command_header const& header) {
                return alia_draw_id_equal(header.draw_id, highlight_id);
            });
        bool const selected = r.row_id == fixture.data.selected;
        // Looking for every row's highlight would take a while, so only look
        // for the first few. (The operations only select those.)
        if (&r - fixture.probe.rows.data() == 10)
            break;
        if (!check(highlighted == selected, name, "wrong highlight"))
            return false;
    }
    return true;
}

size_t
total_label_length(table_data const& data)
{
    size_t length = 0;
    for (table_row const& r : data.rows)
        length += r.label.size();
    return length;
}

// Run `op` once, check its result and print its counts. Return whether it did
// what it was supposed to.
bool
check_and_report(operation const& op)
{
    table_fixture fixture(op.row_count, max_row_count(op));
    // Apply the operation once first, so that the counts aren't those of the
    // first time that anything happens.
    op.apply(fixture.data);
    fixture.ui.run_frame();
    op.restore(fixture.data);
    fixture.probing = true;
    fixture.ui.run_frame();
    row_probe const before = fixture.probe;
    size_t const text_before = total_label_length(fixture.data);
    size_t const payload_before = fixture.ui.display_list().payload_size;

    op.apply(fixture.data);
    allocation_counts const start = total_allocations;
    // Recording the rows would count too.
    fixture.probing = false;
    fixture.ui.run_frame();
    allocation_counts const end = total_allocations;
    fixture.probing = true;
    fixture.ui.run_frame();

    alia_display_list const& list = fixture.ui.display_list();
    ui_memory const memory = fixture.ui.memory();
    std::printf(
        "%-12s  %6d  %8llu  %10.1f  %14.1f  %10.1f  %8u  %8u  %10.1f\n",
        op.name,
        int(fixture.data.rows.size()),
        (unsigned long long) (end.count - start.count),
        double(end.bytes - start.bytes) / 1024,
        double(memory.persistent) / 1024,
        double(memory.layout) / 1024,
        unsigned(list.element_count),
        unsigned(list.header_count),
        double(list.payload_size) / 1024);

    // Each row has two elements (its buttons), and the scroll view has a few
    // of its own, depending on whether its scrollbar is showing.
    int const other_elements
        = int(list.element_count) - 2 * int(fixture.data.rows.size());
    return check(
               int(fixture.data.rows.size()) == op.expected_row_count,
               op.name,
               "the operation didn't leave the expected rows")
        && check_rows(op.name, fixture, before)
        && check_highlight(op.name, fixture)
        && check(
               before.rows.size() != fixture.data.rows.size()
                   || total_label_length(fixture.data) <= text_before
                   || list.payload_size > payload_before,
               op.name,
               "the labels got longer, but what's drawn didn't")
        && check(
               other_elements >= 0 && other_elements < 10,
               op.name,
               "wrong number of elements");
}

// Check that input reaches the rows: that moving the pointer (as `hover` does)
// changes what's under it, and that clicking on a label selects its row.
bool
check_input()
{
    table_fixture fixture(1'000, 1'000);
    fixture.probing = true;
    alia_ui_system* const ui = fixture.ui.ui;
    alia_vec2f const positions[2]
        = {label_center(fixture, 1), label_center(fixture, 2)};
    alia_element_id under_pointer[2];
    for (int i = 0; i != 2; ++i)
    {
        alia_ui_enqueue_mouse_motion(ui, positions[i]);
        alia_ui_system_update(ui);
        under_pointer[i] = ui->input.element_under_pointer;
    }
    if (!check(
            alia_element_id_is_valid(under_pointer[0])
                && alia_element_id_is_valid(under_pointer[1])
                && !alia_element_id_equal(under_pointer[0], under_pointer[1]),
            "hover",
            "the pointer didn't move from one row to another"))
    {
        return false;
    }
    alia_ui_enqueue_mouse_press(ui, positions[0], ALIA_BUTTON_LEFT, 0);
    alia_ui_enqueue_mouse_release(ui, positions[0], ALIA_BUTTON_LEFT, 0);
    alia_ui_system_update(ui);
    return check(
               fixture.data.selected == fixture.data.rows[1].id,
               "hover",
               "clicking on a label didn't select its row")
        && check_highlight("hover", fixture);
}

// TIMES

// Print the shortest of `times` (which are in nanoseconds) as a line of CSV,
// in the same form that nanobench uses. Every sample does the same work, so
// anything beyond the shortest time is interference. On a machine that's quiet
// enough to measure on, this varies less between runs than the median does.
void
print_time(std::string const& name, std::vector<double> const& times)
{
    std::printf(
        "\"table\";\"%s\";\"frame\";1;%.9g\n",
        name.c_str(),
        *std::min_element(times.begin(), times.end()) * 1e-9);
}

// numbers of times to run each operation
struct sample_counts
{
    // for letting caches and the heap settle, without timing it
    int warmup;
    int timed;
};

sample_counts
samples_for(int row_count)
{
    if (benchmark_smoke_mode())
        return {.warmup = 0, .timed = 1};
    // Big tables are slow enough that a few samples are plenty.
    return row_count > 2'000 ? sample_counts{.warmup = 1, .timed = 5}
                             : sample_counts{.warmup = 3, .timed = 15};
}

void
time_operation(operation const& op)
{
    table_fixture fixture(op.row_count, max_row_count(op));
    std::vector<double> refresh, layout, output, total;
    sample_counts const samples = samples_for(max_row_count(op));
    for (int i = -samples.warmup; i != samples.timed; ++i)
    {
        op.apply(fixture.data);
        frame_times const times = fixture.ui.run_frame();
        if (i >= 0)
        {
            refresh.push_back(times.refresh);
            layout.push_back(times.layout);
            output.push_back(times.output);
            total.push_back(times.total());
        }
        if (op.restore != leave_alone)
        {
            op.restore(fixture.data);
            fixture.ui.run_frame();
        }
    }
    std::string const name = op.name;
    print_time(name + "/refresh", refresh);
    print_time(name + "/layout", layout);
    print_time(name + "/output", output);
    print_time(name + "/total", total);
}

void
time_hover()
{
    table_fixture fixture(1'000, 1'000);
    alia_ui_system* const ui = fixture.ui.ui;
    alia_vec2f const positions[2]
        = {label_center(fixture, 1), label_center(fixture, 2)};
    std::vector<double> total;
    sample_counts const samples = samples_for(1'000);
    for (int i = -samples.warmup; i != samples.timed; ++i)
    {
        alia_ui_enqueue_mouse_motion(ui, positions[i & 1]);
        auto const start = std::chrono::steady_clock::now();
        alia_ui_system_update(ui);
        std::chrono::duration<double, std::nano> const elapsed
            = std::chrono::steady_clock::now() - start;
        if (i >= 0)
            total.push_back(elapsed.count());
    }
    print_time("hover/total", total);
}

#if defined(__EMSCRIPTEN__)

void
print_heap_use(char const* name)
{
    struct mallinfo const info = mallinfo();
    auto const kb = [](size_t size) { return double(size) / 1024.; };
    std::printf(
        "%-12s  %10.0f  %10.0f  %10.0f\n",
        name,
        kb(info.arena),
        kb(info.uordblks),
        kb(info.fordblks));
}

// Print how big the heap gets and how much of that is free (i.e., the holes
// between the blocks that are in use). Memory pools can't grow in place on the
// web, so they leave blocks behind, and the heap never shrinks. This has to
// run before anything else, since it can't tell who left what.
void
report_heap()
{
    std::printf(
        "%-12s  %10s  %10s  %10s\n", "heap", "total KB", "used KB", "free KB");
    table_fixture fixture(1'000, 2'000);
    print_heap_use("1,000 rows");
    // Grow the table a bit at a time, like a UI that's in use for a while.
    while (fixture.data.rows.size() < 2'000)
    {
        fixture.data.add_rows(100);
        fixture.ui.run_frame();
    }
    print_heap_use("2,000 rows");
    std::printf("\n");
}

#endif

int
run_benchmarks()
{
#if defined(__EMSCRIPTEN__)
    report_heap();
#endif
    std::printf(
        "%-12s  %6s  %8s  %10s  %14s  %10s  %8s  %8s  %10s\n",
        "operation",
        "rows",
        "allocs",
        "alloc KB",
        "persistent KB",
        "layout KB",
        "elements",
        "commands",
        "command KB");
    for (operation const& op : operations)
    {
        if (!check_and_report(op))
            return 1;
    }
    if (!check_input())
        return 1;
    std::printf("\n");

    std::printf("\"title\";\"name\";\"unit\";\"batch\";\"elapsed\"\n");
    for (operation const& op : operations)
        time_operation(op);
    time_hover();
    return 0;
}

} // namespace

int
main()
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
    return run_benchmarks();
}
