#pragma once

// Text engine for tests and benchmarks. Not part of the public alia API.

#include <alia/abi/ui/drawing/ids.h>
#include <alia/abi/ui/text.h>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace alia::test {

// `word_text_engine` is a text engine that doesn't need a font. Every
// character is `character_width` wide, whatever the font size, and lines can
// break at spaces. It doesn't draw anything, but it records where each word
// would be drawn.
//
// The engine has to outlive the systems that use it, since they release their
// text blocks through it.
struct word_text_engine
{
    // This has to be first, since the engine's functions get a pointer to it.
    alia_text_engine base;

    // width of a character, in physical pixels
    float character_width = 10.f;

    struct drawn_word
    {
        std::string text;
        alia_vec2f baseline_origin;
    };
    std::vector<drawn_word> drawn_words;

    word_text_engine();
    word_text_engine(word_text_engine const&) = delete;
    word_text_engine&
    operator=(word_text_engine const&)
        = delete;

    // Get the metrics that the engine reports for a font of `size`.
    static alia_font_metrics
    metrics_for(float size)
    {
        return alia_font_metrics{
            .em_size = size,
            .line_height = size,
            .ascender = size * 0.8f,
            .descender = size * -0.2f,
            .underline_y = 0.f,
            .underline_thickness = 1.f,
            .cap_height = size * 0.7f};
    }
};

namespace detail {

struct word_text_block
{
    std::string text;
    std::vector<alia_text_segment> segments;
};

inline word_text_engine&
word_engine_from(alia_text_engine* engine)
{
    return *reinterpret_cast<word_text_engine*>(engine);
}

inline word_text_block&
word_block_from(alia_text_block* block)
{
    return *reinterpret_cast<word_text_block*>(block);
}

inline void
word_engine_get_font_metrics(
    alia_text_engine*, void*, float size, alia_font_metrics* out)
{
    *out = word_text_engine::metrics_for(size);
}

inline alia_text_block*
word_engine_prepare_block(
    alia_text_engine* engine,
    void*,
    float,
    alia_text_direction,
    char const* utf8,
    size_t length)
{
    float const character_width = word_engine_from(engine).character_width;
    auto* block = new word_text_block{std::string(utf8, length), {}};
    size_t start = 0;
    while (start != length)
    {
        bool const is_space = utf8[start] == ' ';
        size_t end = start;
        while (end != length && (utf8[end] == ' ') == is_space)
            ++end;
        block->segments.push_back(alia_text_segment{
            .byte_start = start,
            .byte_end = end,
            .advance_width = character_width * float(end - start),
            .kind = alia_text_segment_kind(
                is_space ? ALIA_TEXT_SEGMENT_SPACE
                         : ALIA_TEXT_SEGMENT_CONTENT),
            .direction = ALIA_TEXT_DIRECTION_LTR});
        start = end;
    }
    return reinterpret_cast<alia_text_block*>(block);
}

inline void
word_engine_release_block(alia_text_engine*, alia_text_block* block)
{
    delete &word_block_from(block);
}

inline int
word_engine_segment_count(alia_text_engine*, alia_text_block* block)
{
    return int(word_block_from(block).segments.size());
}

inline void
word_engine_segment_info(
    alia_text_engine*,
    alia_text_block* block,
    int index,
    alia_text_segment* out)
{
    *out = word_block_from(block).segments[size_t(index)];
}

inline alia_draw_id
word_engine_draw_segments(
    alia_text_engine* engine,
    alia_ui_context*,
    alia_draw_id first_id,
    alia_z_index,
    alia_text_block* block,
    int first_segment,
    int segment_count,
    alia_vec2f baseline_origin,
    alia_srgba8,
    bool,
    alia_text_direction)
{
    word_text_block const& b = word_block_from(block);
    std::string text;
    for (int i = 0; i != segment_count; ++i)
    {
        alia_text_segment const& segment
            = b.segments[size_t(first_segment + i)];
        text += b.text.substr(
            segment.byte_start, segment.byte_end - segment.byte_start);
    }
    word_engine_from(engine).drawn_words.push_back(
        {std::move(text), baseline_origin});
    return first_id;
}

inline void
word_engine_draw_icon(
    alia_text_engine*,
    alia_ui_context*,
    alia_draw_id,
    alia_z_index,
    void*,
    uint32_t,
    alia_box,
    alia_srgba8)
{
}

inline alia_text_engine_vtable const word_engine_vtable = {
    .name = "word",
    .describe_block = nullptr,
    .get_font_metrics = word_engine_get_font_metrics,
    .prepare_block = word_engine_prepare_block,
    .release_block = word_engine_release_block,
    .segment_count = word_engine_segment_count,
    .segment_info = word_engine_segment_info,
    .draw_segments = word_engine_draw_segments,
    .draw_icon = word_engine_draw_icon,
};

} // namespace detail

inline word_text_engine::word_text_engine()
    : base{
          .vtable = &detail::word_engine_vtable,
          .surface_kinds = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU)}
{
}

} // namespace alia::test
