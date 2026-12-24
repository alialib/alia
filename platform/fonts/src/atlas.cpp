#include <alia/platform/fonts.h>

namespace {

// Decompress one channel of an atlas image into every third byte of `out`,
// for `count` pixels. The compressed data is a sequence of single bytes,
// except that 0x00 and 0xff are each followed by the number of times that
// they're repeated.
void
decompress_channel(
    uint8_t const* data, size_t size, uint8_t* out, size_t count)
{
    size_t position = 0;
    size_t i = 0;
    while (i < size && position < count)
    {
        uint8_t const value = data[i++];
        size_t run = 1;
        if (value == 0x00 || value == 0xff)
        {
            if (i >= size)
                break;
            run = data[i++];
        }
        for (; run != 0 && position < count; --run, ++position)
            out[position * 3] = value;
    }
}

} // namespace

extern "C" {

size_t
alia_font_atlas_image_size(alia_font_atlas const* atlas)
{
    ALIA_ASSERT(atlas);
    return size_t(atlas->width) * size_t(atlas->height) * 3;
}

void
alia_font_atlas_decompress(alia_font_atlas const* atlas, uint8_t* out)
{
    ALIA_ASSERT(atlas);
    ALIA_ASSERT(out);
    size_t const pixel_count = size_t(atlas->width) * size_t(atlas->height);
    for (int channel = 0; channel != 3; ++channel)
    {
        decompress_channel(
            atlas->channels[channel],
            atlas->channel_sizes[channel],
            out + channel,
            pixel_count);
    }
}

} // extern "C"
