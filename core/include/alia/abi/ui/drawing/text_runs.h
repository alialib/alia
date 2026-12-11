#ifndef ALIA_ABI_UI_DRAWING_TEXT_RUNS_H
#define ALIA_ABI_UI_DRAWING_TEXT_RUNS_H

#include <alia/abi/base/color.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/drawing/ids.h>
#include <alia/abi/ui/text.h>

ALIA_EXTERN_C_BEGIN

// TEXT RUNS
//
// A text run is a piece of text that the core has already laid out (so it
// sits on a single line, starting at a known baseline position) but that the
// renderer shapes and rasterizes itself. This is how text reaches renderers
// that have their own text rendering, like a DOM renderer, which hands each
// run to the browser. Text engines that serve such renderers emit text runs
// from `draw_block_range` (see `alia_draw_text_run`).
//
// Note that the text is identified by typeface ID rather than by any
// renderer-specific font description. A renderer resolves the typeface
// through whatever text engine it works with.

// text run draw command - The command's payload consists of this header
// followed immediately by `length` bytes of UTF-8 text, which isn't
// null-terminated (see `alia_text_run_bytes`).
typedef struct alia_draw_text_run_command
{
    // box of the run in the local space of the command's scope - This spans
    // the run's advance horizontally and the font's ascender and descender
    // vertically.
    alia_box box;
    // start of the run's baseline, in the same space as `box`
    alia_vec2f baseline_origin;
    // font size, in physical pixels
    float font_size;
    alia_typeface_id typeface;
    alia_srgba8 color;
    // length of the text, in bytes
    uint32_t length;
    alia_text_direction direction;
    // whether the user can select the text (e.g., to copy it)
    bool selectable;
    uint8_t reserved[6];
} alia_draw_text_run_command;

// Get the text of `run`.
static inline char const*
alia_text_run_bytes(alia_draw_text_run_command const* run)
{
    return (char const*) (run + 1);
}

// description of a text run to draw
typedef struct alia_text_run_desc
{
    // UTF-8 text of the run (which doesn't need to be null-terminated)
    char const* text;
    // length of `text`, in bytes
    size_t length;
    alia_typeface_id typeface;
    // font size, in physical pixels
    float font_size;
    alia_srgba8 color;
    alia_text_direction direction;
    // whether the user can select the text (e.g., to copy it)
    bool selectable;
    // start of the run's baseline, in the current frame's local space
    alia_vec2f baseline_origin;
    // horizontal advance of the run, in physical pixels
    float advance_width;
    // ascender and descender of the font, in physical pixels (both positive)
    float ascender;
    float descender;
} alia_text_run_desc;

// Draw `run` as a text run command with draw ID `id`. (Nothing is emitted for
// an empty run.) This must only be called on draw passes.
void
alia_draw_text_run(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_text_run_desc const* run);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DRAWING_TEXT_RUNS_H */
