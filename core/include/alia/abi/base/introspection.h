#ifndef ALIA_ABI_BASE_INTROSPECTION_H
#define ALIA_ABI_BASE_INTROSPECTION_H

#include <alia/abi/base/ids.h>
#include <alia/abi/prelude.h>

#include <stdint.h>
#include <string.h>

// This file defines what tools use to say whose code something is (see
// "Modules and names" in `docs/design/inspection.md`), how code reports
// values to tools, and how values (including IDs) are formatted as text.

ALIA_EXTERN_C_BEGIN

// `alia_module` describes a named body of code with an owner: Alia itself, a
// library or the application. A module is a static object, and it's
// identified by its address (and by its name only across DLLs, which may
// each have a copy). A null module means the application, so code that
// declares nothing is the application's.
typedef struct alia_module
{
    // short name that tools show (e.g., "alia" or "acme")
    char const* name;
} alia_module;

// Alia's own module
extern alia_module const alia_core_module;

// Determine if `a` and `b` are the same module. Modules with the same name
// are the same, since a DLL may have its own copy of a module.
static inline bool
alia_module_equal(alia_module const* a, alia_module const* b)
{
    if (a == b)
        return true;
    if (!a || !b)
        return false;
    char const* x = a->name;
    char const* y = b->name;
    while (*x && *x == *y)
    {
        ++x;
        ++y;
    }
    return *x == *y;
}

// VALUES
//
// Tools read values (e.g., those of substrate fields and custom IDs) through
// describe functions. A describe function reports a value to a sink, as a
// typed value rather than as text, so that tools can format it. It can
// follow that with named details (e.g., a text cache can report its text and
// then the value that the text was formatted from).

// kinds of values that a describe function can report
typedef enum alia_value_kind
{
    ALIA_VALUE_BOOL,
    ALIA_VALUE_INT,
    ALIA_VALUE_UINT,
    ALIA_VALUE_FLOAT,
    // text that the value holds (which tools show as a string)
    ALIA_VALUE_STRING,
    // text that names the value or its state (e.g., an enumerator, or
    // "empty"), which tools show as is
    ALIA_VALUE_SYMBOL,
    // the value of an instance ID (`alia_instance_id`)
    ALIA_VALUE_INSTANCE_ID,
    // a structured ID (`alia_id_view`)
    ALIA_VALUE_ID
} alia_value_kind;

// a value that a describe function reports
typedef struct alia_value
{
    alia_value_kind kind;
    union
    {
        bool b;
        int64_t i;
        uint64_t u;
        double f;
        // the text of a string or symbol (which needn't be null-terminated)
        struct
        {
            char const* chars;
            size_t length;
        } text;
        // the value of an instance ID - This is a plain integer here, since
        // instance IDs belong to the kernel.
        uint64_t instance_id;
        // a structured ID (whose data needn't outlive the report)
        alia_id_view id;
    } data;
} alia_value;

// receiver of the values that a describe function reports
typedef struct alia_value_sink
{
    // Receive a value. `name` is null for the described thing's own value
    // (which comes first) and names a detail otherwise, as a single token in
    // the style of an identifier (e.g., `font_size`). The value's text (or
    // its ID's data) is only valid during the call.
    void (*report)(void* user_data, char const* name, alia_value const* value);
    void* user_data;
} alia_value_sink;

// Report `value` to `sink`, named `name` (or null for the described thing's
// own value).
static inline void
alia_report(alia_value_sink const* sink, char const* name, alia_value value)
{
    sink->report(sink->user_data, name, &value);
}

// Report a Boolean to `sink`.
static inline void
alia_report_bool(alia_value_sink const* sink, char const* name, bool value)
{
    alia_value v;
    v.kind = ALIA_VALUE_BOOL;
    v.data.b = value;
    alia_report(sink, name, v);
}

// Report an integer to `sink`.
static inline void
alia_report_int(alia_value_sink const* sink, char const* name, int64_t value)
{
    alia_value v;
    v.kind = ALIA_VALUE_INT;
    v.data.i = value;
    alia_report(sink, name, v);
}

// Report an unsigned integer to `sink`.
static inline void
alia_report_uint(alia_value_sink const* sink, char const* name, uint64_t value)
{
    alia_value v;
    v.kind = ALIA_VALUE_UINT;
    v.data.u = value;
    alia_report(sink, name, v);
}

// Report a floating-point number to `sink`.
static inline void
alia_report_float(alia_value_sink const* sink, char const* name, double value)
{
    alia_value v;
    v.kind = ALIA_VALUE_FLOAT;
    v.data.f = value;
    alia_report(sink, name, v);
}

// Report text that a value holds (`length` bytes at `chars`) to `sink`.
static inline void
alia_report_string(
    alia_value_sink const* sink,
    char const* name,
    char const* chars,
    size_t length)
{
    alia_value v;
    v.kind = ALIA_VALUE_STRING;
    v.data.text.chars = chars;
    v.data.text.length = length;
    alia_report(sink, name, v);
}

// Report a symbol (a null-terminated name for a value or a state) to `sink`.
static inline void
alia_report_symbol(
    alia_value_sink const* sink, char const* name, char const* symbol)
{
    alia_value v;
    v.kind = ALIA_VALUE_SYMBOL;
    v.data.text.chars = symbol;
    v.data.text.length = strlen(symbol);
    alia_report(sink, name, v);
}

// Report a structured ID to `sink`.
static inline void
alia_report_id(alia_value_sink const* sink, char const* name, alia_id_view id)
{
    alia_value v;
    v.kind = ALIA_VALUE_ID;
    v.data.id = id;
    alia_report(sink, name, v);
}

// FORMATTING
//
// These format values as plain text, for places that need text (e.g., panic
// messages and logs) and for tools that don't style values themselves. Each
// writes a short description into `buffer` (at most `capacity` bytes,
// including the terminator) and returns the length of the whole description,
// which can be longer than what was written (as with `snprintf`).

// options for formatting values as text
typedef uint32_t alia_format_flags;

// Prefix numbers and pointers in IDs with their types (e.g., `i32 5` or
// `ptr 0x19cc`, rather than `5` or `0x19cc`). IDs of different types are never
// equal, even with the same digits, so this tells them apart.
#define ALIA_FORMAT_ID_TYPES (1u << 0)

// Format `value`. Strings are quoted, with control characters and bytes that
// aren't valid UTF-8 escaped (e.g., `\x0a`), symbols are written as they
// are, and instance IDs are written as `#` and their numbers. Structured IDs
// are formatted as `alia_id_format` formats them.
size_t
alia_value_format(
    alia_value const* value,
    alia_format_flags flags,
    char* buffer,
    size_t capacity);

// Format `id`. Bytes are quoted, as strings are, and pairs are
// parenthesized. A
// custom ID is written as its type's module and name, followed by its own
// value (as its type's `describe` reports it) in parentheses (e.g.,
// `acme / series(4)`). If the type can't describe it, its size is written
// instead, and if the type has no name, its number is (e.g.,
// `<type 9>(16 bytes)`).
size_t
alia_id_format(
    alia_id_view id, alia_format_flags flags, char* buffer, size_t capacity);

ALIA_EXTERN_C_END

#endif // ALIA_ABI_BASE_INTROSPECTION_H
