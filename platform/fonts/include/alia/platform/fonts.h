#ifndef ALIA_PLATFORM_FONTS_H
#define ALIA_PLATFORM_FONTS_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/msdf.h>
#include <alia/platform/shell.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

ALIA_EXTERN_C_BEGIN

// A font set is a group of fonts that an app hands to the platform as data
// (see `alia_app_config::fonts`). It's normally generated from font manifests
// by `alia_add_font_set` (in `cmake/fonts.cmake`).
//
// Each kind of text engine needs its own representation of the fonts. A font
// set can have several, and it only has the ones that its build uses. All of
// them have the same fonts (in the same order) with the same glyphs, so text
// looks the same whichever one is used.

// index that stands for no font
#define ALIA_FONT_NONE 0xffffffffu

// description of one font, which applies to every representation of it
typedef struct alia_font_info
{
    // ID from the manifest - The font's file is named after this.
    char const* id;
    // font family name (e.g., "Source Sans 3")
    char const* family;
    // weight, on the scale that OpenType and CSS use (from 1 to 1000, where
    // 400 is regular and 700 is bold)
    int weight;
    // whether the font's glyphs are icons - Glyphs from another font would be
    // meaningless in place of these, so there's no fallback for them.
    bool is_icon_font;
} alia_font_info;

// MSDF atlas of the fonts in a font set, for the MSDF text engine
typedef struct alia_font_atlas
{
    // metrics and glyph tables for each font in the set
    alia_msdf_font_description const* fonts;
    // size of the image, in pixels
    int width;
    int height;
    // compressed image (see `alia_font_atlas_decompress`) and its size, in
    // bytes
    uint8_t const* image;
    size_t image_size;
} alia_font_atlas;

// Get the size of the uncompressed image of `atlas`, in bytes.
size_t
alia_font_atlas_image_size(alia_font_atlas const* atlas);

// Get the number of bytes of scratch memory that `alia_font_atlas_decompress`
// needs.
size_t
alia_font_atlas_decompress_scratch_size(void);

// Decompress the image of `atlas` into `out`, as tightly packed RGB pixels.
// `out` must have room for `alia_font_atlas_image_size` bytes. `scratch` must
// have room for `alia_font_atlas_decompress_scratch_size` bytes and be aligned
// for a `uint32_t`. It's only needed for the duration of the call.
void
alia_font_atlas_decompress(
    alia_font_atlas const* atlas, uint8_t* out, void* scratch);

typedef struct alia_font_set
{
    alia_font_info const* fonts;
    size_t font_count;
    // index of the font that fills each of the shell's typeface roles, or
    // `ALIA_FONT_NONE` for a role that has no font of its own (in which case
    // the shell might use one from another role)
    uint32_t roles[ALIA_SHELL_TYPEFACE_ROLE_COUNT];
    // codepoint of each standard icon in the font that fills the icon role, or
    // 0 for an icon that has no glyph
    uint32_t standard_icons[ALIA_STANDARD_ICON_COUNT];
    // MSDF atlas, or null if the set doesn't have one
    alia_font_atlas const* atlas;
    // URL prefix of the font files, or null if the set doesn't have them -
    // Each file is at this prefix, followed by the font's ID and ".ttf".
    char const* file_prefix;
} alia_font_set;

ALIA_EXTERN_C_END

#endif /* ALIA_PLATFORM_FONTS_H */
