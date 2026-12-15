#include <alia/abi/kernel/text_buffer.h>

#include <alia/abi/base/arena.h>
#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/substrate.h>

#include <cstdio>
#include <cstring>

// The growable flag shares a field with the capacity so that the struct is 16
// bytes on 32-bit platforms. (It's 24 on 64-bit ones either way.)
static_assert(sizeof(alia_text_buffer) == (sizeof(void*) == 8 ? 24 : 16));

namespace {

// largest capacity of a fixed buffer whose text is formatted on the stack
// before it's compared with the buffer's text - Larger buffers use scratch
// memory.
constexpr uint32_t max_stack_capacity = 128;

// size of the stack buffer that text for a growable buffer is first formatted
// into - Longer text is formatted again into a heap buffer that fits it.
constexpr size_t growable_stack_capacity = 256;

alia_general_allocator*
substrate_allocator(alia_kernel_context* ctx)
{
    return alia_substrate_system_allocator(alia_ctx_substrate_system(ctx));
}

// Should writes to `buffer` take effect on this pass?
bool
writable(alia_kernel_context* ctx, alia_text_buffer const* buffer)
{
    return alia_is_refresh_pass(ctx) || !alia_text_buffer_has_text(buffer);
}

bool
text_matches(alia_text_buffer const* buffer, char const* chars, size_t length)
{
    return alia_text_buffer_has_text(buffer) && buffer->length == length
        && std::memcmp(buffer->chars, chars, length) == 0;
}

// Get the size of `buffer`'s storage, in bytes (including the terminator).
uint32_t
capacity_of(alia_text_buffer const* buffer)
{
    return buffer->capacity_and_flags & ALIA_TEXT_BUFFER_CAPACITY_MASK;
}

// Does `buffer` store its text on the heap (and grow to fit it)?
bool
is_growable(alia_text_buffer const* buffer)
{
    return (buffer->capacity_and_flags & ALIA_TEXT_BUFFER_GROWABLE_FLAG) != 0;
}

// Make `chars`, which is `capacity` bytes on the heap, the storage of the
// growable `buffer`.
void
set_heap_storage(alia_text_buffer* buffer, char* chars, size_t capacity)
{
    // The text must be smaller than 2 GB.
    ALIA_ASSERT(capacity <= ALIA_TEXT_BUFFER_CAPACITY_MASK);
    buffer->chars = chars;
    buffer->capacity_and_flags
        = ALIA_TEXT_BUFFER_GROWABLE_FLAG | uint32_t(capacity);
}

// Release the heap storage of the growable `buffer` (if it has any).
void
release_heap(alia_general_allocator* alloc, alia_text_buffer* buffer)
{
    ALIA_ASSERT(is_growable(buffer));
    if (buffer->chars)
    {
        alloc->free(alloc->user_data, buffer->chars, capacity_of(buffer), 1);
        set_heap_storage(buffer, nullptr, 0);
    }
}

// Record that `buffer` has new text.
void
count_new_text(alia_text_buffer* buffer)
{
    buffer->revision = (buffer->revision | 1u) + 2u;
}

void
reset_growable(alia_text_buffer* buffer)
{
    *buffer = alia_text_buffer{};
    buffer->capacity_and_flags = ALIA_TEXT_BUFFER_GROWABLE_FLAG;
}

bool
growable_cleanup(
    alia_substrate_system* system,
    void* ptr,
    alia_substrate_field_flags_t bits)
{
    auto* buffer = static_cast<alia_text_buffer*>(ptr);
    release_heap(alia_substrate_system_allocator(system), buffer);
    // The text can always be written again, so it's dropped on every cleanup.
    // Short of destruction, dropping it counts as a change, since the revision
    // never goes back.
    if (!(bits & ALIA_SUBSTRATE_LIFETIME_BLOCK))
    {
        uint32_t const revision = buffer->revision;
        reset_growable(buffer);
        buffer->revision = (revision & ~1u) + 2u;
    }
    return false;
}

// Store the `length` bytes at `chars` as the text of `buffer` (if they differ
// from its current text).
void
store(
    alia_kernel_context* ctx,
    alia_text_buffer* buffer,
    char const* chars,
    size_t length)
{
    // Text that doesn't fit in a fixed buffer is truncated before it's
    // compared, so that the same text compares as unchanged.
    bool const growable = is_growable(buffer);
    uint32_t const capacity = capacity_of(buffer);
    if (!growable && length >= capacity)
    {
        // The text must fit in the buffer.
        ALIA_ASSERT(length < capacity);
        length = capacity - 1;
    }
    if (text_matches(buffer, chars, length))
        return;
    if (growable && length + 1 > capacity)
    {
        alia_general_allocator* const alloc = substrate_allocator(ctx);
        release_heap(alloc, buffer);
        char* const chars = static_cast<char*>(
            alloc->alloc(alloc->user_data, length + 1, 1));
        ALIA_ASSERT(chars);
        set_heap_storage(buffer, chars, length + 1);
    }
    std::memcpy(buffer->chars, chars, length);
    buffer->chars[length] = '\0';
    buffer->length = uint32_t(length);
    count_new_text(buffer);
}

void
vprintf_fixed(
    alia_kernel_context* ctx,
    alia_text_buffer* buffer,
    char const* format,
    va_list args)
{
    uint32_t const capacity = capacity_of(buffer);
    char stack_chars[max_stack_capacity];
    char* chars = stack_chars;
    if (capacity > max_stack_capacity)
    {
        alia_bump_allocator* const scratch = alia_ctx_scratch(ctx);
        ALIA_ASSERT(alia_bump_allocator_is_bound(scratch));
        chars = static_cast<char*>(alia_arena_ptr(
            scratch,
            alia_arena_alloc(scratch, alia_min_aligned_size(capacity))));
    }
    int const result = std::vsnprintf(chars, capacity, format, args);
    ALIA_ASSERT(result >= 0);
    // The text must fit in the buffer.
    ALIA_ASSERT(result < 0 || uint32_t(result) < capacity);
    size_t const length = result < 0                ? 0
                        : size_t(result) < capacity ? size_t(result)
                                                    : capacity - 1;
    store(ctx, buffer, chars, length);
}

void
vprintf_growable(
    alia_kernel_context* ctx,
    alia_text_buffer* buffer,
    char const* format,
    va_list args)
{
    char stack_chars[growable_stack_capacity];
    va_list first_args;
    va_copy(first_args, args);
    int const result = std::vsnprintf(
        stack_chars, growable_stack_capacity, format, first_args);
    va_end(first_args);
    ALIA_ASSERT(result >= 0);
    size_t const length = result < 0 ? 0 : size_t(result);
    if (length < growable_stack_capacity)
    {
        store(ctx, buffer, stack_chars, length);
        return;
    }

    // The text doesn't fit on the stack, so it's formatted again into a heap
    // buffer that fits it, which becomes the buffer's storage if the text
    // changed.
    alia_general_allocator* const alloc = substrate_allocator(ctx);
    char* const chars
        = static_cast<char*>(alloc->alloc(alloc->user_data, length + 1, 1));
    ALIA_ASSERT(chars);
    std::vsnprintf(chars, length + 1, format, args);
    if (text_matches(buffer, chars, length))
    {
        alloc->free(alloc->user_data, chars, length + 1, 1);
        return;
    }
    release_heap(alloc, buffer);
    set_heap_storage(buffer, chars, length + 1);
    buffer->length = uint32_t(length);
    count_new_text(buffer);
}

// what the substrate fields that hold text buffers are for (for inspection)
constexpr char const* text_buffer_doc
    = "keeps text, so that its revision only changes when the text does";

// Report the text that a text buffer holds, and the parts of its revision.
void
describe_text_buffer(void const* field, alia_value_sink const* sink)
{
    auto const* buffer = static_cast<alia_text_buffer const*>(field);
    alia_report_string(
        sink, nullptr, buffer->chars ? buffer->chars : "", buffer->length);
    alia_report_uint(sink, "revision", buffer->revision >> 1);
    alia_report_bool(sink, "valid", alia_text_buffer_has_text(buffer));
}

} // namespace

extern "C" {

void
alia_text_buffer_init(alia_text_buffer* buffer, char* chars, uint32_t capacity)
{
    ALIA_ASSERT(buffer && chars && capacity != 0);
    // The capacity must be smaller than 2 GB.
    ALIA_ASSERT(capacity <= ALIA_TEXT_BUFFER_CAPACITY_MASK);
    *buffer = alia_text_buffer{};
    buffer->chars = chars;
    buffer->capacity_and_flags = capacity;
    chars[0] = '\0';
}

alia_text_buffer*
alia_use_text_buffer(alia_kernel_context* ctx, uint32_t capacity)
{
    ALIA_ASSERT(ctx && capacity != 0);
    // The buffer is a cache with the block lifetime, since its revision never
    // goes back (as a consumer may have seen it). Its text is in its own
    // storage, so it keeps it until the block is destroyed.
    static constexpr alia_substrate_field_type field_type = {
        .alignment = alignof(alia_text_buffer),
        .size = ALIA_SUBSTRATE_VARIABLE_SIZE,
        .cleanup = nullptr,
        .module = &alia_core_module,
        .name = "text_buffer",
        .describe = describe_text_buffer,
        .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_CACHE,
        .doc = text_buffer_doc};
    alia_substrate_field_use const use = alia_substrate_use_sized_inline(
        ctx,
        &field_type,
        sizeof(alia_text_buffer) + capacity,
        ALIA_SITE(nullptr));
    auto* const buffer = static_cast<alia_text_buffer*>(use.ptr);
    char* const chars = reinterpret_cast<char*>(buffer + 1);
    if (alia_substrate_field_is_new(use))
        alia_text_buffer_init(buffer, chars, capacity);
    // The capacity must be the same on every pass through the call site.
    ALIA_ASSERT(
        buffer->capacity_and_flags == capacity && buffer->chars == chars);
    return buffer;
}

alia_text_buffer*
alia_use_growable_text_buffer(alia_kernel_context* ctx)
{
    ALIA_ASSERT(ctx);
    // The buffer is a cache with the block lifetime, since its revision never
    // goes back (as a consumer may have seen it). Its cleanup drops its text
    // (which is on the heap) when its block's caches are cleared or the block
    // is deactivated.
    static constexpr alia_substrate_field_type alia_text_buffer_field = {
        .alignment = alignof(alia_text_buffer),
        .size = sizeof(alia_text_buffer),
        .cleanup = growable_cleanup,
        .module = &alia_core_module,
        .name = "text_buffer",
        .describe = describe_text_buffer,
        .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_CACHE_CLEARED
               | ALIA_SUBSTRATE_DEACTIVATED | ALIA_SUBSTRATE_ROLE_CACHE,
        .doc = text_buffer_doc};
    alia_substrate_field_use const use = alia_substrate_use_inline(
        ctx, &alia_text_buffer_field, ALIA_SITE(nullptr));
    auto* const buffer = static_cast<alia_text_buffer*>(use.ptr);
    if (alia_substrate_field_is_new(use))
        reset_growable(buffer);
    return buffer;
}

void
alia_text_buffer_vprintf(
    alia_kernel_context* ctx,
    alia_text_buffer* buffer,
    char const* format,
    va_list args)
{
    ALIA_ASSERT(ctx && buffer && format);
    if (!writable(ctx, buffer))
        return;
    if (is_growable(buffer))
        vprintf_growable(ctx, buffer, format, args);
    else
        vprintf_fixed(ctx, buffer, format, args);
}

void
alia_text_buffer_printf(
    alia_kernel_context* ctx,
    alia_text_buffer* buffer,
    char const* format,
    ...)
{
    va_list args;
    va_start(args, format);
    alia_text_buffer_vprintf(ctx, buffer, format, args);
    va_end(args);
}

void
alia_text_buffer_assign(
    alia_kernel_context* ctx,
    alia_text_buffer* buffer,
    char const* chars,
    size_t length)
{
    ALIA_ASSERT(ctx && buffer && (chars || length == 0));
    if (!writable(ctx, buffer))
        return;
    store(ctx, buffer, chars ? chars : "", length);
}

alia_text_input_signal
alia_vsnprintf(
    alia_kernel_context* ctx,
    uint32_t capacity,
    char const* format,
    va_list args)
{
    ALIA_BEGIN_CORE_COMPONENT(ctx, "snprintf");
    alia_text_buffer* const buffer = alia_use_text_buffer(ctx, capacity);
    ALIA_END_CORE_COMPONENT(ctx);
    alia_text_buffer_vprintf(ctx, buffer, format, args);
    return alia_text_buffer_signal(buffer);
}

alia_text_input_signal
alia_snprintf(
    alia_kernel_context* ctx, uint32_t capacity, char const* format, ...)
{
    va_list args;
    va_start(args, format);
    alia_text_input_signal const text
        = alia_vsnprintf(ctx, capacity, format, args);
    va_end(args);
    return text;
}

alia_text_input_signal
alia_vsprintf(alia_kernel_context* ctx, char const* format, va_list args)
{
    ALIA_BEGIN_CORE_COMPONENT(ctx, "sprintf");
    alia_text_buffer* const buffer = alia_use_growable_text_buffer(ctx);
    ALIA_END_CORE_COMPONENT(ctx);
    alia_text_buffer_vprintf(ctx, buffer, format, args);
    return alia_text_buffer_signal(buffer);
}

alia_text_input_signal
alia_sprintf(alia_kernel_context* ctx, char const* format, ...)
{
    va_list args;
    va_start(args, format);
    alia_text_input_signal const text = alia_vsprintf(ctx, format, args);
    va_end(args);
    return text;
}

} // extern "C"
