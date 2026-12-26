#include <alia/platform/fonts.h>

#include "atlas_format.hpp"

extern "C" {

size_t
alia_font_atlas_image_size(alia_font_atlas const* atlas)
{
    ALIA_ASSERT(atlas);
    return size_t(atlas->width) * size_t(atlas->height) * 3;
}

size_t
alia_font_atlas_decompress_scratch_size(void)
{
    return alia::atlas_format::decoder_table_entry_count
         * sizeof(alia::atlas_format::decoder_table_entry);
}

void
alia_font_atlas_decompress(
    alia_font_atlas const* atlas, uint8_t* out, void* scratch)
{
    ALIA_ASSERT(atlas);
    ALIA_ASSERT(out);
    ALIA_ASSERT(scratch);
    alia::atlas_format::decompress_atlas_image(
        atlas->image,
        atlas->image_size,
        out,
        size_t(atlas->width),
        size_t(atlas->height),
        static_cast<alia::atlas_format::decoder_table_entry*>(scratch));
}

} // extern "C"
