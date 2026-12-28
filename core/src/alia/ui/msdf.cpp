#include <alia/abi/ui/msdf.h>

#include <alia/abi/base/allocator.h>
#include <alia/abi/base/geometry/vec2.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/base/utf8.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/text.h>
#include <alia/ui/system/object.h>

#include <cstdint>
#include <cstring>
#include <new>

namespace {

// what it takes to lay out and draw a glyph
struct msdf_glyph
{
    // distance to the next glyph's pen position, in ems
    float advance;
    // see `alia_msdf_glyph`
    uint16_t kerning_row;
    uint16_t kerning_column;
    // where the glyph is drawn, relative to its pen position (which is on the
    // baseline), in ems - This has 0 size if there's nothing to draw (e.g.,
    // for a space).
    alia_box box;
    // texture coordinates of the glyph within the atlas
    float uv_rect[4];
};

// Is there anything to draw for `glyph`?
static inline bool
is_visible(msdf_glyph const& glyph)
{
    return glyph.box.size.x != 0.f;
}

// Glyphs are looked up by codepoint in two steps. Codepoints are divided into
// groups of `CODEPOINT_GROUP_SIZE`, and each group that has glyphs gets a page
// with the index of the glyph for each of its codepoints. All other groups
// share page 0, which is empty. So a lookup takes the same time in any font,
// and codepoints without glyphs take up little space.
constexpr uint32_t CODEPOINT_GROUP_BITS = 6;
constexpr uint32_t CODEPOINT_GROUP_SIZE = 1u << CODEPOINT_GROUP_BITS;

// glyph index of a codepoint that the font doesn't have a glyph for
constexpr uint16_t NO_GLYPH = 0xffff;

struct msdf_font_data
{
    alia_msdf_font_metrics metrics;
    // kerning table (see `alia_msdf_font_description`)
    int16_t const* kerning;
    size_t kerning_column_count;
    float kerning_unit;
    // number of codepoint groups, up to the last one that has any glyphs
    uint32_t group_count;
    msdf_glyph* glyphs;
    // page of each codepoint group
    uint16_t* pages;
    // indices in `glyphs`, with `CODEPOINT_GROUP_SIZE` for each page
    uint16_t* page_entries;
    // the allocation that holds all of the arrays above (except for the
    // kerning table), and its size
    void* memory;
    size_t memory_size;
};

// Get the glyph for `unicode`, or NULL if the font doesn't have one.
static inline msdf_glyph const*
find_glyph(msdf_font_data const& font, uint32_t unicode)
{
    uint32_t const group = unicode >> CODEPOINT_GROUP_BITS;
    if (group >= font.group_count)
        return nullptr;
    size_t const page_start
        = size_t(font.pages[group]) << CODEPOINT_GROUP_BITS;
    uint16_t const index
        = font.page_entries
              [page_start + (unicode & (CODEPOINT_GROUP_SIZE - 1))];
    return index != NO_GLYPH ? &font.glyphs[index] : nullptr;
}

// Compute the quad for `glyph` with the pen at `cursor`.
static inline alia_msdf_glyph_quad
make_glyph_quad(msdf_glyph const& glyph, alia_vec2f cursor, float scale)
{
    alia_msdf_glyph_quad quad;
    quad.box.min.x = cursor.x + glyph.box.min.x * scale;
    quad.box.min.y = cursor.y + glyph.box.min.y * scale;
    quad.box.size.x = glyph.box.size.x * scale;
    quad.box.size.y = glyph.box.size.y * scale;
    std::memcpy(quad.uv_rect, glyph.uv_rect, sizeof(quad.uv_rect));
    return quad;
}

// Get the change in the space between `left` and `right`, in ems. Either one
// can be NULL, in which case there's no change.
float
get_kerning(
    msdf_font_data const& font,
    msdf_glyph const* left,
    msdf_glyph const* right)
{
    if (!font.kerning || !left || !right)
        return 0.f;
    return font.kerning
               [left->kerning_row * font.kerning_column_count
                + right->kerning_column]
         * font.kerning_unit;
}

// Allocate a glyph run command (with `glyph_count` quads) and return its
// quads, which the caller must fill in.
alia_msdf_glyph_quad*
alloc_glyph_run(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    uint32_t glyph_count,
    alia_srgba8 color,
    float sdf_scale)
{
    auto* run = reinterpret_cast<alia_draw_msdf_run_command*>(
        alia_draw_command_alloc(
            ctx,
            id,
            z_index,
            ALIA_MSDF_MATERIAL_ID,
            ALIA_MIN_ALIGNED_SIZE(
                sizeof(alia_draw_msdf_run_command)
                + sizeof(alia_msdf_glyph_quad) * glyph_count)));
    run->color = color;
    run->sdf_scale = sdf_scale;
    run->glyph_count = glyph_count;
    run->reserved = 0;
    return reinterpret_cast<alia_msdf_glyph_quad*>(run + 1);
}

// Emit the UTF-8 `text` as a single glyph run with draw ID `id` and the pen
// starting at `cursor` (on the baseline). Control characters and characters
// that the font doesn't have are skipped, and if there are no visible glyphs,
// nothing is emitted.
void
emit_text_run(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    msdf_font_data const& font,
    alia_msdf_atlas_description const& atlas,
    char const* text,
    size_t length,
    float scale,
    alia_vec2f cursor,
    alia_srgba8 color)
{
    uint32_t glyph_count = 0;
    for (size_t i = 0; i != length;)
    {
        uint32_t const unicode = alia_utf8_decode(text, length, &i);
        msdf_glyph const* glyph
            = unicode >= 32 ? find_glyph(font, unicode) : nullptr;
        if (glyph && is_visible(*glyph))
            ++glyph_count;
    }
    if (glyph_count == 0)
        return;

    alia_msdf_glyph_quad* quads = alloc_glyph_run(
        ctx,
        id,
        z_index,
        glyph_count,
        color,
        scale * atlas.distance_range / atlas.font_size);
    // the previous glyph (for kerning), or NULL if there isn't one
    msdf_glyph const* previous = nullptr;
    for (size_t i = 0; i != length;)
    {
        uint32_t const unicode = alia_utf8_decode(text, length, &i);
        msdf_glyph const* glyph
            = unicode >= 32 ? find_glyph(font, unicode) : nullptr;
        if (!glyph)
        {
            previous = nullptr;
            continue;
        }
        cursor.x += get_kerning(font, previous, glyph) * scale;
        if (is_visible(*glyph))
            *quads++ = make_glyph_quad(*glyph, cursor, scale);
        cursor.x += glyph->advance * scale;
        previous = glyph;
    }
}

} // namespace

struct alia_msdf_text_engine
{
    // abstract text-engine base - Must be first so an `alia_text_engine*`
    // dispatched by the core can be cast back to `alia_msdf_text_engine*`.
    alia_text_engine base;
    alia_msdf_atlas_description atlas;
    // pool that holds everything that the engine allocates (including itself)
    alia_memory_system* memory;
    alia_memory_pool_id pool;
    // allocator for `pool`
    alia_general_allocator allocator;
    // These are in the same allocation as the engine.
    msdf_font_data* fonts;
    size_t font_count;
};

namespace {

// alignment of everything that the engine allocates
constexpr size_t MSDF_ALIGNMENT = alignof(void*);

void*
msdf_alloc(alia_general_allocator const& allocator, size_t size)
{
    return allocator.alloc(allocator.user_data, size, MSDF_ALIGNMENT);
}

void
msdf_free(alia_general_allocator const& allocator, void* memory, size_t size)
{
    allocator.free(allocator.user_data, memory, size, MSDF_ALIGNMENT);
}

// a visible glyph in a prepared text block
struct msdf_placed_glyph
{
    // index in the font's glyphs
    uint32_t glyph;
    // pen position, relative to where the block's text starts
    float x;
};

struct msdf_text_segment
{
    alia_text_segment info;
    // index of the segment's first glyph (or the next segment's, if it has
    // none that are visible)
    uint32_t first_glyph;
    // pen position at the start of the segment, relative to where the block's
    // text starts
    float x;
};

// a prepared text block for the MSDF engine - It holds the results of looking
// up, kerning and measuring the text, so drawing doesn't have to repeat any of
// that. The text itself isn't needed after that. This is what an opaque
// `alia_text_block*` points at for this engine.
//
// The segments and glyphs are in the same allocation as the block.
struct msdf_text_block
{
    msdf_font_data const* font;
    float font_size;
    uint32_t segment_count;
    uint32_t glyph_count;
    // number of characters that the font has no glyphs for
    uint32_t missing_glyph_count;
    // size of the whole allocation
    size_t memory_size;
    msdf_text_segment* segments;
    msdf_placed_glyph* glyphs;
};

// Count the segments that `msdf_engine_prepare_block` breaks a text into.
size_t
count_text_segments(char const* utf8, size_t length)
{
    size_t count = 0;
    // the kind of the previous character - Carriage returns separate segments
    // but aren't in any.
    enum
    {
        SEPARATOR,
        HARD_BREAK,
        SPACE,
        CONTENT
    } previous = SEPARATOR;
    for (size_t i = 0; i != length; ++i)
    {
        char const c = utf8[i];
        auto const kind = c == '\n' ? HARD_BREAK
                        : c == '\r' ? SEPARATOR
                        : c == ' '  ? SPACE
                                    : CONTENT;
        if (kind == HARD_BREAK || (kind != SEPARATOR && kind != previous))
            ++count;
        previous = kind;
    }
    return count;
}

void
msdf_engine_get_font_metrics(
    alia_text_engine* engine,
    void* engine_handle,
    float size,
    alia_font_metrics* out)
{
    (void) engine;
    auto const& font = *reinterpret_cast<msdf_font_data const*>(engine_handle);
    alia_msdf_font_metrics const& m = font.metrics;
    // MSDF metrics are em-normalized (em == 1), so scaling by the requested
    // size yields logical pixels. Geometry scale is applied later, at draw
    // time.
    out->em_size = m.em_size * size;
    out->line_height = m.line_height * size;
    out->ascender = m.ascender * size;
    out->descender = m.descender * size;
    out->underline_y = m.underline_y * size;
    out->underline_thickness = m.underline_thickness * size;
    out->cap_height = m.cap_height * size;
}

alia_text_block*
msdf_engine_prepare_block(
    alia_text_engine* engine,
    void* engine_handle,
    float font_size,
    alia_text_direction base_direction,
    char const* utf8,
    size_t length)
{
    auto const& eng = *reinterpret_cast<alia_msdf_text_engine*>(engine);
    // MSDF is LTR-only; base direction is ignored.
    (void) base_direction;
    auto const* font = reinterpret_cast<msdf_font_data const*>(engine_handle);

    // There's at most one glyph for each byte.
    size_t const segment_capacity = count_text_segments(utf8, length);
    size_t const segments_offset = sizeof(msdf_text_block);
    size_t const glyphs_offset
        = segments_offset + segment_capacity * sizeof(msdf_text_segment);
    size_t const memory_size
        = glyphs_offset + length * sizeof(msdf_placed_glyph);
    static_assert(alignof(msdf_text_block) <= MSDF_ALIGNMENT);
    static_assert(alignof(msdf_text_segment) <= alignof(msdf_text_block));
    static_assert(alignof(msdf_placed_glyph) <= alignof(msdf_text_segment));
    auto* const memory
        = static_cast<uint8_t*>(msdf_alloc(eng.allocator, memory_size));
    auto* block = new (memory) msdf_text_block{
        .font = font,
        .font_size = font_size,
        .segment_count = 0,
        .glyph_count = 0,
        .missing_glyph_count = 0,
        .memory_size = memory_size,
        .segments
        = reinterpret_cast<msdf_text_segment*>(memory + segments_offset),
        .glyphs
        = reinterpret_cast<msdf_placed_glyph*>(memory + glyphs_offset)};

    // pen position at the start of the current segment
    float x = 0.0f;
    auto const add_segment
        = [&](alia_text_segment const& info, uint32_t first_glyph) {
              ALIA_ASSERT(block->segment_count < segment_capacity);
              block->segments[block->segment_count++]
                  = {.info = info, .first_glyph = first_glyph, .x = x};
              x += info.advance_width;
          };

    // Break the text into content/space/hard-break segments and measure each
    // one's advance (in logical pixels at `font_size`). Kerning is accumulated
    // between consecutive characters within a single segment. Characters that
    // the font doesn't have are treated as having no advance (and they're
    // skipped when drawing).
    size_t i = 0;
    while (i < length)
    {
        char const c = utf8[i];
        if (c == '\n')
        {
            alia_text_segment seg{};
            seg.byte_start = i;
            seg.byte_end = i + 1;
            seg.advance_width = 0.0f;
            seg.kind = static_cast<alia_text_segment_kind>(
                ALIA_TEXT_SEGMENT_HARD_BREAK);
            seg.direction
                = static_cast<alia_text_direction>(ALIA_TEXT_DIRECTION_LTR);
            add_segment(seg, block->glyph_count);
            ++i;
            continue;
        }
        if (c == '\r')
        {
            ++i;
            continue;
        }

        bool const is_space = (c == ' ');
        size_t const start = i;
        uint32_t const first_glyph = block->glyph_count;
        float width = 0.0f;
        // the previous glyph (for kerning), or NULL if there isn't one
        msdf_glyph const* previous = nullptr;
        while (i < length)
        {
            char const d = utf8[i];
            if (d == '\n' || d == '\r' || ((d == ' ') != is_space))
                break;
            uint32_t const unicode = alia_utf8_decode(utf8, length, &i);
            msdf_glyph const* glyph = find_glyph(*font, unicode);
            width += get_kerning(*font, previous, glyph);
            if (glyph)
            {
                if (is_visible(*glyph))
                {
                    block->glyphs[block->glyph_count++]
                        = {.glyph = uint32_t(glyph - font->glyphs),
                           .x = x + width * font_size};
                }
                width += glyph->advance;
            }
            else if (unicode >= 0x20)
            {
                // (Control characters aren't expected to have glyphs.)
                ++block->missing_glyph_count;
            }
            previous = glyph;
        }

        alia_text_segment seg{};
        seg.byte_start = start;
        seg.byte_end = i;
        seg.advance_width = width * font_size;
        seg.kind = static_cast<alia_text_segment_kind>(
            is_space ? ALIA_TEXT_SEGMENT_SPACE : ALIA_TEXT_SEGMENT_CONTENT);
        seg.direction
            = static_cast<alia_text_direction>(ALIA_TEXT_DIRECTION_LTR);
        add_segment(seg, first_glyph);
    }

    return reinterpret_cast<alia_text_block*>(block);
}

void
msdf_engine_release_block(alia_text_engine* engine, alia_text_block* block)
{
    auto const& eng = *reinterpret_cast<alia_msdf_text_engine*>(engine);
    msdf_free(
        eng.allocator,
        block,
        reinterpret_cast<msdf_text_block*>(block)->memory_size);
}

// Report how many characters of `block`'s text its font has no glyphs for
// (which are left out when it's drawn).
void
msdf_engine_describe_block(
    alia_text_engine const* engine,
    alia_text_block const* block,
    alia_value_sink const* sink)
{
    (void) engine;
    alia_report_uint(
        sink,
        "missing_glyphs",
        reinterpret_cast<msdf_text_block const*>(block)->missing_glyph_count);
}

int
msdf_engine_segment_count(alia_text_engine* engine, alia_text_block* block)
{
    (void) engine;
    return static_cast<int>(
        reinterpret_cast<msdf_text_block*>(block)->segment_count);
}

void
msdf_engine_segment_info(
    alia_text_engine* engine,
    alia_text_block* block,
    int index,
    alia_text_segment* out)
{
    (void) engine;
    *out = reinterpret_cast<msdf_text_block*>(block)->segments[index].info;
}

alia_draw_id
msdf_engine_draw_segments(
    alia_text_engine* engine,
    alia_ui_context* ctx,
    alia_draw_id first_id,
    alia_z_index z_index,
    alia_text_block* block_opaque,
    int first_segment,
    int segment_count,
    alia_vec2f baseline_origin,
    alia_srgba8 color,
    bool selectable,
    alia_text_direction direction)
{
    // MSDF is LTR-only, so direction is ignored. Selection isn't supported on
    // GPU surfaces yet.
    (void) direction;
    (void) selectable;
    auto const& eng = *reinterpret_cast<alia_msdf_text_engine*>(engine);
    auto const& block = *reinterpret_cast<msdf_text_block*>(block_opaque);
    msdf_font_data const& font = *block.font;
    alia_msdf_atlas_description const& atlas = eng.atlas;
    float const scale = block.font_size;

    // Each call draws a single run command with its own part. The part is
    // reserved even if there are no visible glyphs, so the parts of later runs
    // don't depend on it.
    alia_draw_id const next_id
        = alia_draw_id_make(first_id.instance, first_id.part + 1);

    if (segment_count == 0)
        return next_id;

    int const segments_end = first_segment + segment_count;
    ALIA_ASSERT(
        first_segment >= 0 && uint32_t(segments_end) <= block.segment_count);
    msdf_text_segment const& first = block.segments[first_segment];
    uint32_t const glyphs_begin = first.first_glyph;
    uint32_t const glyphs_end
        = uint32_t(segments_end) != block.segment_count
            ? block.segments[segments_end].first_glyph
            : block.glyph_count;
    if (glyphs_begin == glyphs_end)
        return next_id;

    // `baseline_origin` is the pen position on the baseline in the current
    // frame's local space. Glyph planes are measured from the baseline, so no
    // ascender offset is added here.
    alia_msdf_glyph_quad* quads = alloc_glyph_run(
        ctx,
        first_id,
        z_index,
        glyphs_end - glyphs_begin,
        color,
        scale * atlas.distance_range / atlas.font_size);
    float const text_x = baseline_origin.x - first.x;
    for (uint32_t i = glyphs_begin; i != glyphs_end; ++i)
    {
        msdf_placed_glyph const& placed = block.glyphs[i];
        *quads++ = make_glyph_quad(
            font.glyphs[placed.glyph],
            {text_x + placed.x, baseline_origin.y},
            scale);
    }
    return next_id;
}

void
msdf_engine_draw_icon(
    alia_text_engine* engine,
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    void* engine_handle,
    uint32_t codepoint,
    alia_box box,
    alia_srgba8 color)
{
    auto const& eng = *reinterpret_cast<alia_msdf_text_engine*>(engine);
    auto const& font = *reinterpret_cast<msdf_font_data const*>(engine_handle);
    msdf_glyph const* glyph = find_glyph(font, codepoint);
    if (!glyph)
        return;

    // The font size is the side of the box, and the pen starts at its left
    // edge. Vertically, the font's ascender and descender are centered in the
    // box, as CSS would do. (Note that MSDF metrics are em-normalized and the
    // descender is negative.)
    float const size = box.size.y;
    float const ascent = font.metrics.ascender * size;
    float const descent = -font.metrics.descender * size;
    alia_vec2f const cursor{
        box.min.x, box.min.y + (size - (ascent + descent)) * 0.5f + ascent};

    alia_msdf_atlas_description const& atlas = eng.atlas;
    *alloc_glyph_run(
        ctx,
        id,
        z_index,
        1,
        color,
        size * atlas.distance_range / atlas.font_size)
        = make_glyph_quad(*glyph, cursor, size);
}

alia_text_engine_vtable const msdf_text_engine_vtable = {
    .name = "msdf",
    .describe_block = msdf_engine_describe_block,
    .get_font_metrics = msdf_engine_get_font_metrics,
    .prepare_block = msdf_engine_prepare_block,
    .release_block = msdf_engine_release_block,
    .segment_count = msdf_engine_segment_count,
    .segment_info = msdf_engine_segment_info,
    .draw_segments = msdf_engine_draw_segments,
    .draw_icon = msdf_engine_draw_icon,
};

// Copy what the engine needs from `description` to `font`.
void
init_font(
    msdf_font_data& font,
    alia_msdf_font_description const& description,
    alia_general_allocator const& allocator)
{
    size_t const glyph_count = description.glyph_count;
    // (This is the most that a TrueType or OpenType font can have.)
    ALIA_ASSERT(glyph_count <= NO_GLYPH);

    uint32_t group_count = 0;
    for (size_t i = 0; i != glyph_count; ++i)
    {
        uint32_t const group
            = description.glyphs[i].unicode >> CODEPOINT_GROUP_BITS;
        if (group >= group_count)
            group_count = group + 1;
    }

    // Assign a page to each group that has any glyphs. This is done in
    // temporary space, since the number of pages has to be known to allocate
    // the real one.
    size_t const pages_size = group_count * sizeof(uint16_t);
    uint16_t* const assigned_pages
        = group_count != 0
            ? static_cast<uint16_t*>(msdf_alloc(allocator, pages_size))
            : nullptr;
    if (group_count != 0)
        std::memset(assigned_pages, 0, pages_size);
    // Page 0 is the empty one.
    uint16_t page_count = 1;
    for (size_t i = 0; i != glyph_count; ++i)
    {
        uint16_t& page = assigned_pages
            [description.glyphs[i].unicode >> CODEPOINT_GROUP_BITS];
        if (page == 0)
            page = page_count++;
    }

    size_t const entry_count = size_t(page_count) << CODEPOINT_GROUP_BITS;
    size_t const pages_offset = glyph_count * sizeof(msdf_glyph);
    size_t const entries_offset = pages_offset + pages_size;
    size_t const memory_size = entries_offset + entry_count * sizeof(uint16_t);
    static_assert(alignof(msdf_glyph) <= MSDF_ALIGNMENT);
    static_assert(alignof(uint16_t) <= alignof(msdf_glyph));
    auto* const memory
        = static_cast<uint8_t*>(msdf_alloc(allocator, memory_size));

    new (&font) msdf_font_data{
        .metrics = description.metrics,
        .kerning = description.kerning,
        .kerning_column_count = description.kerning_column_count,
        .kerning_unit = description.kerning_unit,
        .group_count = group_count,
        .glyphs = reinterpret_cast<msdf_glyph*>(memory),
        .pages = reinterpret_cast<uint16_t*>(memory + pages_offset),
        .page_entries = reinterpret_cast<uint16_t*>(memory + entries_offset),
        .memory = memory,
        .memory_size = memory_size};

    if (group_count != 0)
    {
        std::memcpy(font.pages, assigned_pages, pages_size);
        msdf_free(allocator, assigned_pages, pages_size);
    }
    for (size_t i = 0; i != entry_count; ++i)
        font.page_entries[i] = NO_GLYPH;

    alia_msdf_atlas_description const& atlas = description.atlas;
    for (size_t i = 0; i != glyph_count; ++i)
    {
        alia_msdf_glyph const& glyph = description.glyphs[i];
        size_t const page = font.pages[glyph.unicode >> CODEPOINT_GROUP_BITS];
        font.page_entries
            [(page << CODEPOINT_GROUP_BITS)
             + (glyph.unicode & (CODEPOINT_GROUP_SIZE - 1))] = uint16_t(i);
        new (&font.glyphs[i]) msdf_glyph{
            .advance = glyph.advance,
            .kerning_row = glyph.kerning_row,
            .kerning_column = glyph.kerning_column,
            .box = glyph.visible
                     ? alia_box{
                           .min = {glyph.plane_left, -glyph.plane_top},
                           .size
                           = {glyph.plane_right - glyph.plane_left,
                              glyph.plane_top - glyph.plane_bottom}}
                     : alia_box{},
            .uv_rect
            = {glyph.atlas_left / atlas.width,
               glyph.atlas_bottom / atlas.height,
               (glyph.atlas_right - glyph.atlas_left) / atlas.width,
               (glyph.atlas_top - glyph.atlas_bottom) / atlas.height}};
    }
}

// Get the size of the allocation that holds an engine and its array of
// `font_count` fonts. (What each font points to is allocated separately.)
size_t
engine_allocation_size(size_t font_count)
{
    static_assert(alignof(alia_msdf_text_engine) <= MSDF_ALIGNMENT);
    static_assert(alignof(msdf_font_data) <= alignof(alia_msdf_text_engine));
    return sizeof(alia_msdf_text_engine) + font_count * sizeof(msdf_font_data);
}

} // namespace

extern "C" alia_msdf_text_engine*
alia_msdf_create_text_engine(
    alia_memory_system* memory,
    alia_msdf_font_description const* font_descriptions,
    size_t font_count)
{
    ALIA_ASSERT(memory);
    alia_memory_pool_id const pool = alia_memory_register_pool(
        memory, "msdf_text", ALIA_MEMORY_POOL_GENERAL, 0);
    alia_general_allocator const allocator
        = alia_memory_bind_general(memory, pool);
    void* const storage
        = msdf_alloc(allocator, engine_allocation_size(font_count));
    auto* const engine = new (storage) alia_msdf_text_engine{
        .base
        = {.vtable = &msdf_text_engine_vtable,
           .surface_kinds = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU)},
        .atlas = font_count > 0 ? font_descriptions[0].atlas
                                : alia_msdf_atlas_description{},
        .memory = memory,
        .pool = pool,
        .allocator = allocator,
        .fonts = reinterpret_cast<msdf_font_data*>(
            static_cast<uint8_t*>(storage) + sizeof(alia_msdf_text_engine)),
        .font_count = font_count};
    for (size_t i = 0; i != font_count; ++i)
        init_font(engine->fonts[i], font_descriptions[i], allocator);
    return engine;
}

extern "C" void
alia_msdf_destroy_text_engine(alia_msdf_text_engine* engine)
{
    if (!engine)
        return;
    // The engine is in memory that it's about to free.
    alia_general_allocator const allocator = engine->allocator;
    alia_memory_system* const memory = engine->memory;
    alia_memory_pool_id const pool = engine->pool;
    for (size_t i = 0; i != engine->font_count; ++i)
    {
        msdf_free(
            allocator, engine->fonts[i].memory, engine->fonts[i].memory_size);
    }
    msdf_free(allocator, engine, engine_allocation_size(engine->font_count));
    // If anything is left, it's text that would refer to the engine when it's
    // released.
    ALIA_ASSERT(alia_memory_pool_query(memory, pool).used == 0);
    alia_memory_unregister_pool(memory, pool);
}

extern "C" alia_typeface_id
alia_msdf_register_typeface(
    alia_ui_system* ui, alia_msdf_text_engine* engine, size_t font_index)
{
    ALIA_ASSERT(ui && engine);
    ALIA_ASSERT(font_index < engine->font_count);
    return alia_register_typeface(
        ui, &engine->base, &engine->fonts[font_index]);
}

extern "C" alia_msdf_font_metrics const*
alia_msdf_get_font_metrics(alia_msdf_text_engine* ctx, size_t font_index)
{
    return &ctx->fonts[font_index].metrics;
}

extern "C" alia_draw_id
alia_msdf_draw_text(
    alia_msdf_text_engine* fonts,
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    char const* text,
    size_t length,
    float scale,
    alia_vec2f position,
    alia_srgba8 color,
    size_t font_index)
{
    msdf_font_data const& font = fonts->fonts[font_index];
    alia_vec2f const cursor = alia_vec2f_add(
        position, alia_vec2f{0, font.metrics.ascender * scale});
    emit_text_run(
        ctx,
        id,
        z_index,
        font,
        fonts->atlas,
        text,
        length,
        scale,
        cursor,
        color);
    return alia_draw_id_make(id.instance, id.part + 1);
}
