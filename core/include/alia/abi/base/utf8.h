#ifndef ALIA_ABI_BASE_UTF8_H
#define ALIA_ABI_BASE_UTF8_H

#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

// This file provides utilities for working with UTF-8 text.

// the codepoint that malformed text decodes to (and that invalid codepoints
// encode as)
#define ALIA_UTF8_REPLACEMENT_CHARACTER ((uint32_t) 0xfffd)

// Decode the UTF-8 sequence that starts at `text[*i]` (and ends before
// `text[length]`), advance `*i` past it, and return its codepoint. `*i` must
// be less than `length`.
//
// Malformed sequences (including truncated, overlong and surrogate
// sequences, and those beyond U+10FFFF) decode to
// `ALIA_UTF8_REPLACEMENT_CHARACTER`. In that case, `*i` is advanced past the
// bytes that were consumed, but never past a byte that could start a new
// sequence, so decoding picks up again at the next valid sequence.
//
static inline uint32_t
alia_utf8_decode(char const* text, size_t length, size_t* i)
{
    uint8_t const lead = (uint8_t) text[*i];
    ++*i;
    if (lead < 0x80)
        return lead;

    int extra;
    uint32_t codepoint;
    // smallest codepoint that needs this many bytes (to reject overlong
    // encodings)
    uint32_t minimum;
    if ((lead & 0xe0) == 0xc0)
    {
        extra = 1;
        codepoint = lead & 0x1f;
        minimum = 0x80;
    }
    else if ((lead & 0xf0) == 0xe0)
    {
        extra = 2;
        codepoint = lead & 0x0f;
        minimum = 0x800;
    }
    else if ((lead & 0xf8) == 0xf0)
    {
        extra = 3;
        codepoint = lead & 0x07;
        minimum = 0x10000;
    }
    else
    {
        // This is a stray continuation byte or an invalid lead byte.
        return ALIA_UTF8_REPLACEMENT_CHARACTER;
    }

    for (int k = 0; k != extra; ++k)
    {
        if (*i == length || ((uint8_t) text[*i] & 0xc0) != 0x80)
            return ALIA_UTF8_REPLACEMENT_CHARACTER;
        codepoint = (codepoint << 6) | ((uint8_t) text[*i] & 0x3f);
        ++*i;
    }

    if (codepoint < minimum || codepoint > 0x10ffff
        || (codepoint >= 0xd800 && codepoint <= 0xdfff))
    {
        return ALIA_UTF8_REPLACEMENT_CHARACTER;
    }
    return codepoint;
}

// Encode `codepoint` as UTF-8 into `out` and return the length (from 1 to 4).
// Invalid codepoints (surrogates and those beyond U+10FFFF) are encoded as
// `ALIA_UTF8_REPLACEMENT_CHARACTER`.
static inline size_t
alia_utf8_encode(uint32_t codepoint, char out[4])
{
    if (codepoint > 0x10ffff || (codepoint >= 0xd800 && codepoint <= 0xdfff))
        codepoint = ALIA_UTF8_REPLACEMENT_CHARACTER;
    if (codepoint < 0x80)
    {
        out[0] = (char) codepoint;
        return 1;
    }
    if (codepoint < 0x800)
    {
        out[0] = (char) (0xc0 | (codepoint >> 6));
        out[1] = (char) (0x80 | (codepoint & 0x3f));
        return 2;
    }
    if (codepoint < 0x10000)
    {
        out[0] = (char) (0xe0 | (codepoint >> 12));
        out[1] = (char) (0x80 | ((codepoint >> 6) & 0x3f));
        out[2] = (char) (0x80 | (codepoint & 0x3f));
        return 3;
    }
    out[0] = (char) (0xf0 | (codepoint >> 18));
    out[1] = (char) (0x80 | ((codepoint >> 12) & 0x3f));
    out[2] = (char) (0x80 | ((codepoint >> 6) & 0x3f));
    out[3] = (char) (0x80 | (codepoint & 0x3f));
    return 4;
}

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_BASE_UTF8_H */
