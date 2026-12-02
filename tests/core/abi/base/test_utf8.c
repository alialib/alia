#include <alia/abi/base/utf8.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <string.h>

// Decode all of `text` (of `length` bytes) into `out`, along with the offset
// after each codepoint, and return the number of codepoints.
static size_t
decode_all(
    char const* text,
    size_t length,
    uint32_t* out,
    size_t* offsets,
    size_t capacity)
{
    size_t count = 0;
    size_t i = 0;
    while (i < length && count < capacity)
    {
        out[count] = alia_utf8_decode(text, length, &i);
        offsets[count] = i;
        ++count;
    }
    return count;
}

static void
test_decode_valid(void)
{
    // "A", U+00E9, U+20AC, U+1F600
    char const text[] = "A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80";
    uint32_t codepoints[8];
    size_t offsets[8];
    size_t const count
        = decode_all(text, sizeof(text) - 1, codepoints, offsets, 8);
    TEST_CHECK(count == 4);
    TEST_CHECK(codepoints[0] == 0x41);
    TEST_CHECK(offsets[0] == 1);
    TEST_CHECK(codepoints[1] == 0xe9);
    TEST_CHECK(offsets[1] == 3);
    TEST_CHECK(codepoints[2] == 0x20ac);
    TEST_CHECK(offsets[2] == 6);
    TEST_CHECK(codepoints[3] == 0x1f600);
    TEST_CHECK(offsets[3] == 10);
}

static void
test_decode_malformed(void)
{
    uint32_t codepoints[8];
    size_t offsets[8];

    // A stray continuation byte is replaced on its own.
    {
        char const text[] = "\x80" "A";
        size_t const count
            = decode_all(text, sizeof(text) - 1, codepoints, offsets, 8);
        TEST_CHECK(count == 2);
        TEST_CHECK(codepoints[0] == ALIA_UTF8_REPLACEMENT_CHARACTER);
        TEST_CHECK(offsets[0] == 1);
        TEST_CHECK(codepoints[1] == 0x41);
    }

    // An interrupted sequence is replaced, and decoding resumes at the byte
    // that interrupted it.
    {
        char const text[] = "\xe2\x82" "A";
        size_t const count
            = decode_all(text, sizeof(text) - 1, codepoints, offsets, 8);
        TEST_CHECK(count == 2);
        TEST_CHECK(codepoints[0] == ALIA_UTF8_REPLACEMENT_CHARACTER);
        TEST_CHECK(offsets[0] == 2);
        TEST_CHECK(codepoints[1] == 0x41);
    }

    // A sequence that's cut off by the end of the text is replaced.
    {
        char const text[] = "\xf0\x9f\x98";
        size_t const count
            = decode_all(text, sizeof(text) - 1, codepoints, offsets, 8);
        TEST_CHECK(count == 1);
        TEST_CHECK(codepoints[0] == ALIA_UTF8_REPLACEMENT_CHARACTER);
        TEST_CHECK(offsets[0] == 3);
    }

    // Overlong encodings, surrogates, codepoints beyond U+10FFFF and invalid
    // lead bytes are all replaced.
    {
        char const* const cases[] = {
            "\xc0\xaf", // overlong '/'
            "\xe0\x80\xaf", // overlong '/'
            "\xed\xa0\x80", // U+D800
            "\xf4\x90\x80\x80", // U+110000
            "\xff",
        };
        for (size_t c = 0; c != sizeof(cases) / sizeof(cases[0]); ++c)
        {
            TEST_CASE_("case %d", (int) c);
            size_t const length = strlen(cases[c]);
            size_t i = 0;
            TEST_CHECK(
                alia_utf8_decode(cases[c], length, &i)
                == ALIA_UTF8_REPLACEMENT_CHARACTER);
            TEST_CHECK(i == length);
        }
    }
}

static void
test_encode(void)
{
    char out[4];

    TEST_CHECK(alia_utf8_encode(0x41, out) == 1);
    TEST_CHECK(memcmp(out, "A", 1) == 0);
    TEST_CHECK(alia_utf8_encode(0xe9, out) == 2);
    TEST_CHECK(memcmp(out, "\xc3\xa9", 2) == 0);
    TEST_CHECK(alia_utf8_encode(0xe5ca, out) == 3);
    TEST_CHECK(memcmp(out, "\xee\x97\x8a", 3) == 0);
    TEST_CHECK(alia_utf8_encode(0x1f600, out) == 4);
    TEST_CHECK(memcmp(out, "\xf0\x9f\x98\x80", 4) == 0);

    // Invalid codepoints are encoded as the replacement character.
    TEST_CHECK(alia_utf8_encode(0xd800, out) == 3);
    TEST_CHECK(memcmp(out, "\xef\xbf\xbd", 3) == 0);
    TEST_CHECK(alia_utf8_encode(0x110000, out) == 3);
    TEST_CHECK(memcmp(out, "\xef\xbf\xbd", 3) == 0);
}

static void
test_round_trip(void)
{
    // the boundaries between encoding lengths (and around the surrogates)
    uint32_t const codepoints[] = {
        0x0,
        0x7f,
        0x80,
        0x7ff,
        0x800,
        0xd7ff,
        0xe000,
        0xffff,
        0x10000,
        0x10ffff,
    };
    for (size_t c = 0; c != sizeof(codepoints) / sizeof(codepoints[0]); ++c)
    {
        TEST_CASE_("U+%04X", (unsigned) codepoints[c]);
        char out[4];
        size_t const length = alia_utf8_encode(codepoints[c], out);
        size_t i = 0;
        TEST_CHECK(alia_utf8_decode(out, length, &i) == codepoints[c]);
        TEST_CHECK(i == length);
    }
}

void
utf8_tests(void)
{
    test_decode_valid();
    test_decode_malformed();
    test_encode();
    test_round_trip();
}
