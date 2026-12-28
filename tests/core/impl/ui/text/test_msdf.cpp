#include <alia/abi/base/memory.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace {

// Get the width of `text` in font `index` of `engine`, at 100 pixels per em.
// The text must be a single segment.
float
measure(
    alia_ui_system* ui,
    alia_msdf_text_engine* engine,
    size_t index,
    char const* text)
{
    alia_resolved_typeface const typeface = alia_typeface_resolve(
        ui, alia_msdf_register_typeface(ui, engine, index));
    alia_text_engine_vtable const& vtable = *typeface.engine->vtable;
    alia_text_block* const block = vtable.prepare_block(
        typeface.engine,
        typeface.engine_handle,
        100.f,
        ALIA_TEXT_DIRECTION_LTR,
        text,
        std::strlen(text));
    REQUIRE(vtable.segment_count(typeface.engine, block) == 1);
    alia_text_segment segment;
    vtable.segment_info(typeface.engine, block, 0, &segment);
    vtable.release_block(typeface.engine, block);
    return segment.advance_width;
}

} // namespace

TEST_CASE("msdf: kerning")
{
    // "A" and an accented "A" share a row, and "V" and "W" share a column.
    alia_msdf_glyph const glyphs[] = {
        {.unicode = 'A', .advance = 0.5f, .kerning_row = 1},
        {.unicode = 0xc0, .advance = 0.5f, .kerning_row = 1},
        {.unicode = 'V',
         .advance = 0.6f,
         .kerning_row = 2,
         .kerning_column = 1},
        {.unicode = 'W', .advance = 0.8f, .kerning_column = 1},
        {.unicode = 'o', .advance = 0.4f, .kerning_column = 2},
    };
    int16_t const kerning[] = {
        0,
        0,
        0, //
        0,
        -50,
        10, //
        0,
        0,
        -20, //
    };
    alia_msdf_font_description fonts[2] = {};
    fonts[0].glyphs = glyphs;
    fonts[0].glyph_count = std::size(glyphs);
    fonts[0].kerning = kerning;
    fonts[0].kerning_column_count = 3;
    fonts[0].kerning_unit = 1.f / 1000.f;
    // The second font is the same, but it has no kerning.
    fonts[1].glyphs = glyphs;
    fonts[1].glyph_count = std::size(glyphs);

    alia::test::ui_system_rig rig({100, 100}, [](alia_ui_context*) {});
    alia_msdf_text_engine* const engine
        = alia_msdf_create_text_engine(alia_ui_memory(rig.ui), fonts, 2);
    {
        auto width = [&](char const* text) {
            return doctest::Approx(measure(rig.ui, engine, 0, text));
        };
        CHECK(50.f == width("A"));
        CHECK(105.f == width("AV"));
        CHECK(125.f == width("AW"));
        CHECK(105.f == width("\xc3\x80V"));
        CHECK(91.f == width("Ao"));
        CHECK(98.f == width("Vo"));
        // The order matters.
        CHECK(110.f == width("VA"));
        CHECK(143.f == width("AVo"));
        // Characters that the font doesn't have aren't kerned (and they have
        // no width).
        CHECK(110.f == width("A?V"));

        CHECK(doctest::Approx(measure(rig.ui, engine, 1, "AV")) == 110.f);
    }
    alia_msdf_destroy_text_engine(engine);
}

namespace {

// one glyph that was drawn
struct drawn_glyph
{
    // command that it's in, counting from 0
    int run;
    alia_box box;
    float u;
};

// Get all of the glyphs that `ui` drew in its last update.
std::vector<drawn_glyph>
get_drawn_glyphs(alia_ui_system* ui)
{
    std::vector<drawn_glyph> glyphs;
    alia_display_list const& list
        = *alia_ui_latest_display_list(ui, ALIA_OUTPUT_DRAW);
    int run_count = 0;
    for (alia_command_index i = 0; i != list.header_count; ++i)
    {
        alia_draw_command_header const& header = list.headers[i];
        if (header.material != ALIA_MSDF_MATERIAL_ID)
            continue;
        auto const* const run
            = reinterpret_cast<alia_draw_msdf_run_command const*>(
                list.payloads + header.payload_offset);
        // A run without any glyphs shouldn't have been drawn.
        CHECK(run->glyph_count != 0);
        alia_msdf_glyph_quad const* const quads = alia_msdf_run_glyphs(run);
        for (uint32_t j = 0; j != run->glyph_count; ++j)
            glyphs.push_back({run_count, quads[j].box, quads[j].uv_rect[0]});
        ++run_count;
    }
    return glyphs;
}

// Draw `text` at 10 pixels per em, and return the glyphs. If `width` isn't 0,
// the text is in a flow of that width.
std::vector<drawn_glyph>
draw(std::string const& text, float width = 0.f)
{
    // Each glyph's texture coordinate tells it apart.
    alia_msdf_glyph const glyphs[] = {
        {.unicode = ' ', .advance = 0.5f, .visible = false},
        {.unicode = 'A',
         .advance = 1.f,
         .visible = true,
         .plane_left = 0.1f,
         .plane_bottom = -0.2f,
         .plane_right = 0.9f,
         .plane_top = 0.7f,
         .atlas_left = 1.f,
         .kerning_row = 1},
        {.unicode = 'V',
         .advance = 2.f,
         .visible = true,
         .plane_right = 2.f,
         .plane_top = 1.f,
         .atlas_left = 2.f,
         .kerning_column = 1},
    };
    int16_t const kerning[] = {0, 0, 0, -100};
    alia_msdf_font_description font = {};
    font.metrics.line_height = 1.f;
    font.metrics.ascender = 0.8f;
    font.metrics.descender = -0.2f;
    font.atlas = {.font_size = 1.f, .width = 1.f, .height = 1.f};
    font.glyphs = glyphs;
    font.glyph_count = std::size(glyphs);
    font.kerning = kerning;
    font.kerning_column_count = 2;
    font.kerning_unit = 1.f / 1000.f;

    alia::test::ui_system_rig rig({500, 100}, [&](alia_ui_context* ctx) {
        alia_text_input_signal const signal = alia_text_input_signal_make(
            text.data(), text.size(), alia_id_make_u64(1));
        alia_layout_min_size_begin(ctx, {width, 0.f});
        if (width != 0.f)
        {
            alia_layout_flow_begin(
                ctx,
                ALIA_ALIGN_LEFT | ALIA_ALIGN_TOP,
                alia_edge_offsets{},
                0.f,
                0.f,
                0.f);
        }
        alia_text(
            ctx,
            ALIA_ALIGN_LEFT | ALIA_ALIGN_TOP | ALIA_FLUSH,
            signal,
            nullptr);
        if (width != 0.f)
            alia_layout_flow_end(ctx);
        alia_layout_min_size_end(ctx);
    });
    alia_msdf_text_engine* const engine
        = alia_msdf_create_text_engine(alia_ui_memory(rig.ui), &font, 1);
    alia_ui_surface_set_size(rig.ui, {width != 0.f ? int(width) : 500, 100});
    alia_ui_set_default_font(
        rig.ui,
        ALIA_SURFACE_KIND_GPU,
        alia_font{
            .typeface = alia_msdf_register_typeface(rig.ui, engine, 0),
            .size = 10.f});
    alia_ui_system_update(rig.ui);
    std::vector<drawn_glyph> const drawn = get_drawn_glyphs(rig.ui);
    alia_ui_clear_caches(rig.ui);
    alia_msdf_destroy_text_engine(engine);
    return drawn;
}

} // namespace

TEST_CASE("msdf: drawing")
{
    using doctest::Approx;

    // The glyphs are placed on the baseline (at 8), one after another, with
    // kerning.
    auto glyphs = draw("AV");
    REQUIRE(glyphs.size() == 2);
    CHECK(glyphs[0].u == 1.f);
    CHECK(glyphs[0].box.min.x == Approx(1.f));
    CHECK(glyphs[0].box.min.y == Approx(1.f));
    CHECK(glyphs[0].box.size.x == Approx(8.f));
    CHECK(glyphs[0].box.size.y == Approx(9.f));
    CHECK(glyphs[1].u == 2.f);
    CHECK(glyphs[1].box.min.x == Approx(9.f));
    CHECK(glyphs[1].box.min.y == Approx(-2.f));

    // Spaces take up space, but they aren't drawn. Characters that the font
    // doesn't have don't even take up space.
    glyphs = draw(" A  ?V ");
    REQUIRE(glyphs.size() == 2);
    CHECK(glyphs[0].run == 0);
    CHECK(glyphs[0].box.min.x == Approx(6.f));
    CHECK(glyphs[1].run == 0);
    CHECK(glyphs[1].box.min.x == Approx(25.f));

    // If there's nothing to see, nothing is drawn.
    CHECK(draw("").empty());
    CHECK(draw("  ").empty());
    CHECK(draw("?").empty());
}

TEST_CASE("msdf: drawing in a flow")
{
    using doctest::Approx;

    // Each word is a run of its own that starts where the flow put it.
    // (There's only room for one "AV" on each line.)
    auto const glyphs = draw("AV A\r\nV\n\nA AV", 40.f);
    REQUIRE(glyphs.size() == 7);
    struct expected_glyph
    {
        int run;
        float u, x, line;
    };
    expected_glyph const expected[] = {
        {0, 1.f, 1.f, 0.f},
        {0, 2.f, 9.f, 0.f},
        // after "AV" (which is 29 wide) and a space, there isn't room
        {1, 1.f, 1.f, 1.f},
        {2, 2.f, 0.f, 2.f},
        {3, 1.f, 1.f, 4.f},
        {4, 1.f, 1.f, 5.f},
        {4, 2.f, 9.f, 5.f},
    };
    for (size_t i = 0; i != glyphs.size(); ++i)
    {
        CAPTURE(i);
        CHECK(glyphs[i].run == expected[i].run);
        CHECK(glyphs[i].u == expected[i].u);
        CHECK(glyphs[i].box.min.x == Approx(expected[i].x));
        CHECK(
            glyphs[i].box.min.y
            == Approx(
                expected[i].line * 10.f + (glyphs[i].u == 1.f ? 1 : -2)));
    }
}

namespace {

// a heap that checks that everything is freed the way it was allocated
struct checked_heap
{
    struct allocation
    {
        size_t size;
        size_t alignment;
    };
    std::map<void*, allocation> live;

    alia_heap_ops
    get()
    {
        return {
            .user = this,
            .alloc =
                [](void* user, size_t size, size_t alignment) {
                    alia_heap_ops const heap = alia_memory_ops_system().heap;
                    void* const p = heap.alloc(heap.user, size, alignment);
                    static_cast<checked_heap*>(user)->live[p]
                        = {size, alignment};
                    return p;
                },
            .free =
                [](void* user, void* p, size_t size, size_t alignment) {
                    auto& live = static_cast<checked_heap*>(user)->live;
                    auto const i = live.find(p);
                    REQUIRE(i != live.end());
                    CHECK(i->second.size == size);
                    CHECK(i->second.alignment == alignment);
                    live.erase(i);
                    alia_heap_ops const heap = alia_memory_ops_system().heap;
                    heap.free(heap.user, p, size, alignment);
                }};
    }
};

} // namespace

TEST_CASE("msdf: glyph lookup")
{
    // The codepoints are out of order, and some of them are next to each
    // other, at the edges of a group of 64, or far from any others.
    uint32_t const codepoints[]
        = {'b', 0x1f600, 'a', 0x7f, 0x80, 0x20ac, 0x10ffff, ' '};
    std::vector<alia_msdf_glyph> glyphs;
    for (uint32_t c : codepoints)
    {
        glyphs.push_back({.unicode = c, .advance = float(glyphs.size() + 1)});
    }
    alia_msdf_font_description fonts[2] = {};
    fonts[0].glyphs = glyphs.data();
    fonts[0].glyph_count = glyphs.size();
    // The second font doesn't have any glyphs.

    checked_heap heap;
    alia_memory_ops ops = alia_memory_ops_system();
    ops.heap = heap.get();
    alia::test::ui_system_rig rig({100, 100}, [](alia_ui_context*) {}, ops);
    size_t const count_before = heap.live.size();
    alia_msdf_text_engine* const engine
        = alia_msdf_create_text_engine(alia_ui_memory(rig.ui), fonts, 2);
    // the engine and a block for each font (without any temporary space)
    CHECK(heap.live.size() == count_before + 3);

    auto width = [&](size_t font, char const* text) {
        return measure(rig.ui, engine, font, text) / 100.f;
    };
    CHECK(width(0, "b") == 1.f);
    CHECK(width(0, "\xf0\x9f\x98\x80") == 2.f);
    CHECK(width(0, "a") == 3.f);
    CHECK(width(0, "\x7f") == 4.f);
    CHECK(width(0, "\xc2\x80") == 5.f);
    CHECK(width(0, "\xe2\x82\xac") == 6.f);
    CHECK(width(0, "\xf4\x8f\xbf\xbf") == 7.f);
    CHECK(width(0, " ") == 8.f);
    // These aren't in the font, but the first is in the same group as ones
    // that are, and the second is in a group without any.
    CHECK(width(0, "c") == 0.f);
    CHECK(width(0, "\xe4\xb8\x80") == 0.f);
    CHECK(width(1, "a") == 0.f);
    CHECK(width(1, "\xf4\x8f\xbf\xbf") == 0.f);

    // The text blocks were released, and the rest goes with the engine.
    CHECK(heap.live.size() == count_before + 3);
    alia_msdf_destroy_text_engine(engine);
    CHECK(heap.live.size() == count_before);
}
