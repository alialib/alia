#ifndef ALIA_ABI_UI_MSDF_H
#define ALIA_ABI_UI_MSDF_H

#include <alia/abi/base/color.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/text.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_ui_system alia_ui_system;
typedef struct alia_msdf_text_engine alia_msdf_text_engine;

// one glyph of an MSDF glyph run
typedef struct alia_msdf_glyph_quad
{
    // quad in the local space of the command's scope
    alia_box box;
    // texture coordinates of the glyph within the atlas
    float uv_rect[4];
} alia_msdf_glyph_quad;

// MSDF glyph run draw command - This draws a run of glyphs that share a color
// and scale. The command's payload consists of this header followed
// immediately by `glyph_count` glyph quads (see `alia_msdf_run_glyphs`).
typedef struct alia_draw_msdf_run_command
{
    alia_srgba8 color;
    float sdf_scale;
    uint32_t glyph_count;
    uint32_t reserved;
} alia_draw_msdf_run_command;

// Get the glyph quads of `run`.
static inline alia_msdf_glyph_quad const*
alia_msdf_run_glyphs(alia_draw_msdf_run_command const* run)
{
    return (alia_msdf_glyph_quad const*) (run + 1);
}

typedef struct alia_msdf_font_metrics
{
    float em_size;
    float line_height;
    float ascender;
    float descender;
    float underline_y;
    float underline_thickness;
    float cap_height;
} alia_msdf_font_metrics;

typedef struct alia_msdf_atlas_description
{
    float distance_range;
    float distance_range_middle;
    float font_size;
    float width;
    float height;
} alia_msdf_atlas_description;

typedef struct alia_msdf_glyph
{
    uint32_t unicode;
    float advance;
    bool visible;
    float plane_left, plane_bottom, plane_right, plane_top;
    float atlas_left, atlas_bottom, atlas_right, atlas_top;
} alia_msdf_glyph;

typedef struct alia_msdf_kerning_pair
{
    uint32_t left;
    uint32_t right;
    float adjustment;
} alia_msdf_kerning_pair;

typedef struct alia_msdf_font_description
{
    alia_msdf_font_metrics metrics;
    alia_msdf_atlas_description atlas;

    alia_msdf_glyph const* glyphs;
    size_t glyph_count;

    alia_msdf_kerning_pair const* kerning_pairs;
    size_t kerning_pair_count;
} alia_msdf_font_description;

typedef struct alia_msdf_break_result
{
    size_t next;
    float width;
} alia_msdf_break_result;

typedef struct alia_msdf_atlas_rle
{
    uint8_t const* rle_r;
    size_t rle_r_size;
    uint8_t const* rle_g;
    size_t rle_g_size;
    uint8_t const* rle_b;
    size_t rle_b_size;
    int width;
    int height;
    size_t decompressed_size;
} alia_msdf_atlas_rle;

typedef struct alia_msdf_atlas_image
{
    uint8_t const* rgb;
    int width;
    int height;
} alia_msdf_atlas_image;

void
alia_msdf_atlas_rle_decompress(
    uint8_t const* rle_r,
    size_t rle_r_size,
    uint8_t const* rle_g,
    size_t rle_g_size,
    uint8_t const* rle_b,
    size_t rle_b_size,
    uint8_t* out_rgb,
    size_t out_size);

void
alia_msdf_decompress_atlas_rle(
    alia_msdf_atlas_rle const* atlas_rle, uint8_t* out_rgb, size_t out_size);

void
alia_ui_bind_msdf_text_engine(
    alia_ui_system* ui, alia_msdf_text_engine* engine);

void
alia_ui_unbind_msdf_text_engine(alia_ui_system* ui);

alia_msdf_text_engine*
alia_msdf_create_text_engine(
    alia_msdf_font_description const* font_descriptions, size_t font_count);

void
alia_msdf_destroy_text_engine(alia_msdf_text_engine* ctx);

// Register one of the engine's fonts as a core typeface, returning its
// `alia_typeface_id`. This adapts the MSDF engine to the abstract text engine
// interface so the font can be resolved, activated, and drawn through the core
// text system.
alia_typeface_id
alia_msdf_register_typeface(
    alia_ui_system* ui, alia_msdf_text_engine* engine, size_t font_index);

alia_msdf_font_metrics const*
alia_msdf_get_font_metrics(alia_msdf_text_engine* ctx, size_t font_index);

float
alia_msdf_measure_text_width(
    alia_msdf_text_engine* ctx,
    size_t font_index,
    char const* text,
    size_t length,
    float font_size);

float
alia_msdf_measure_codepoint_width(
    alia_msdf_text_engine* ctx,
    size_t font_index,
    uint32_t codepoint,
    float font_size);

alia_msdf_break_result
alia_msdf_break_text(
    alia_msdf_text_engine* ctx,
    size_t font_index,
    char const* text,
    size_t start,
    size_t end,
    size_t buffer_length,
    float scale,
    float width,
    bool force_break);

// Draw `text` as a single glyph run, using the draw part `id`. Return the draw
// ID after it.
alia_draw_id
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
    size_t font_index);

// Draw a single glyph for `codepoint`, using the draw part `id`. Return the
// draw ID after it.
alia_draw_id
alia_msdf_draw_codepoint(
    alia_msdf_text_engine* fonts,
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    uint32_t codepoint,
    float scale,
    alia_vec2f position,
    alia_srgba8 color,
    size_t font_index);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_MSDF_H */
