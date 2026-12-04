#ifndef ALIA_PLATFORMS_DOM_TEXT_ENGINE_H
#define ALIA_PLATFORMS_DOM_TEXT_ENGINE_H

#include <alia/abi/base/object.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/text.h>

#include <stddef.h>
#include <stdint.h>

ALIA_EXTERN_C_BEGIN

// The DOM text engine serves text on DOM surfaces. Alia lays the text out
// (using measurements that come from the same fonts that the DOM renders
// with), and the engine draws each laid-out range as a text run, which the
// DOM driver turns into a text node for the host to render.
//
// The engine itself is platform-neutral. Measurement comes from a host-
// supplied `alia_dom_text_measurer` (e.g., one that measures with the
// browser's canvas text API).
//
// Text is split into words (runs of non-space characters), runs of spaces,
// and newlines (which are hard breaks). Control characters other than newlines
// are ignored.

typedef struct alia_dom_text_engine alia_dom_text_engine;

// policy for displaying text in a font that's still loading (like CSS
// `font-display`) - Note that a renderer can't tell a font that's slow to load
// from one that will never arrive (e.g., because its connection stalled), so
// hiding text indefinitely is only appropriate when fallback text would be
// meaningless. If a font fails to load, its text is always shown in a
// fallback font.
typedef uint8_t alia_dom_font_display;
enum
{
    // Hide the text for up to the font's `block_ms` (or 3 seconds if that's 0)
    // and then show it in a fallback font until the font arrives.
    ALIA_DOM_FONT_DISPLAY_AUTO = 0,
    // Hide the text until the font loads (or fails to load). This is meant for
    // fonts whose fallback glyphs would be meaningless, like icon fonts.
    ALIA_DOM_FONT_DISPLAY_BLOCK = 1,
    // Show the text in a fallback font right away and switch to the font when
    // it arrives.
    ALIA_DOM_FONT_DISPLAY_SWAP = 2,
};

// a font as the DOM renders it
typedef struct alia_dom_font
{
    // CSS font family list (e.g., "Roboto, sans-serif")
    char const* family;
    // URL of the font file, or null for a font that's available by name
    // (e.g., a system font) - If this is set, the file is registered under
    // `family` (like a CSS `@font-face` rule), along with this weight and
    // style, so `family` must be a single family name (quoted if CSS requires
    // it, e.g., "\"Source Sans 3\""). Several typefaces can share a family,
    // each with the file for its own weight and style.
    char const* src;
    // CSS font weight (e.g., 400)
    int weight;
    bool italic;
    // how text is displayed while the font loads
    alia_dom_font_display display;
    // for `ALIA_DOM_FONT_DISPLAY_AUTO`, the longest that text is hidden while
    // the font loads, in milliseconds (or 0 for the default of 3 seconds)
    uint32_t block_ms;
} alia_dom_font;

// source of text measurements for the DOM text engine - Sizes are in pixels.
typedef struct alia_dom_text_measurer
{
    void* user;
    // Fill `out` with the metrics of `font` at `size`. Note that the
    // descender is negative (below the baseline), as with all Alia font
    // metrics.
    void (*font_metrics)(
        void* user,
        alia_dom_font const* font,
        float size,
        alia_font_metrics* out);
    // Measure the advance widths of `count` pieces of `text` in `font` at
    // `size`. Piece `i` is the bytes `[starts[i], ends[i])` of `text`, and its
    // width goes into `widths[i]`.
    void (*measure)(
        void* user,
        alia_dom_font const* font,
        float size,
        char const* text,
        uint32_t const* starts,
        uint32_t const* ends,
        size_t count,
        float* widths);
} alia_dom_text_measurer;

alia_dom_text_engine*
alia_dom_text_engine_create(alia_dom_text_measurer measurer);

// Destroy `engine`. The typefaces registered through it must no longer be in
// use.
void
alia_dom_text_engine_destroy(alia_dom_text_engine* engine);

// Get the core engine interface of `engine`.
alia_text_engine*
alia_dom_text_engine_base(alia_dom_text_engine* engine);

// Register `font` as a typeface in `ui` that's served by `engine`, and return
// its ID. `font` is copied.
alia_typeface_id
alia_dom_text_engine_add_typeface(
    alia_dom_text_engine* engine, alia_ui_system* ui, alia_dom_font font);

// Get the font of `typeface`, which must be one that `engine` serves. Return
// false (and leave `*out` alone) if it isn't. The strings in `*out` remain
// valid as long as `engine` does. Renderers use this to render text in the
// same fonts that the engine measured it with.
bool
alia_dom_text_engine_typeface_font(
    alia_dom_text_engine const* engine,
    alia_typeface_id typeface,
    alia_dom_font* out);

ALIA_EXTERN_C_END

#endif /* ALIA_PLATFORMS_DOM_TEXT_ENGINE_H */
