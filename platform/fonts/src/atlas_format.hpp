#ifndef ALIA_PLATFORM_FONTS_ATLAS_FORMAT_HPP
#define ALIA_PLATFORM_FONTS_ATLAS_FORMAT_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

// This is the format that the images of font atlases are compressed in. It's
// shared with `alia_asset_builder`, which has the encoder. The asset builder
// is a separate project that doesn't link to Alia, so this can't depend on the
// rest of Alia.
//
// The format is lossless, and it's designed for MSDF atlases. It relies on
// these properties of theirs:
//
// - Away from the edges of glyphs, all three channels are 0 or 255.
// - Near an edge, distances change at a steady rate, so a value is close to
//   what its neighbors predict.
// - Two of the channels are often the same, since each edge of a glyph is
//   normally assigned to two of them.
//
// There are two steps:
//
// 1. Turn the image into a sequence of symbols, most of which are predictable.
//    Each value is predicted from its neighbors, and its symbol says how far
//    off the prediction is (or that the value is the same as another channel).
//    (See `code_atlas_image`.) This doesn't save any space by itself, but it
//    means that a few of the symbols are far more common than the rest.
//
// 2. Store the symbols so that common ones take less space than rare ones.
//    (See "THE STREAM" below.)
//
// The compressed data starts with tables of how common each symbol is,
// followed by the symbols themselves.

namespace alia { namespace atlas_format {

// SYMBOLS

// Symbols below 256 are the difference between a value and its prediction (as
// a `uint8_t` that wraps around). The others mean that a value is the same as
// the pixel's red or green value.
constexpr int same_as_red = 256;
constexpr int same_as_green = 257;
constexpr int symbol_count = 258;

// CONTEXTS

// How common a symbol is depends on where it is in the image. For example, a
// prediction is much more likely to be exactly right in a smooth area than
// where there's a lot going on. So symbols are divided into contexts, and each
// context has its own table of frequencies. The context only depends on the
// part of the image that comes before the symbol, so the decoder always knows
// it already.

// number of levels that are used to describe how much the values around a
// pixel vary
constexpr int activity_level_count = 8;
// number of ways that a channel can relate to the ones before it
constexpr int channel_relation_count = 6;
// number of kinds of predictions (0, 255 and everything else)
constexpr int prediction_kind_count = 3;

// context for whether a pixel is the same as its neighbors, when all of those
// are entirely 0 or 255 - The symbol is either 0 or 1.
constexpr int flat_context = 0;
constexpr int context_count
    = 1
    + channel_relation_count * activity_level_count * prediction_kind_count;

// Get the activity level for a sum of three differences between neighbors.
inline int
get_activity_level(int sum)
{
    constexpr int thresholds[activity_level_count - 1]
        = {1, 4, 12, 30, 60, 110, 180};
    int level = 0;
    while (level != activity_level_count - 1 && sum >= thresholds[level])
        ++level;
    return level;
}

// Go through the symbols for an image of tightly packed RGB pixels.
//
// This calls `code(context, get_symbol)` for each symbol, which must return
// the symbol. The encoder gets it by calling `get_symbol()` and records it.
// The decoder reads it from the compressed data instead (without calling
// `get_symbol`), so in that case, this fills in the image as it goes.
template<class Code>
void
code_atlas_image(uint8_t* pixels, size_t width, size_t height, Code&& code)
{
    constexpr int max_activity = 3 * 255;
    uint8_t activity_levels[max_activity + 1];
    for (int i = 0; i <= max_activity; ++i)
        activity_levels[i] = uint8_t(get_activity_level(i));

    size_t const stride = width * 3;
    // stand-in for neighbors that are outside of the image
    constexpr uint8_t outside[3] = {0, 0, 0};

    for (size_t y = 0; y != height; ++y)
    {
        uint8_t* const row = pixels + y * stride;
        for (size_t x = 0; x != width; ++x)
        {
            uint8_t* const pixel = row + x * 3;
            uint8_t const* const left = x != 0 ? pixel - 3 : outside;
            uint8_t const* const above = y != 0 ? pixel - stride : outside;
            uint8_t const* const above_left
                = x != 0 && y != 0 ? above - 3 : outside;
            uint8_t const* const above_right
                = x + 1 != width && y != 0 ? above + 3 : outside;

            uint8_t const flat = left[0];
            if ((flat == 0 || flat == 255) && left[1] == flat
                && left[2] == flat && above[0] == flat && above[1] == flat
                && above[2] == flat)
            {
                int const is_flat = code(flat_context, [&] {
                    return int(
                        pixel[0] == flat && pixel[1] == flat
                        && pixel[2] == flat);
                });
                if (is_flat)
                {
                    pixel[0] = pixel[1] = pixel[2] = flat;
                    continue;
                }
            }

            for (int c = 0; c != 3; ++c)
            {
                int const l = left[c];
                int const a = above[c];
                int const al = above_left[c];
                int const ar = above_right[c];

                // Assume that the values form a plane, unless there seems to
                // be an edge here. (This is the predictor from JPEG-LS.)
                int const low = std::min(l, a);
                int const high = std::max(l, a);
                int const prediction = al >= high ? low
                                     : al <= low  ? high
                                                  : l + a - al;

                // If the channel has been the same as an earlier one, it
                // probably still is.
                auto matches = [&](int other) {
                    return l == left[other] && a == above[other];
                };
                int relation = 0;
                if (c == 1)
                    relation = matches(0) ? 2 : 1;
                else if (c == 2)
                    relation = matches(0) ? 4 : matches(1) ? 5 : 3;

                int const activity = activity_levels
                    [std::abs(l - al) + std::abs(al - a) + std::abs(a - ar)];
                int const prediction_kind
                    = prediction == 0   ? 1
                    : prediction == 255 ? 2
                                        : 0;
                int const context
                    = 1
                    + (relation * activity_level_count + activity)
                          * prediction_kind_count
                    + prediction_kind;

                int const symbol = code(context, [&]() -> int {
                    if (c != 0 && pixel[c] == pixel[0])
                        return same_as_red;
                    if (c == 2 && pixel[2] == pixel[1])
                        return same_as_green;
                    return uint8_t(pixel[c] - prediction);
                });
                pixel[c] = symbol == same_as_red ? pixel[0]
                         : symbol == same_as_green
                             ? pixel[1]
                             : uint8_t(prediction + symbol);
            }
        }
    }
}

// FREQUENCIES

// The frequencies of the symbols in each context add up to this. (A context
// that isn't used just has symbol 0.)
constexpr int frequency_bits = 11;
constexpr int frequency_total = 1 << frequency_bits;

// In the compressed data, the frequencies for each context are in order, as
// follows:
//
// - A frequency of 0 is a 0, followed by the number of additional symbols that
//   also have a frequency of 0.
// - A frequency below 128 is a single byte.
// - Any other frequency is two bytes, with the high byte first and with its
//   highest bit set.

// THE STREAM

// The symbols are stored with rANS (range asymmetric numeral systems). It
// gives each symbol an amount of space that depends on its frequency. A symbol
// that makes up half of its context takes one bit, one that makes up a quarter
// takes two bits, and one that makes up nearly all of it takes almost nothing.
//
// The decoder has a state, which is an integer that has the next few symbols
// packed into it. This is how it gets a symbol:
//
// 1. It extracts the low bits of the state, which constitute a number from 0
//    to `frequency_total - 1`. That range of numbers is divided across the
//    symbols according to their relative frequency. (More frequent symbols are
//    allocated larger intervals within the range.) The symbol is identified
//    according to the interval where the low bits land.
//
// 2. It removes the symbol from the state, which reduces the state by a factor
//    of about `frequency / frequency_total`. (Thus, common symbols take less
//    space.)
//
// 3. If the state is now below `minimum_state`, it shifts in bytes from the
//    data until it isn't. This only depends on the size of the state. Symbols
//    don't use whole numbers of bits, so it can take many common symbols
//    before another byte is needed, while a rare one can need two at once.
//
// The encoder does the reverse of each step. The last symbol that it adds is
// the first one that the decoder gets, so it goes through the symbols
// backwards.
//
// Note that the bytes that are waiting in the stream aren't part of the state.
// The encoder shifts them out of the state to make room for a symbol, and
// nothing changes them until the decoder removes that symbol and shifts them
// back in. So all of the math is done on the state alone.

// The symbols alternate between two states, which lets the CPU work on both at
// once. The stream starts with both states (each with its high byte first),
// followed by the bytes that are shifted into them.
constexpr int stream_state_count = 2;
// A state gets another byte whenever it's below this.
constexpr uint32_t minimum_state = uint32_t(1) << 23;

// The decoder has a table for each context, which is indexed by the low bits
// of the state. Every symbol has as many entries as its frequency.
struct decoder_table_entry
{
    uint32_t symbol : 9;
    uint32_t frequency : 12;
    // index of the entry among the ones for the same symbol
    uint32_t offset : 11;
};
// number of entries in the tables for all contexts
constexpr size_t decoder_table_entry_count
    = size_t(context_count) * frequency_total;

// Decompress an image into `pixels`, as tightly packed RGB. `tables` is
// scratch memory with room for `decoder_table_entry_count` entries. (It
// doesn't have to be initialized.) If the data is invalid, the result is
// garbage, but this never reads or writes out of bounds.
inline void
decompress_atlas_image(
    uint8_t const* data,
    size_t size,
    uint8_t* pixels,
    size_t width,
    size_t height,
    decoder_table_entry* tables)
{
    uint8_t const* const end = data + size;
    auto next_byte = [&]() -> uint32_t { return data != end ? *data++ : 0; };

    for (int context = 0; context != context_count; ++context)
    {
        decoder_table_entry* const table
            = tables + size_t(context) * frequency_total;
        int entry_count = 0;
        for (int symbol = 0; symbol < symbol_count; ++symbol)
        {
            int frequency = int(next_byte());
            if (frequency == 0)
            {
                symbol += int(next_byte());
                continue;
            }
            if (frequency >= 128)
                frequency = (frequency - 128) << 8 | int(next_byte());
            frequency = std::min(frequency, frequency_total - entry_count);
            for (int i = 0; i != frequency; ++i)
            {
                table[entry_count++]
                    = {uint32_t(symbol), uint32_t(frequency), uint32_t(i)};
            }
        }
        // If the data is invalid, there can be entries left over.
        while (entry_count != frequency_total)
            table[entry_count++] = {0, 0, 0};
    }

    uint32_t states[stream_state_count];
    for (uint32_t& state : states)
    {
        state = 0;
        for (int i = 0; i != 4; ++i)
            state = state << 8 | next_byte();
    }

    unsigned next_state = 0;
    code_atlas_image(pixels, width, height, [&](int context, auto&&) {
        uint32_t& state = states[next_state];
        next_state = (next_state + 1) % stream_state_count;
        // Look up the symbol.
        decoder_table_entry const entry = tables
            [size_t(context) * frequency_total
             + (state & (frequency_total - 1))];
        // Remove it from the state.
        state = entry.frequency * (state >> frequency_bits) + entry.offset;
        // Refill the state if it's become too small.
        while (state < minimum_state && data != end)
            state = state << 8 | *data++;
        return int(entry.symbol);
    });
}

}} // namespace alia::atlas_format

#endif
