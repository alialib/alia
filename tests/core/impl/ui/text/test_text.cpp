#include <alia/abi/base/ids.h>
#include <alia/abi/base/object.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/signals.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/text_runs.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/events.hpp>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace {

// draw call that a fake text engine received
struct fake_draw
{
    alia_draw_id first_id;
    int first_segment;
    int segment_count;
};

// icon draw call that a fake text engine received
struct fake_icon_draw
{
    alia_draw_id id;
    uint32_t codepoint;
    alia_box box;
};

// A text engine whose measurements can be changed (as if a font had finished
// loading). Every glyph is `advance` wide, and each line of a block (separated
// by newlines) is a single segment. Like a retained engine, it uses one part
// for each time that it draws segments.
struct fake_text_engine
{
    alia_text_engine base;
    float advance = 10.f;
    float line_height = 1.2f;
    int prepare_count = 0;
    std::vector<fake_draw> draws;
    std::vector<fake_icon_draw> icons;
    // If this is set, segments are drawn as text runs (as an engine serving a
    // renderer with its own text rendering would). `typeface` is the
    // typeface that the runs are attributed to.
    bool emit_runs = false;
    alia_typeface_id typeface = ALIA_TYPEFACE_ID_INVALID;
};

struct fake_text_block
{
    std::string text;
    float font_size;
    float advance;
    std::vector<alia_text_segment> segments;
};

fake_text_engine&
fake_engine_from(alia_text_engine* engine)
{
    return *reinterpret_cast<fake_text_engine*>(engine);
}

fake_text_block&
fake_block_from(alia_text_block* block)
{
    return *reinterpret_cast<fake_text_block*>(block);
}

void
fake_get_font_metrics(
    alia_text_engine* engine, void*, float size, alia_font_metrics* out)
{
    fake_text_engine const& e = fake_engine_from(engine);
    *out = alia_font_metrics{
        .em_size = size,
        .line_height = size * e.line_height,
        .ascender = size * 0.8f,
        .descender = size * 0.2f,
        .underline_y = 0.f,
        .underline_thickness = 1.f,
        .cap_height = size * 0.7f};
}

alia_text_block*
fake_prepare_block(
    alia_text_engine* engine,
    void*,
    float font_size,
    alia_text_direction,
    char const* utf8,
    size_t length)
{
    fake_text_engine& e = fake_engine_from(engine);
    ++e.prepare_count;
    auto* block = new fake_text_block{
        std::string(utf8, length), font_size, e.advance, {}};
    size_t start = 0;
    for (size_t i = 0; i <= length; ++i)
    {
        if (i != length && utf8[i] != '\n')
            continue;
        if (i != start)
        {
            block->segments.push_back(
                alia_text_segment{
                    .byte_start = start,
                    .byte_end = i,
                    .advance_width = e.advance * float(i - start),
                    .kind = ALIA_TEXT_SEGMENT_CONTENT,
                    .direction = ALIA_TEXT_DIRECTION_LTR});
        }
        if (i != length)
        {
            block->segments.push_back(
                alia_text_segment{
                    .byte_start = i,
                    .byte_end = i + 1,
                    .advance_width = 0.f,
                    .kind = ALIA_TEXT_SEGMENT_HARD_BREAK,
                    .direction = ALIA_TEXT_DIRECTION_LTR});
        }
        start = i + 1;
    }
    return reinterpret_cast<alia_text_block*>(block);
}

void
fake_release_block(alia_text_engine*, alia_text_block* block)
{
    delete &fake_block_from(block);
}

int
fake_segment_count(alia_text_engine*, alia_text_block* block)
{
    return int(fake_block_from(block).segments.size());
}

void
fake_segment_info(
    alia_text_engine*,
    alia_text_block* block,
    int index,
    alia_text_segment* out)
{
    *out = fake_block_from(block).segments[size_t(index)];
}

alia_draw_id
fake_draw_segments(
    alia_text_engine* engine,
    alia_ui_context* ctx,
    alia_draw_id first_id,
    alia_z_index z_index,
    alia_text_block* block,
    int first_segment,
    int segment_count,
    alia_vec2f baseline_origin,
    alia_srgba8 color,
    bool selectable,
    alia_text_direction direction)
{
    fake_text_engine& e = fake_engine_from(engine);
    e.draws.push_back(fake_draw{first_id, first_segment, segment_count});
    if (!e.emit_runs)
        return alia_draw_id_make(first_id.instance, first_id.part + 1);

    fake_text_block const& b = fake_block_from(block);
    size_t byte_start = 0;
    size_t byte_end = 0;
    if (segment_count != 0)
    {
        byte_start = b.segments[size_t(first_segment)].byte_start;
        byte_end
            = b.segments[size_t(first_segment + segment_count - 1)].byte_end;
    }
    alia_text_run_desc const run = {
        .text = b.text.data() + byte_start,
        .length = byte_end - byte_start,
        .typeface = e.typeface,
        .font_size = b.font_size,
        .color = color,
        .direction = direction,
        .selectable = selectable,
        .baseline_origin = baseline_origin,
        .advance_width = b.advance * float(byte_end - byte_start),
        .ascender = b.font_size * 0.8f,
        .descender = b.font_size * 0.2f,
    };
    alia_draw_text_run(ctx, first_id, z_index, &run);
    return alia_draw_id_make(first_id.instance, first_id.part + 1);
}

void
fake_draw_icon(
    alia_text_engine* engine,
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    void*,
    uint32_t codepoint,
    alia_box box,
    alia_srgba8 color)
{
    fake_text_engine& e = fake_engine_from(engine);
    e.icons.push_back(fake_icon_draw{id, codepoint, box});
    (void) ctx;
    (void) z_index;
    (void) color;
}

// Report the font size that `block` was prepared at.
void
fake_describe_block(
    alia_text_engine const*,
    alia_text_block const* block,
    alia_value_sink const* sink)
{
    alia_report_float(
        sink,
        "fake_size",
        reinterpret_cast<fake_text_block const*>(block)->font_size);
}

alia_text_engine_vtable const fake_text_engine_vtable = {
    .name = "fake",
    .describe_block = fake_describe_block,
    .get_font_metrics = fake_get_font_metrics,
    .prepare_block = fake_prepare_block,
    .release_block = fake_release_block,
    .segment_count = fake_segment_count,
    .segment_info = fake_segment_info,
    .draw_segments = fake_draw_segments,
    .draw_icon = fake_draw_icon,
};

// a 400x300 UI system with nothing else
struct text_test_rig : alia::test::ui_system_rig
{
    text_test_rig(std::function<void(alia_ui_context*)> controller_fn)
        : ui_system_rig({400, 300}, std::move(controller_fn))
    {
    }
};

alia_typeface_id
active_typeface(alia_ui_context* ctx)
{
    alia_resolved_font const* font = alia_ctx_style(ctx)->text.font;
    return font ? font->typeface.id : ALIA_TYPEFACE_ID_INVALID;
}

// Find the first field in `block` or its descendants whose type is named
// `name`, and store its information in `out`. Return whether one was found.
bool
find_field(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    char const* name,
    alia_substrate_field_info* out)
{
    alia_substrate_block_info block_info;
    alia_substrate_get_block_info(system, block, &block_info);
    for (uint32_t i = 0; i != block_info.field_count; ++i)
    {
        alia_substrate_field_info field;
        alia_substrate_get_field_info(system, block, i, &field);
        if (field.type && field.type->name
            && std::strcmp(field.type->name, name) == 0)
        {
            *out = field;
            return true;
        }
        std::vector<alia_substrate_child_info> children(field.child_count);
        uint32_t const count = alia_substrate_list_children(
            system, block, i, 0, children.data(), field.child_count);
        for (uint32_t j = 0; j != count; ++j)
        {
            if (children[j].block
                && find_field(system, children[j].block, name, out))
            {
                return true;
            }
        }
    }
    return false;
}

// value that a describe function reported, with its name ("" for the
// field's own value)
struct reported_value
{
    std::string name;
    alia_value value;
    // the value's text, if it has any, or its ID, formatted (since the ID's
    // data is only valid during the report)
    std::string text;
};

// Collect what `field`'s describe function reports.
std::vector<reported_value>
describe(alia_substrate_field_info const& field)
{
    std::vector<reported_value> values;
    alia_value_sink const sink{
        .report =
            [](void* user_data, char const* name, alia_value const* value) {
                reported_value r{name ? name : "", *value, ""};
                if (value->kind == ALIA_VALUE_STRING
                    || value->kind == ALIA_VALUE_SYMBOL)
                {
                    r.text.assign(
                        value->data.text.chars, value->data.text.length);
                }
                else if (value->kind == ALIA_VALUE_ID)
                {
                    char text[64];
                    alia_value_format(value, 0, text, sizeof(text));
                    r.text = text;
                }
                static_cast<std::vector<reported_value>*>(user_data)
                    ->push_back(r);
            },
        .user_data = &values};
    field.type->describe(field.value, &sink);
    return values;
}

} // namespace

TEST_CASE("text: a text's block handle describes its engine and block")
{
    fake_text_engine engine;
    engine.base.vtable = &fake_text_engine_vtable;
    engine.base.surface_kinds = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU);

    text_test_rig rig([&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        alia_text(
            ctx,
            0,
            alia_text_input_signal_make(
                "hello", ALIA_TEXT_LENGTH_NULL_TERMINATED, alia_id_view{}),
            nullptr);
        alia_layout_column_end(ctx);
    });
    alia_typeface_id const typeface
        = alia_register_typeface(rig.ui, &engine.base, nullptr);
    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_GPU, alia_font{typeface, 12.f});
    alia_ui_system_update(rig.ui);

    alia_substrate_system const* system
        = alia_kernel_substrate(alia_ui_kernel(rig.ui));
    alia_substrate_block const* root = alia_substrate_root_block(system);
    REQUIRE(root);
    alia_substrate_field_info field;
    REQUIRE(find_field(system, root, "text_block_handle", &field));
    REQUIRE(field.type->describe);

    std::vector<reported_value> const values = describe(field);
    REQUIRE(values.size() == 6u);
    CHECK(values[0].name == "");
    CHECK(values[0].value.kind == ALIA_VALUE_SYMBOL);
    CHECK(values[0].text == "fake");
    CHECK(values[1].name == "font_size");
    CHECK(values[1].value.data.f > 0.0);
    CHECK(values[2].name == "length");
    CHECK(values[2].value.data.u == 5u);
    CHECK(values[3].name == "segments");
    CHECK(values[3].value.data.i == 1);
    CHECK(values[4].name == "value_id");
    CHECK(values[4].value.kind == ALIA_VALUE_ID);
    CHECK(values[4].text == "none");
    // The engine's details follow the core's.
    CHECK(values[5].name == "fake_size");
    CHECK(values[5].value.data.f == values[1].value.data.f);
}

TEST_CASE("text: changing a typeface invalidates fonts and prepared text")
{
    fake_text_engine engine;
    engine.base.vtable = &fake_text_engine_vtable;
    engine.base.surface_kinds = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU);

    alia_typeface_id typeface = ALIA_TYPEFACE_ID_INVALID;
    alia_font_metrics resolved_metrics = {};
    text_test_rig rig([&](alia_ui_context* ctx) {
        resolved_metrics
            = alia_resolve_font(ctx, alia_font{typeface, 10.f})->metrics;
        alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        alia_text(
            ctx,
            0,
            alia_text_input_signal_make(
                "hello", ALIA_TEXT_LENGTH_NULL_TERMINATED, alia_id_view{}),
            nullptr);
        alia_layout_column_end(ctx);
    });

    typeface = alia_register_typeface(rig.ui, &engine.base, nullptr);
    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_GPU, alia_font{typeface, 12.f});
    alia_resolved_font app_font = {};
    app_font.typeface = alia_typeface_resolve(rig.ui, typeface);
    app_font.size = 10.f;
    CHECK(alia_font_refresh(rig.ui, &app_font) == false);

    alia_ui_system_update(rig.ui);
    int const prepares = engine.prepare_count;
    CHECK(prepares > 0);
    CHECK(resolved_metrics.line_height == doctest::Approx(12.f));

    // Nothing changes when the UI is refreshed again.
    alia_ui_mark_dirty(rig.ui);
    alia_ui_system_update(rig.ui);
    CHECK(engine.prepare_count == prepares);

    // The engine's measurements change (as if a web font had loaded).
    engine.advance = 7.f;
    engine.line_height = 1.5f;
    alia_typeface_changed(rig.ui, typeface);
    alia_ui_system_update(rig.ui);
    CHECK(engine.prepare_count > prepares);
    CHECK(resolved_metrics.line_height == doctest::Approx(15.f));
    CHECK(
        alia_ui_default_font(rig.ui, ALIA_SURFACE_KIND_GPU)
            ->metrics.line_height
        == doctest::Approx(18.f));

    // Records that the app holds itself are brought up to date on request.
    CHECK(alia_font_refresh(rig.ui, &app_font) == true);
    CHECK(app_font.metrics.line_height == doctest::Approx(15.f));
    CHECK(alia_font_refresh(rig.ui, &app_font) == false);
}

TEST_CASE("text: each range of text is drawn with its own part")
{
    fake_text_engine engine;
    engine.base.vtable = &fake_text_engine_vtable;
    engine.base.surface_kinds = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU);

    text_test_rig rig([&](alia_ui_context* ctx) {
        // Text is only split into fragments within a flow.
        alia_layout_flow_begin(
            ctx, ALIA_FILL_X, alia_edge_offsets{}, 0.f, 0.f, 0.f);
        alia_text(
            ctx,
            0,
            alia_text_input_signal_make(
                "one\ntwo\nthree",
                ALIA_TEXT_LENGTH_NULL_TERMINATED,
                alia_id_view{}),
            nullptr);
        alia_layout_flow_end(ctx);
    });

    alia_typeface_id const typeface
        = alia_register_typeface(rig.ui, &engine.base, nullptr);
    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_GPU, alia_font{typeface, 12.f});

    auto drawn_parts = [&] {
        engine.draws.clear();
        alia_ui_mark_dirty(rig.ui);
        alia_ui_system_update(rig.ui);
        std::vector<fake_draw> draws = engine.draws;
        return draws;
    };

    // Each line is a fragment, and each fragment gets the next part of the
    // text's instance.
    std::vector<fake_draw> const first = drawn_parts();
    REQUIRE(first.size() == 3);
    alia_instance_id const instance = first[0].first_id.instance;
    CHECK(alia_instance_id_is_valid(instance));
    for (uint32_t i = 0; i != 3; ++i)
    {
        CAPTURE(i);
        CHECK(alia_instance_id_equal(first[i].first_id.instance, instance));
        CHECK(first[i].first_id.part == i);
    }
    CHECK(first[1].first_segment == 2);
    CHECK(first[2].first_segment == 4);

    // The draw IDs are stable from one frame to the next.
    std::vector<fake_draw> const second = drawn_parts();
    REQUIRE(second.size() == 3);
    for (uint32_t i = 0; i != 3; ++i)
    {
        CAPTURE(i);
        CHECK(alia_draw_id_equal(second[i].first_id, first[i].first_id));
    }
}

TEST_CASE("text: a margin doesn't keep text in a flow in one piece")
{
    fake_text_engine engine;
    engine.base.vtable = &fake_text_engine_vtable;
    engine.base.surface_kinds = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU);

    enum class wrapper
    {
        margin,
        inset
    };
    auto const draw_count = [&](wrapper around) {
        text_test_rig rig([&](alia_ui_context* ctx) {
            alia_edge_offsets const offsets
                = alia_edge_offsets_make_uniform(4.f);
            alia_layout_flow_begin(
                ctx, ALIA_FILL_X, alia_edge_offsets{}, 0.f, 0.f, 0.f);
            if (around == wrapper::margin)
                alia_layout_margin_begin(ctx, offsets);
            else
                alia_layout_inset_begin(ctx, offsets, 0);
            alia_text(
                ctx,
                0,
                alia_text_input_signal_make(
                    "one\ntwo\nthree",
                    ALIA_TEXT_LENGTH_NULL_TERMINATED,
                    alia_id_view{}),
                nullptr);
            if (around == wrapper::margin)
                alia_layout_margin_end(ctx);
            else
                alia_layout_inset_end(ctx);
            alia_layout_flow_end(ctx);
        });
        alia_typeface_id const typeface
            = alia_register_typeface(rig.ui, &engine.base, nullptr);
        alia_ui_set_default_font(
            rig.ui, ALIA_SURFACE_KIND_GPU, alia_font{typeface, 12.f});
        engine.draws.clear();
        alia_ui_mark_dirty(rig.ui);
        alia_ui_system_update(rig.ui);
        return engine.draws.size();
    };

    CHECK(draw_count(wrapper::margin) == 3);
    // An inset is always one box.
    CHECK(draw_count(wrapper::inset) == 1);
}

TEST_CASE("text: engines can draw ranges as text runs")
{
    fake_text_engine engine;
    engine.base.vtable = &fake_text_engine_vtable;
    engine.base.surface_kinds = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU);
    engine.emit_runs = true;

    text_test_rig rig([&](alia_ui_context* ctx) {
        // Text is only split into fragments within a flow.
        alia_layout_flow_begin(
            ctx, ALIA_FILL_X, alia_edge_offsets{}, 0.f, 0.f, 0.f);
        alia_text(
            ctx,
            0,
            alia_text_input_signal_make(
                "one\ntwo\nthree",
                ALIA_TEXT_LENGTH_NULL_TERMINATED,
                alia_id_view{}),
            nullptr);
        alia_layout_flow_end(ctx);
    });

    engine.typeface = alia_register_typeface(rig.ui, &engine.base, nullptr);
    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_GPU, alia_font{engine.typeface, 10.f});
    alia_ui_system_update(rig.ui);

    alia_display_list const* list
        = alia_ui_latest_display_list(rig.ui, ALIA_OUTPUT_DRAW);
    REQUIRE(list != nullptr);
    std::vector<alia_draw_command_header const*> runs;
    for (alia_command_index i = 0; i != list->header_count; ++i)
    {
        if (list->headers[i].material == ALIA_TEXT_RUN_MATERIAL_ID)
            runs.push_back(&list->headers[i]);
    }
    REQUIRE(runs.size() == 3);

    char const* const expected[] = {"one", "two", "three"};
    for (uint32_t i = 0; i != 3; ++i)
    {
        CAPTURE(i);
        alia_draw_command_header const& header = *runs[i];
        CHECK(header.draw_id.part == i);
        auto const* run = reinterpret_cast<alia_draw_text_run_command const*>(
            list->payloads + header.payload_offset);
        CHECK(
            std::string(alia_text_run_bytes(run), run->length) == expected[i]);
        CHECK(run->typeface == engine.typeface);
        CHECK(run->font_size == doctest::Approx(10.f));
        CHECK(run->direction == ALIA_TEXT_DIRECTION_LTR);
        CHECK(run->box.size.x == doctest::Approx(10.f * float(run->length)));
        CHECK(run->box.size.y == doctest::Approx(10.f));
        CHECK(run->box.min.y == doctest::Approx(run->baseline_origin.y - 8.f));
    }
    // The lines are stacked.
    auto const* first = reinterpret_cast<alia_draw_text_run_command const*>(
        list->payloads + runs[0]->payload_offset);
    auto const* second = reinterpret_cast<alia_draw_text_run_command const*>(
        list->payloads + runs[1]->payload_offset);
    CHECK(second->baseline_origin.y > first->baseline_origin.y);
}

TEST_CASE("text: each kind of surface has its own default font")
{
    fake_text_engine dom_engine;
    dom_engine.base.vtable = &fake_text_engine_vtable;
    dom_engine.base.surface_kinds
        = alia_surface_kind_bit(ALIA_SURFACE_KIND_NATIVE);
    fake_text_engine gpu_engine;
    gpu_engine.base.vtable = &fake_text_engine_vtable;
    gpu_engine.base.surface_kinds
        = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU);

    alia_typeface_id root_font = ALIA_TYPEFACE_ID_INVALID;
    alia_typeface_id gpu_font = ALIA_TYPEFACE_ID_INVALID;
    alia_typeface_id after_font = ALIA_TYPEFACE_ID_INVALID;
    text_test_rig rig([&](alia_ui_context* ctx) {
        alia_instance_id const id
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        root_font = active_typeface(ctx);
        alia_geometry_push_surface(
            ctx, id, {{0.f, 0.f}, {100.f, 100.f}}, ALIA_SURFACE_KIND_GPU);
        gpu_font = active_typeface(ctx);
        alia_geometry_pop_surface(ctx);
        after_font = active_typeface(ctx);
    });

    alia_native_ops ops = alia_native_ops_default();
    ops.root_surface_kind = ALIA_SURFACE_KIND_NATIVE;
    alia_ui_system_set_native_ops(rig.ui, &ops);

    alia_typeface_id const dom_typeface
        = alia_register_typeface(rig.ui, &dom_engine.base, nullptr);
    alia_typeface_id const gpu_typeface
        = alia_register_typeface(rig.ui, &gpu_engine.base, nullptr);
    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_NATIVE, alia_font{dom_typeface, 14.f});

    // Without a default for GPU surfaces, there's no active font on them.
    alia_ui_system_update(rig.ui);
    CHECK(root_font == dom_typeface);
    CHECK(gpu_font == ALIA_TYPEFACE_ID_INVALID);
    CHECK(after_font == dom_typeface);

    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_GPU, alia_font{gpu_typeface, 14.f});
    alia_ui_system_update(rig.ui);
    CHECK(root_font == dom_typeface);
    CHECK(gpu_font == gpu_typeface);
    CHECK(after_font == dom_typeface);

    // Clearing a default leaves no active font on that kind of surface.
    alia_ui_set_default_font(
        rig.ui,
        ALIA_SURFACE_KIND_NATIVE,
        alia_font{ALIA_TYPEFACE_ID_INVALID, 0.f});
    CHECK(alia_ui_default_font(rig.ui, ALIA_SURFACE_KIND_NATIVE) == nullptr);
    alia_ui_system_update(rig.ui);
    CHECK(root_font == ALIA_TYPEFACE_ID_INVALID);
    CHECK(gpu_font == gpu_typeface);
}

TEST_CASE("text: only surfaces of a different kind reset the active font")
{
    fake_text_engine dom_engine;
    dom_engine.base.vtable = &fake_text_engine_vtable;
    dom_engine.base.surface_kinds
        = alia_surface_kind_bit(ALIA_SURFACE_KIND_NATIVE);
    fake_text_engine gpu_engine;
    gpu_engine.base.vtable = &fake_text_engine_vtable;
    gpu_engine.base.surface_kinds
        = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU);

    alia_typeface_id dom_a = ALIA_TYPEFACE_ID_INVALID;
    alia_typeface_id dom_b = ALIA_TYPEFACE_ID_INVALID;
    alia_typeface_id gpu_a = ALIA_TYPEFACE_ID_INVALID;
    alia_typeface_id gpu_b = ALIA_TYPEFACE_ID_INVALID;

    alia_typeface_id overlay_font = ALIA_TYPEFACE_ID_INVALID;
    alia_typeface_id gpu_font = ALIA_TYPEFACE_ID_INVALID;
    alia_typeface_id nested_gpu_font = ALIA_TYPEFACE_ID_INVALID;
    alia_typeface_id after_font = ALIA_TYPEFACE_ID_INVALID;

    text_test_rig rig([&](alia_ui_context* ctx) {
        alia_resolved_font const* const fb
            = alia_resolve_font(ctx, alia_font{dom_b, 14.f});
        alia_resolved_font const* const gb
            = alia_resolve_font(ctx, alia_font{gpu_b, 14.f});
        alia_instance_id const outer_id
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        alia_instance_id const inner_id
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));

        alia_font_push(ctx, fb);

        // An overlay is on the same kind of surface, so it keeps the font.
        alia_geometry_push_overlay(ctx);
        overlay_font = active_typeface(ctx);
        alia_geometry_pop_overlay(ctx);

        // A GPU surface within native content starts with the GPU default.
        alia_geometry_push_surface(
            ctx,
            outer_id,
            {{0.f, 0.f}, {100.f, 100.f}},
            ALIA_SURFACE_KIND_GPU);
        gpu_font = active_typeface(ctx);
        alia_font_push(ctx, gb);
        // A GPU surface within GPU content keeps the font.
        alia_geometry_push_surface(
            ctx, inner_id, {{0.f, 0.f}, {50.f, 50.f}}, ALIA_SURFACE_KIND_GPU);
        nested_gpu_font = active_typeface(ctx);
        alia_geometry_pop_surface(ctx);
        alia_font_pop(ctx);
        alia_geometry_pop_surface(ctx);

        // The font is restored after the surface of the other kind.
        after_font = active_typeface(ctx);

        alia_font_pop(ctx);
    });

    alia_native_ops ops = alia_native_ops_default();
    ops.root_surface_kind = ALIA_SURFACE_KIND_NATIVE;
    alia_ui_system_set_native_ops(rig.ui, &ops);

    dom_a = alia_register_typeface(rig.ui, &dom_engine.base, nullptr);
    dom_b = alia_register_typeface(rig.ui, &dom_engine.base, nullptr);
    gpu_a = alia_register_typeface(rig.ui, &gpu_engine.base, nullptr);
    gpu_b = alia_register_typeface(rig.ui, &gpu_engine.base, nullptr);
    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_NATIVE, alia_font{dom_a, 14.f});
    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_GPU, alia_font{gpu_a, 14.f});

    alia_ui_system_update(rig.ui);
    CHECK(overlay_font == dom_b);
    CHECK(gpu_font == gpu_a);
    CHECK(nested_gpu_font == gpu_b);
    CHECK(after_font == dom_b);
}

TEST_CASE("text: standard icons use the glyph for each kind of surface")
{
    fake_text_engine dom_engine;
    dom_engine.base.vtable = &fake_text_engine_vtable;
    dom_engine.base.surface_kinds
        = alia_surface_kind_bit(ALIA_SURFACE_KIND_NATIVE);
    fake_text_engine gpu_engine;
    gpu_engine.base.vtable = &fake_text_engine_vtable;
    gpu_engine.base.surface_kinds
        = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU);

    alia_box const root_box = {{0.f, 0.f}, {16.f, 16.f}};
    alia_box const gpu_box = {{20.f, 0.f}, {24.f, 24.f}};

    text_test_rig rig([&](alia_ui_context* ctx) {
        alia_instance_id const surface_id
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        alia_instance_id const icon_id
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        if (!alia_is_draw_pass(ctx))
            return;

        alia_draw_standard_icon(
            ctx,
            alia_draw_id_make(icon_id, 0),
            0,
            ALIA_STANDARD_ICON_CHECK,
            root_box,
            {0, 0, 0, 255});

        alia_geometry_push_surface(
            ctx,
            surface_id,
            {{0.f, 0.f}, {100.f, 100.f}},
            ALIA_SURFACE_KIND_GPU);
        alia_draw_standard_icon(
            ctx,
            alia_draw_id_make(icon_id, 1),
            0,
            ALIA_STANDARD_ICON_CHECK,
            gpu_box,
            {0, 0, 0, 255});
        alia_geometry_pop_surface(ctx);
    });

    alia_native_ops ops = alia_native_ops_default();
    ops.root_surface_kind = ALIA_SURFACE_KIND_NATIVE;
    alia_ui_system_set_native_ops(rig.ui, &ops);

    alia_typeface_id const dom_typeface
        = alia_register_typeface(rig.ui, &dom_engine.base, nullptr);
    alia_typeface_id const gpu_typeface
        = alia_register_typeface(rig.ui, &gpu_engine.base, nullptr);

    auto run = [&] {
        dom_engine.icons.clear();
        gpu_engine.icons.clear();
        alia_ui_mark_dirty(rig.ui);
        alia_ui_system_update(rig.ui);
    };

    // Without any glyphs registered, nothing is drawn.
    run();
    CHECK(dom_engine.icons.empty());
    CHECK(gpu_engine.icons.empty());

    alia_standard_icon_set(
        rig.ui,
        ALIA_SURFACE_KIND_NATIVE,
        ALIA_STANDARD_ICON_CHECK,
        alia_icon{.typeface = dom_typeface, .codepoint = 0xe5ca});
    alia_standard_icon_set(
        rig.ui,
        ALIA_SURFACE_KIND_GPU,
        ALIA_STANDARD_ICON_CHECK,
        alia_icon{.typeface = gpu_typeface, .codepoint = 0xe876});

    // Each icon is drawn by the engine for its kind of surface, with that
    // kind's glyph, in the given box and part.
    run();
    REQUIRE(dom_engine.icons.size() == 1);
    CHECK(dom_engine.icons[0].codepoint == 0xe5ca);
    CHECK(dom_engine.icons[0].id.part == 0);
    CHECK(dom_engine.icons[0].box.size.x == doctest::Approx(16.f));
    REQUIRE(gpu_engine.icons.size() == 1);
    CHECK(gpu_engine.icons[0].codepoint == 0xe876);
    CHECK(gpu_engine.icons[0].id.part == 1);
    CHECK(gpu_engine.icons[0].box.min.x == doctest::Approx(20.f));
    CHECK(gpu_engine.icons[0].box.size.x == doctest::Approx(24.f));

    // Clearing a glyph only affects its own kind of surface.
    alia_standard_icon_clear(
        rig.ui, ALIA_SURFACE_KIND_NATIVE, ALIA_STANDARD_ICON_CHECK);
    run();
    CHECK(dom_engine.icons.empty());
    CHECK(gpu_engine.icons.size() == 1);
}
