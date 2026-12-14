#include <alia/abi/base/introspection.h>

#include <string.h>

// Acutest main is provided by `tests/core/abi/runner.c`.
#define TEST_NO_MAIN
#include "acutest.h"

// Check that `value` is formatted (with `flags`) as `expected`.
static void
check_format(
    alia_value const* value, alia_format_flags flags, char const* expected)
{
    char buffer[64];
    size_t const length
        = alia_value_format(value, flags, buffer, sizeof(buffer));
    TEST_CHECK(strcmp(buffer, expected) == 0);
    TEST_MSG("formatted: %s, expected: %s", buffer, expected);
    TEST_CHECK(length == strlen(expected));
}

static void
test_value_format(void)
{
    alia_value v;

    v.kind = ALIA_VALUE_BOOL;
    v.data.b = true;
    check_format(&v, 0, "true");

    v.kind = ALIA_VALUE_INT;
    v.data.i = -12;
    check_format(&v, 0, "-12");

    v.kind = ALIA_VALUE_UINT;
    v.data.u = 12u;
    check_format(&v, 0, "12");

    v.kind = ALIA_VALUE_FLOAT;
    v.data.f = 1.5;
    check_format(&v, 0, "1.5");

    // Strings are quoted, and the text needn't be null-terminated.
    v.kind = ALIA_VALUE_STRING;
    v.data.text.chars = "say \"hi\"!";
    v.data.text.length = 8;
    check_format(&v, 0, "\"say \\\"hi\\\"\"");

    // Valid UTF-8 is written as it is, but control characters and bytes that
    // aren't valid UTF-8 are escaped. (A spelled-out replacement character is
    // valid.)
    v.data.text.chars = "caf\xc3\xa9\t\xff\xef\xbf\xbd\xc2\x85";
    v.data.text.length = 12;
    check_format(&v, 0, "\"caf\xc3\xa9\\x09\\xff\xef\xbf\xbd\\xc2\\x85\"");
    // A truncated sequence is escaped too.
    v.data.text.chars = "ab\xe2\x82";
    v.data.text.length = 4;
    check_format(&v, 0, "\"ab\\xe2\\x82\"");

    v.kind = ALIA_VALUE_SYMBOL;
    v.data.text.chars = "empty";
    v.data.text.length = 5;
    check_format(&v, 0, "empty");

    v.kind = ALIA_VALUE_INSTANCE_ID;
    v.data.instance_id = 42u;
    check_format(&v, 0, "#42");

    // Structured IDs are formatted as `alia_id_format` formats them.
    v.kind = ALIA_VALUE_ID;
    v.data.id = alia_id_make_i32(3);
    check_format(&v, 0, "3");
    check_format(&v, ALIA_FORMAT_ID_TYPES, "i32 3");
}

void
introspection_tests(void)
{
    test_value_format();
}
