#ifndef ALIA_PLATFORM_FONTS_H
#define ALIA_PLATFORM_FONTS_H

#include <alia/platform/shell.h>

#include <stdbool.h>

ALIA_EXTERN_C_BEGIN

// The shell's stock fonts are Roboto (regular and bold), Roboto Mono and
// Material Symbols (for icons). They're defined by the manifests in
// `platform/shell/assets`, which the asset builder turns into an MSDF atlas
// (for GPU surfaces) and a web font file for each font (for DOM surfaces).
// Both are generated from the same font files, with the same glyphs, so text
// and icons look the same on both kinds of surface.

typedef struct alia_dom_text_engine alia_dom_text_engine;

// Set up the stock fonts for GPU surfaces. This uploads the stock MSDF atlas,
// creates the MSDF text engine (see `alia_shell_setup_msdf_text`), assigns the
// stock typefaces for GPU surfaces and maps the standard icons on GPU surfaces
// to their glyphs. This requires a GPU renderer to be installed on `ui`.
bool
alia_shell_setup_stock_gpu_text(alia_shell* shell, alia_ui_system* ui);

// Set up the stock fonts for DOM (native) surfaces. This registers the stock
// web fonts as typefaces with `engine`, assigns them as the stock typefaces
// for native surfaces and maps the standard icons on native surfaces to their
// glyphs.
//
// The font files are expected at `font_url_prefix` followed by each font's
// manifest ID and `.ttf` (e.g., "fonts/roboto_regular.ttf" for a prefix of
// "fonts/"), as the asset builder names them.
void
alia_shell_setup_stock_dom_text(
    alia_shell* shell,
    alia_ui_system* ui,
    alia_dom_text_engine* engine,
    char const* font_url_prefix);

ALIA_EXTERN_C_END

#endif /* ALIA_PLATFORM_FONTS_H */
