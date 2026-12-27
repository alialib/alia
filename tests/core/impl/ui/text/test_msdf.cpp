#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/text.h>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

#include <cstring>
#include <iterator>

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

    alia_msdf_text_engine* const engine
        = alia_msdf_create_text_engine(fonts, 2);
    {
        alia::test::ui_system_rig rig({100, 100}, [](alia_ui_context*) {});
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
