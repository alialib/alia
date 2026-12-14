#include <alia/abi/ui/msdf.h>

#include <alia/abi/base/geometry/vec2.h>
#include <alia/abi/base/utf8.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/text.h>
#include <alia/ui/system/object.h>

#include <cassert>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace {

struct kerning_pair_index
{
    uint32_t left;
    uint32_t right;

    bool
    operator==(kerning_pair_index const& other) const
    {
        return left == other.left && right == other.right;
    }
};

struct kerning_pair_index_hash
{
    std::size_t
    operator()(kerning_pair_index const& pair) const
    {
        return (pair.left << 4) ^ pair.right;
    }
};

using kerning_lookup
    = std::unordered_map<kerning_pair_index, float, kerning_pair_index_hash>;

using glyph_lookup = std::unordered_map<int, alia_msdf_glyph>;

struct cached_glyph_data
{
    float uv_rect[4];
};

struct msdf_font_data
{
    alia_msdf_font_metrics metrics;
    glyph_lookup glyphs;
    std::unordered_map<int, cached_glyph_data> glyph_cache;
    kerning_lookup kerning;
};

// Get the glyph for `unicode`, or NULL if the font doesn't have one.
static inline alia_msdf_glyph const*
find_glyph(msdf_font_data const& font, uint32_t unicode)
{
    auto it = font.glyphs.find(static_cast<int>(unicode));
    return it != font.glyphs.end() ? &it->second : nullptr;
}

// Compute the quad for `glyph` with the pen at `cursor`.
static inline alia_msdf_glyph_quad
make_glyph_quad(
    alia_msdf_glyph const& glyph,
    cached_glyph_data const& cached_glyph,
    alia_vec2f cursor,
    float scale)
{
    alia_msdf_glyph_quad quad;
    quad.box.min.x = cursor.x + glyph.plane_left * scale;
    quad.box.min.y = cursor.y - glyph.plane_top * scale;
    quad.box.size.x = (glyph.plane_right - glyph.plane_left) * scale;
    quad.box.size.y = (glyph.plane_top - glyph.plane_bottom) * scale;
    std::memcpy(quad.uv_rect, cached_glyph.uv_rect, sizeof(quad.uv_rect));
    return quad;
}

float
get_kerning(msdf_font_data const& font, uint32_t left, uint32_t right)
{
    auto it = font.kerning.find(kerning_pair_index{left, right});
    if (it != font.kerning.end())
        return it->second;
    return 0.0f;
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
        if (unicode >= 32 && find_glyph(font, unicode))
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
    // the previous glyph's codepoint (for kerning), or 0 at the start
    uint32_t previous = 0;
    for (size_t i = 0; i != length;)
    {
        uint32_t const unicode = alia_utf8_decode(text, length, &i);
        alia_msdf_glyph const* glyph
            = unicode >= 32 ? find_glyph(font, unicode) : nullptr;
        if (!glyph)
        {
            previous = 0;
            continue;
        }
        if (previous != 0)
            cursor.x += get_kerning(font, previous, unicode) * scale;
        auto const& cached_glyph
            = font.glyph_cache.at(static_cast<int>(unicode));
        *quads++ = make_glyph_quad(*glyph, cached_glyph, cursor, scale);
        cursor.x += glyph->advance * scale;
        previous = unicode;
    }
}

} // namespace

struct alia_msdf_text_engine
{
    // abstract text-engine base - Must be first so an `alia_text_engine*`
    // dispatched by the core can be cast back to `alia_msdf_text_engine*`.
    alia_text_engine base;
    alia_msdf_atlas_description atlas;
    std::vector<msdf_font_data> fonts;
};

namespace {

// a prepared text block for the MSDF engine - It holds a private copy of the
// source bytes plus the segmentation/measurement produced by `prepare_block`.
// This is what an opaque `alia_text_block*` points at for this engine.
struct msdf_text_block
{
    msdf_font_data const* font;
    float font_size;
    std::vector<char> text;
    std::vector<alia_text_segment> segments;
};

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
    (void) engine;
    // MSDF is LTR-only; base direction is ignored.
    (void) base_direction;
    auto const* font = reinterpret_cast<msdf_font_data const*>(engine_handle);

    auto* block = new msdf_text_block{};
    block->font = font;
    block->font_size = font_size;
    block->text.assign(utf8, utf8 + length);

    // Break the text into content/space/hard-break segments and measure each
    // one's advance (in logical pixels at `font_size`). Kerning is accumulated
    // between consecutive characters within a single segment. Characters that
    // the font doesn't have are treated as having no advance (and they're
    // skipped when drawing).
    auto const advance_of = [&](uint32_t unicode) {
        alia_msdf_glyph const* glyph = find_glyph(*font, unicode);
        return glyph ? glyph->advance : 0.f;
    };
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
            block->segments.push_back(seg);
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
        float width = 0.0f;
        // the previous character's codepoint (for kerning), or 0 at the start
        uint32_t previous = 0;
        while (i < length)
        {
            char const d = utf8[i];
            if (d == '\n' || d == '\r' || ((d == ' ') != is_space))
                break;
            uint32_t const unicode = alia_utf8_decode(utf8, length, &i);
            if (previous != 0)
                width += get_kerning(*font, previous, unicode);
            width += advance_of(unicode);
            previous = unicode;
        }

        alia_text_segment seg{};
        seg.byte_start = start;
        seg.byte_end = i;
        seg.advance_width = width * font_size;
        seg.kind = static_cast<alia_text_segment_kind>(
            is_space ? ALIA_TEXT_SEGMENT_SPACE : ALIA_TEXT_SEGMENT_CONTENT);
        seg.direction
            = static_cast<alia_text_direction>(ALIA_TEXT_DIRECTION_LTR);
        block->segments.push_back(seg);
    }

    return reinterpret_cast<alia_text_block*>(block);
}

void
msdf_engine_release_block(alia_text_engine* engine, alia_text_block* block)
{
    (void) engine;
    delete reinterpret_cast<msdf_text_block*>(block);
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
    auto const& b = *reinterpret_cast<msdf_text_block const*>(block);
    uint64_t missing = 0;
    size_t i = 0;
    while (i < b.text.size())
    {
        uint32_t const codepoint
            = alia_utf8_decode(b.text.data(), b.text.size(), &i);
        // Control characters (e.g., line breaks) aren't drawn anyway.
        if (codepoint >= 0x20 && !find_glyph(*b.font, codepoint))
            ++missing;
    }
    alia_report_uint(sink, "missing_glyphs", missing);
}

int
msdf_engine_segment_count(alia_text_engine* engine, alia_text_block* block)
{
    (void) engine;
    return static_cast<int>(
        reinterpret_cast<msdf_text_block*>(block)->segments.size());
}

void
msdf_engine_segment_info(
    alia_text_engine* engine,
    alia_text_block* block,
    int index,
    alia_text_segment* out)
{
    (void) engine;
    *out = reinterpret_cast<msdf_text_block*>(block)->segments[index];
}

alia_draw_id
msdf_engine_draw_block_range(
    alia_text_engine* engine,
    alia_ui_context* ctx,
    alia_draw_id first_id,
    alia_z_index z_index,
    alia_text_block* block_opaque,
    size_t byte_start,
    size_t byte_end,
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

    // Each range is drawn as a single run command with its own part. The part
    // is reserved even if the range has no visible glyphs, so the parts of
    // later ranges don't depend on it.
    size_t const end
        = byte_end < block.text.size() ? byte_end : block.text.size();
    // `baseline_origin` is the pen position on the baseline in the current
    // frame's local space. Glyph planes are measured from the baseline, so no
    // ascender offset is added here.
    emit_text_run(
        ctx,
        first_id,
        z_index,
        font,
        atlas,
        block.text.data() + byte_start,
        end > byte_start ? end - byte_start : 0,
        scale,
        baseline_origin,
        color);
    return alia_draw_id_make(first_id.instance, first_id.part + 1);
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
    alia_msdf_glyph const* glyph = find_glyph(font, codepoint);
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
        = make_glyph_quad(
            *glyph,
            font.glyph_cache.at(static_cast<int>(codepoint)),
            cursor,
            size);
}

alia_text_engine_vtable const msdf_text_engine_vtable = {
    .name = "msdf",
    .describe_block = msdf_engine_describe_block,
    .get_font_metrics = msdf_engine_get_font_metrics,
    .prepare_block = msdf_engine_prepare_block,
    .release_block = msdf_engine_release_block,
    .segment_count = msdf_engine_segment_count,
    .segment_info = msdf_engine_segment_info,
    .draw_block_range = msdf_engine_draw_block_range,
    .draw_icon = msdf_engine_draw_icon,
};

} // namespace

extern "C" void
alia_msdf_atlas_rle_decompress(
    uint8_t const* rle_r,
    size_t rle_r_size,
    uint8_t const* rle_g,
    size_t rle_g_size,
    uint8_t const* rle_b,
    size_t rle_b_size,
    uint8_t* out_rgb,
    size_t out_size)
{
    auto decode_channel
        = [](uint8_t const* rle,
             size_t rle_size,
             uint8_t* out,
             size_t out_count,
             int stride) {
              size_t out_pos = 0;
              size_t i = 0;
              while (i < rle_size && out_pos < out_count)
              {
                  uint8_t v = rle[i++];
                  if (v == 0x00 || v == 0xff)
                  {
                      if (i >= rle_size)
                          break;
                      uint8_t run = rle[i++];
                      for (uint8_t k = 0; k < run && out_pos < out_count;
                           ++k, ++out_pos)
                          out[out_pos * stride] = v;
                  }
                  else
                  {
                      out[out_pos * stride] = v;
                      ++out_pos;
                  }
              }
          };
    size_t plane_size = out_size / 3;
    decode_channel(rle_r, rle_r_size, out_rgb + 0, plane_size, 3);
    decode_channel(rle_g, rle_g_size, out_rgb + 1, plane_size, 3);
    decode_channel(rle_b, rle_b_size, out_rgb + 2, plane_size, 3);
}

extern "C" void
alia_msdf_decompress_atlas_rle(
    alia_msdf_atlas_rle const* atlas_rle, uint8_t* out_rgb, size_t out_size)
{
    ALIA_ASSERT(atlas_rle);
    ALIA_ASSERT(out_rgb);
    alia_msdf_atlas_rle_decompress(
        atlas_rle->rle_r,
        atlas_rle->rle_r_size,
        atlas_rle->rle_g,
        atlas_rle->rle_g_size,
        atlas_rle->rle_b,
        atlas_rle->rle_b_size,
        out_rgb,
        out_size);
}

extern "C" alia_msdf_text_engine*
alia_msdf_create_text_engine(
    alia_msdf_font_description const* font_descriptions, size_t font_count)
{
    auto* ctx = new alia_msdf_text_engine{};
    ctx->base.vtable = &msdf_text_engine_vtable;
    ctx->base.surface_kinds = alia_surface_kind_bit(ALIA_SURFACE_KIND_GPU);
    ctx->atlas = font_count > 0 ? font_descriptions[0].atlas
                                : alia_msdf_atlas_description{};

    ctx->fonts.reserve(font_count);
    for (size_t f = 0; f < font_count; ++f)
    {
        alia_msdf_font_description const& font = font_descriptions[f];
        msdf_font_data fd;
        fd.metrics = font.metrics;
        for (size_t i = 0; i < font.kerning_pair_count; ++i)
        {
            fd.kerning[kerning_pair_index{
                font.kerning_pairs[i].left, font.kerning_pairs[i].right}]
                = font.kerning_pairs[i].adjustment;
        }
        for (size_t i = 0; i < font.glyph_count; ++i)
        {
            fd.glyphs[font.glyphs[i].unicode] = font.glyphs[i];
        }
        for (size_t i = 0; i < font.glyph_count; ++i)
        {
            auto& cached_glyph = fd.glyph_cache[font.glyphs[i].unicode];
            cached_glyph.uv_rect[0]
                = font.glyphs[i].atlas_left / font.atlas.width;
            cached_glyph.uv_rect[1]
                = font.glyphs[i].atlas_bottom / font.atlas.height;
            cached_glyph.uv_rect[2]
                = (font.glyphs[i].atlas_right - font.glyphs[i].atlas_left)
                / font.atlas.width;
            cached_glyph.uv_rect[3]
                = (font.glyphs[i].atlas_top - font.glyphs[i].atlas_bottom)
                / font.atlas.height;
        }
        ctx->fonts.push_back(std::move(fd));
    }
    return ctx;
}

extern "C" void
alia_msdf_destroy_text_engine(alia_msdf_text_engine* ctx)
{
    delete ctx;
}

extern "C" alia_typeface_id
alia_msdf_register_typeface(
    alia_ui_system* ui, alia_msdf_text_engine* engine, size_t font_index)
{
    ALIA_ASSERT(ui && engine);
    ALIA_ASSERT(font_index < engine->fonts.size());
    return alia_register_typeface(
        ui, &engine->base, &engine->fonts[font_index]);
}

extern "C" alia_msdf_font_metrics const*
alia_msdf_get_font_metrics(alia_msdf_text_engine* ctx, size_t font_index)
{
    return &ctx->fonts[font_index].metrics;
}

extern "C" float
alia_msdf_measure_text_width(
    alia_msdf_text_engine* ctx,
    size_t font_index,
    char const* text,
    size_t length,
    float font_size)
{
    auto& glyphs = ctx->fonts[font_index].glyphs;
    float width = 0;
    for (size_t i = 0; i < length; ++i)
    {
        char const c = text[i];

        alia_msdf_glyph const& glyph = glyphs.at(static_cast<int>(c));
        assert(glyph.unicode == static_cast<uint32_t>(c));

        if (i + 1 < length)
        {
            width += (glyph.advance
                      + get_kerning(ctx->fonts[font_index], c, text[i + 1]))
                   * font_size;
        }
        else
        {
            width += glyph.advance * font_size;
        }
    }
    return width;
}

extern "C" alia_msdf_break_result
alia_msdf_break_text(
    alia_msdf_text_engine* ctx,
    size_t font_index,
    char const* text,
    size_t start,
    size_t end,
    size_t buffer_length,
    float scale,
    float width,
    bool force_break)
{
    (void) buffer_length;
    auto& glyphs = ctx->fonts[font_index].glyphs;
    size_t last_space = start;
    float x = 0;
    for (size_t i = start; i < end; ++i)
    {
        char const c = text[i];

        switch (c)
        {
            case '\r':
                continue;
            case '\n':
                return {i + 1, x};
            case ' ':
                last_space = i + 1;
                break;
        }

        alia_msdf_glyph const& glyph = glyphs.at(static_cast<int>(c));
        assert(glyph.unicode == static_cast<uint32_t>(c));

        float kern = 0;
        if (i + 1 < end)
            kern = get_kerning(ctx->fonts[font_index], c, text[i + 1]);

        x += (glyph.advance + kern) * scale;
        if (x > width)
        {
            return {
                last_space == start && force_break ? (i == start ? i + 1 : i)
                                                   : last_space,
                x};
        }
    }
    return {end, x};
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
    msdf_font_data& font = fonts->fonts[font_index];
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
