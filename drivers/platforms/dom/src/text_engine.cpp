#include <alia/platforms/dom/text_engine.h>

#include <alia/abi/base/utf8.h>
#include <alia/abi/ui/drawing/text_runs.h>

#include <memory>
#include <string>
#include <vector>

namespace {

// typeface served by the engine (the engine handle that the core holds)
struct dom_typeface
{
    alia_typeface_id id = ALIA_TYPEFACE_ID_INVALID;
    std::string family;
    // URL of the font file (or empty if there isn't one)
    std::string src;
    int weight = 400;
    bool italic = false;
    alia_dom_font_display display = ALIA_DOM_FONT_DISPLAY_AUTO;
    uint32_t block_ms = 0;

    // ascent and descent of the font per pixel of font size (both positive),
    // and the generation of the typeface that they were measured for - These
    // are used to place icons, which are drawn too often to measure the font
    // each time.
    float ascent_per_px = 0.f;
    float descent_per_px = 0.f;
    uint32_t metrics_generation = 0;
    bool has_metrics = false;

    alia_dom_font
    font() const
    {
        return alia_dom_font{
            .family = family.c_str(),
            .src = src.empty() ? nullptr : src.c_str(),
            .weight = weight,
            .italic = italic,
            .display = display,
            .block_ms = block_ms};
    }
};

// prepared block of text
struct dom_text_block
{
    dom_typeface const* typeface;
    // font size, in physical pixels
    float font_size;
    std::string text;
    std::vector<alia_text_segment> segments;
    // ascender and descender of the font at `font_size` (both positive)
    float ascender;
    float descender;
};

bool
is_control(char c)
{
    return static_cast<unsigned char>(c) < 32;
}

} // namespace

struct alia_dom_text_engine
{
    // This must be first, since the core only knows about `base`.
    alia_text_engine base;
    alia_dom_text_measurer measurer;
    std::vector<std::unique_ptr<dom_typeface>> typefaces;
    // scratch space for measuring segments
    std::vector<uint32_t> starts;
    std::vector<uint32_t> ends;
    std::vector<float> widths;
};

namespace {

alia_dom_text_engine&
engine_from(alia_text_engine* engine)
{
    return *reinterpret_cast<alia_dom_text_engine*>(engine);
}

dom_text_block&
block_from(alia_text_block* block)
{
    return *reinterpret_cast<dom_text_block*>(block);
}

void
dom_get_font_metrics(
    alia_text_engine* engine, void* handle, float size, alia_font_metrics* out)
{
    alia_dom_text_engine& e = engine_from(engine);
    alia_dom_font const font = static_cast<dom_typeface*>(handle)->font();
    e.measurer.font_metrics(e.measurer.user, &font, size, out);
}

// Split `text` into words, runs of spaces and hard breaks. (Widths are filled
// in separately.)
void
segment_text(std::string const& text, std::vector<alia_text_segment>& out)
{
    size_t const n = text.size();
    size_t i = 0;
    while (i != n)
    {
        alia_text_segment seg{};
        seg.byte_start = i;
        seg.direction = ALIA_TEXT_DIRECTION_LTR;
        if (text[i] == '\n')
        {
            seg.kind = ALIA_TEXT_SEGMENT_HARD_BREAK;
            ++i;
        }
        else if (text[i] == ' ')
        {
            seg.kind = ALIA_TEXT_SEGMENT_SPACE;
            while (i != n && text[i] == ' ')
                ++i;
        }
        else
        {
            seg.kind = ALIA_TEXT_SEGMENT_CONTENT;
            while (i != n && text[i] != ' ' && text[i] != '\n')
                ++i;
        }
        seg.byte_end = i;
        out.push_back(seg);
    }
}

alia_text_block*
dom_prepare_block(
    alia_text_engine* engine,
    void* handle,
    float font_size,
    alia_text_direction base_direction,
    char const* utf8,
    size_t length)
{
    // Only left-to-right text is supported so far.
    (void) base_direction;
    alia_dom_text_engine& e = engine_from(engine);
    auto const* typeface = static_cast<dom_typeface const*>(handle);
    alia_dom_font const font = typeface->font();

    auto* block = new dom_text_block{
        .typeface = typeface,
        .font_size = font_size,
        .text = std::string(utf8, length),
        .segments = {},
        .ascender = 0.f,
        .descender = 0.f};
    segment_text(block->text, block->segments);

    // Measure all of the words and spaces at once.
    e.starts.clear();
    e.ends.clear();
    for (alia_text_segment const& seg : block->segments)
    {
        if (seg.kind != ALIA_TEXT_SEGMENT_HARD_BREAK)
        {
            e.starts.push_back(static_cast<uint32_t>(seg.byte_start));
            e.ends.push_back(static_cast<uint32_t>(seg.byte_end));
        }
    }
    e.widths.assign(e.starts.size(), 0.f);
    if (!e.starts.empty())
    {
        e.measurer.measure(
            e.measurer.user,
            &font,
            font_size,
            block->text.data(),
            e.starts.data(),
            e.ends.data(),
            e.starts.size(),
            e.widths.data());
    }
    size_t measured = 0;
    for (alia_text_segment& seg : block->segments)
    {
        if (seg.kind != ALIA_TEXT_SEGMENT_HARD_BREAK)
            seg.advance_width = e.widths[measured++];
    }

    alia_font_metrics metrics{};
    e.measurer.font_metrics(e.measurer.user, &font, font_size, &metrics);
    block->ascender = metrics.ascender;
    block->descender = -metrics.descender;

    return reinterpret_cast<alia_text_block*>(block);
}

void
dom_release_block(alia_text_engine*, alia_text_block* block)
{
    delete &block_from(block);
}

// Report the typeface that `block` is set in.
void
dom_describe_block(
    alia_text_engine const*,
    alia_text_block const* block,
    alia_value_sink const* sink)
{
    dom_typeface const& typeface
        = *reinterpret_cast<dom_text_block const*>(block)->typeface;
    alia_report_string(
        sink, "family", typeface.family.data(), typeface.family.size());
    alia_report_int(sink, "weight", typeface.weight);
    alia_report_bool(sink, "italic", typeface.italic);
}

int
dom_segment_count(alia_text_engine*, alia_text_block* block)
{
    return static_cast<int>(block_from(block).segments.size());
}

void
dom_segment_info(
    alia_text_engine*,
    alia_text_block* block,
    int index,
    alia_text_segment* out)
{
    *out = block_from(block).segments[static_cast<size_t>(index)];
}

alia_draw_id
dom_draw_segments(
    alia_text_engine*,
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
    dom_text_block const& block = block_from(block_opaque);
    ALIA_ASSERT(
        first_segment >= 0 && segment_count >= 0
        && size_t(first_segment + segment_count) <= block.segments.size());

    // The segments are next to each other in the text.
    size_t byte_start = 0;
    size_t byte_end = 0;
    float advance = 0.f;
    for (int i = 0; i != segment_count; ++i)
    {
        alia_text_segment const& seg
            = block.segments[size_t(first_segment + i)];
        if (i == 0)
            byte_start = seg.byte_start;
        byte_end = seg.byte_end;
        advance += seg.advance_width;
    }

    // The run is drawn on a single line, so control characters (including
    // any newlines in the segments) are left out of it.
    char const* text = block.text.data() + byte_start;
    size_t length = byte_end - byte_start;
    std::string filtered;
    for (size_t i = 0; i != length; ++i)
    {
        if (is_control(text[i]))
        {
            for (size_t j = 0; j != length; ++j)
            {
                if (!is_control(text[j]))
                    filtered.push_back(text[j]);
            }
            text = filtered.data();
            length = filtered.size();
            break;
        }
    }

    alia_text_run_desc const run = {
        .text = text,
        .length = length,
        .typeface = block.typeface->id,
        .font_size = block.font_size,
        .color = color,
        .direction = direction,
        .selectable = selectable,
        .baseline_origin = baseline_origin,
        .advance_width = advance,
        .ascender = block.ascender,
        .descender = block.descender,
    };
    // Each call draws a single run (with its own part), even if it's empty, so
    // that the parts of later runs don't depend on it.
    alia_draw_text_run(ctx, first_id, z_index, &run);
    return alia_draw_id_make(first_id.instance, first_id.part + 1);
}

void
dom_draw_icon(
    alia_text_engine* engine,
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    void* handle,
    uint32_t codepoint,
    alia_box box,
    alia_srgba8 color)
{
    alia_dom_text_engine& e = engine_from(engine);
    dom_typeface& typeface = *static_cast<dom_typeface*>(handle);

    // Measure the font again if it has changed (e.g., because it has
    // finished loading). Browser font metrics scale linearly with the font
    // size, so they're measured once, at a size large enough to be precise.
    uint32_t const generation
        = alia_typeface_resolve(alia_ctx_system(ctx), typeface.id).generation;
    if (!typeface.has_metrics || typeface.metrics_generation != generation)
    {
        float const reference_size = 100.f;
        alia_dom_font const font = typeface.font();
        alia_font_metrics metrics{};
        e.measurer.font_metrics(
            e.measurer.user, &font, reference_size, &metrics);
        typeface.ascent_per_px = metrics.ascender / reference_size;
        typeface.descent_per_px = -metrics.descender / reference_size;
        typeface.metrics_generation = generation;
        typeface.has_metrics = true;
    }

    // The run's box is the square, and the font size is its side. The host
    // makes the line height match the box, so the browser centers the
    // font's ascent and descent in it, and the baseline here is where that
    // puts it.
    float const size = box.size.y;
    float const ascent = typeface.ascent_per_px * size;
    float const descent = typeface.descent_per_px * size;
    float const baseline = (size - (ascent + descent)) * 0.5f + ascent;

    char utf8[4];
    size_t const length = alia_utf8_encode(codepoint, utf8);
    alia_text_run_desc const run = {
        .text = utf8,
        .length = length,
        .typeface = typeface.id,
        .font_size = size,
        .color = color,
        .direction = ALIA_TEXT_DIRECTION_LTR,
        .baseline_origin = {box.min.x, box.min.y + baseline},
        .advance_width = box.size.x,
        .ascender = baseline,
        .descender = size - baseline,
    };
    alia_draw_text_run(ctx, id, z_index, &run);
}

alia_text_engine_vtable const dom_text_engine_vtable = {
    .name = "dom",
    .describe_block = dom_describe_block,
    .get_font_metrics = dom_get_font_metrics,
    .prepare_block = dom_prepare_block,
    .release_block = dom_release_block,
    .segment_count = dom_segment_count,
    .segment_info = dom_segment_info,
    .draw_segments = dom_draw_segments,
    .draw_icon = dom_draw_icon,
};

} // namespace

extern "C" {

alia_dom_text_engine*
alia_dom_text_engine_create(alia_dom_text_measurer measurer)
{
    ALIA_ASSERT(measurer.font_metrics && measurer.measure);
    auto* engine = new alia_dom_text_engine{};
    engine->base.vtable = &dom_text_engine_vtable;
    engine->base.surface_kinds
        = alia_surface_kind_bit(ALIA_SURFACE_KIND_NATIVE);
    engine->measurer = measurer;
    return engine;
}

void
alia_dom_text_engine_destroy(alia_dom_text_engine* engine)
{
    delete engine;
}

alia_text_engine*
alia_dom_text_engine_base(alia_dom_text_engine* engine)
{
    ALIA_ASSERT(engine);
    return &engine->base;
}

alia_typeface_id
alia_dom_text_engine_add_typeface(
    alia_dom_text_engine* engine, alia_ui_system* ui, alia_dom_font font)
{
    ALIA_ASSERT(engine && ui && font.family);
    auto typeface = std::make_unique<dom_typeface>();
    typeface->family = font.family;
    if (font.src)
        typeface->src = font.src;
    typeface->weight = font.weight;
    typeface->italic = font.italic;
    typeface->display = font.display;
    typeface->block_ms = font.block_ms;
    typeface->id = alia_register_typeface(ui, &engine->base, typeface.get());
    alia_typeface_id const id = typeface->id;
    engine->typefaces.push_back(std::move(typeface));
    return id;
}

bool
alia_dom_text_engine_typeface_font(
    alia_dom_text_engine const* engine,
    alia_typeface_id typeface,
    alia_dom_font* out)
{
    ALIA_ASSERT(engine && out);
    for (auto const& entry : engine->typefaces)
    {
        if (entry->id == typeface)
        {
            *out = entry->font();
            return true;
        }
    }
    return false;
}

} // extern "C"
