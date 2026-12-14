#include <alia/abi/base/introspection.h>
#include <alia/abi/base/utf8.h>

#include <algorithm>
#include <cinttypes>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

extern "C" {

alia_module const alia_core_module = {.name = "alia"};

} // extern "C"

namespace {

// a buffer that a description is written into - It counts the length of the
// whole description, even when the buffer is too small to hold it.
struct formatter
{
    char* buffer;
    size_t capacity;
    size_t length;
    alia_format_flags flags;
};

void
append(formatter& f, char const* format, ...)
{
    va_list args;
    va_start(args, format);
    size_t const offset = (std::min)(f.length, f.capacity);
    int const n = std::vsnprintf(
        f.capacity != 0 ? f.buffer + offset : nullptr,
        f.capacity - offset,
        format,
        args);
    va_end(args);
    if (n > 0)
        f.length += static_cast<size_t>(n);
}

// Append `length` bytes of text at `chars` to `f` as a quoted string. Valid
// UTF-8 is written as it is, except for control characters, which are
// escaped byte by byte (e.g., `\x0a`), as are bytes that aren't valid UTF-8.
void
append_quoted(formatter& f, char const* chars, size_t length)
{
    append(f, "\"");
    size_t i = 0;
    while (i != length)
    {
        size_t const start = i;
        uint32_t const codepoint = alia_utf8_decode(chars, length, &i);
        size_t const size = i - start;
        // Malformed text decodes to the replacement character too, so that's
        // only valid if it was spelled out.
        bool const valid
            = codepoint != ALIA_UTF8_REPLACEMENT_CHARACTER
           || (size == 3
               && std::memcmp(chars + start, "\xef\xbf\xbd", 3) == 0);
        bool const control
            = codepoint < 0x20 || (codepoint >= 0x7f && codepoint < 0xa0);
        if (codepoint == '"' || codepoint == '\\')
        {
            append(f, "\\%c", static_cast<char>(codepoint));
        }
        else if (valid && !control)
        {
            append(f, "%.*s", static_cast<int>(size), chars + start);
        }
        else
        {
            for (size_t j = start; j != i; ++j)
                append(f, "\\x%02x", static_cast<unsigned char>(chars[j]));
        }
    }
    append(f, "\"");
}

void
format_id(formatter& f, alia_id_view const& id);

// Append `value` to `f`.
void
format_value(formatter& f, alia_value const& value)
{
    switch (value.kind)
    {
        case ALIA_VALUE_BOOL:
            append(f, value.data.b ? "true" : "false");
            break;
        case ALIA_VALUE_INT:
            append(f, "%" PRId64, value.data.i);
            break;
        case ALIA_VALUE_UINT:
            append(f, "%" PRIu64, value.data.u);
            break;
        case ALIA_VALUE_FLOAT:
            append(f, "%g", value.data.f);
            break;
        case ALIA_VALUE_STRING:
            append_quoted(f, value.data.text.chars, value.data.text.length);
            break;
        case ALIA_VALUE_SYMBOL:
            append(
                f,
                "%.*s",
                static_cast<int>(value.data.text.length),
                value.data.text.chars);
            break;
        case ALIA_VALUE_INSTANCE_ID:
            append(f, "#%" PRIu64, value.data.instance_id);
            break;
        case ALIA_VALUE_ID:
            format_id(f, value.data.id);
            break;
    }
}

// Get the data of `id`, which isn't a pair.
void const*
id_data(alia_id_view const& id)
{
    return (id.size_and_flags & ALIA_ID_EXTERNAL_FLAG)
             ? id.payload.external_data
             : static_cast<void const*>(id.payload.inline_data);
}

// Get the size of the data of `id`.
uint32_t
id_size(alia_id_view const& id)
{
    return id.size_and_flags & ~ALIA_ID_EXTERNAL_FLAG;
}

// Append the prefix for an ID of type `type` to `f`, if `f` wants one.
void
append_type(formatter& f, char const* type)
{
    if (f.flags & ALIA_FORMAT_ID_TYPES)
        append(f, "%s ", type);
}

// what describing a custom ID for `format_custom_id` has produced
struct custom_id_description
{
    formatter* f;
    // whether the ID's own value has been appended
    bool described;
};

// Append a custom ID to `f`, as its type's module and name, followed by its
// value (or its size, if the type can't describe it). A type without a name
// is shown by its number.
void
format_custom_id(formatter& f, alia_id_view const& id)
{
    alia_id_vtable const* const vtable = alia_id_get_vtable(id.type_id);
    uint32_t const size = id_size(id);
    if (vtable && vtable->name)
    {
        if (vtable->module)
            append(f, "%s / ", vtable->module->name);
        append(f, "%s", vtable->name);
    }
    else
    {
        append(f, "<type %" PRIu32 ">", id.type_id);
    }
    append(f, "(");
    custom_id_description description{.f = &f, .described = false};
    if (vtable && vtable->describe)
    {
        // Only the ID's own value is shown. Its details are left out.
        alia_value_sink const sink{
            .report =
                [](void* user_data,
                   char const* name,
                   alia_value const* value) {
                    auto& d = *static_cast<custom_id_description*>(user_data);
                    if (!name && !d.described)
                    {
                        format_value(*d.f, *value);
                        d.described = true;
                    }
                },
            .user_data = &description};
        vtable->describe(id_data(id), size, &sink);
    }
    if (!description.described)
        append(f, "%" PRIu32 " bytes", size);
    append(f, ")");
}

// Append `id` to `f`.
void
format_id(formatter& f, alia_id_view const& id)
{
    switch (id.type_id)
    {
        case ALIA_ID_TYPE_NONE:
            append(f, "none");
            break;
        case ALIA_ID_TYPE_UNIT:
            append(f, "unit");
            break;
        case ALIA_ID_TYPE_I32: {
            int32_t value;
            std::memcpy(&value, id_data(id), sizeof(value));
            append_type(f, "i32");
            append(f, "%" PRId32, value);
            break;
        }
        case ALIA_ID_TYPE_U32: {
            uint32_t value;
            std::memcpy(&value, id_data(id), sizeof(value));
            append_type(f, "u32");
            append(f, "%" PRIu32, value);
            break;
        }
        case ALIA_ID_TYPE_I64: {
            int64_t value;
            std::memcpy(&value, id_data(id), sizeof(value));
            append_type(f, "i64");
            append(f, "%" PRId64, value);
            break;
        }
        case ALIA_ID_TYPE_U64: {
            uint64_t value;
            std::memcpy(&value, id_data(id), sizeof(value));
            append_type(f, "u64");
            append(f, "%" PRIu64, value);
            break;
        }
        case ALIA_ID_TYPE_POINTER: {
            // `%p` is spelled differently on each platform, so the address
            // is printed as a hexadecimal number.
            void const* value;
            std::memcpy(&value, id_data(id), sizeof(value));
            append_type(f, "ptr");
            append(
                f,
                "0x%" PRIxMAX,
                static_cast<uintmax_t>(reinterpret_cast<uintptr_t>(value)));
            break;
        }
        case ALIA_ID_TYPE_BYTES:
            // Bytes are usually text, so they're shown as a string.
            append_quoted(
                f, static_cast<char const*>(id_data(id)), id_size(id));
            break;
        case ALIA_ID_TYPE_PAIR:
            append(f, "(");
            format_id(f, alia_id_pair_left(id));
            append(f, ", ");
            format_id(f, alia_id_pair_right(id));
            append(f, ")");
            break;
        default:
            format_custom_id(f, id);
            break;
    }
}

} // namespace

extern "C" size_t
alia_value_format(
    alia_value const* value,
    alia_format_flags flags,
    char* buffer,
    size_t capacity)
{
    ALIA_ASSERT(value);
    ALIA_ASSERT(buffer || capacity == 0);
    formatter f{
        .buffer = buffer, .capacity = capacity, .length = 0, .flags = flags};
    format_value(f, *value);
    return f.length;
}

extern "C" size_t
alia_id_format(
    alia_id_view id, alia_format_flags flags, char* buffer, size_t capacity)
{
    ALIA_ASSERT(buffer || capacity == 0);
    formatter f{
        .buffer = buffer, .capacity = capacity, .length = 0, .flags = flags};
    format_id(f, id);
    return f.length;
}
