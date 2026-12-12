#ifndef ALIA_ABI_KERNEL_TEXT_BUFFER_H
#define ALIA_ABI_KERNEL_TEXT_BUFFER_H

#include <alia/abi/kernel/context.h>
#include <alia/abi/kernel/signal.h>
#include <alia/abi/prelude.h>

#include <stdarg.h>

ALIA_EXTERN_C_BEGIN

// This file defines text buffers, which hold text that a call site produces
// (e.g., by formatting it) and hand it to consumers as text input signals.
//
// A text buffer is used from the substrate, so its contents persist across
// passes. Writes only take effect on refresh passes (or while the buffer has
// no text yet), since text is measured and laid out on refresh passes and
// must not change until the next one. On other passes, the buffer keeps the
// text from the last refresh, so writing is a no-op.
//
// A write only takes a new revision if it changes the buffer's bytes (or if
// the buffer had no text). A buffer's revision counts its own changes, so its
// value ID is only unique for the consumers below it in the component tree
// (see "Value IDs" in docs/design/ids_and_routing.md). Whatever chooses
// between buffers must tag the choice, and text that leaves the tree (e.g.,
// for a cache that's shared between call sites) needs an ID with a wider
// scope.
//
// Using the buffer is the only part that must happen at a stable point in the
// component's control flow. What's written to it can be decided by ordinary
// conditionals, e.g.:
//
//     alia_text_buffer* text = alia_use_text_buffer(ctx, 16);
//     if (has_value)
//         alia_text_buffer_printf(ctx, text, "%d", value);
//     else
//         alia_text_buffer_printf(ctx, text, "--");
//     alia_text(ctx, flags, alia_text_buffer_signal(text), NULL);
//
// Note that if no write happens on a refresh pass, the buffer keeps its text.
// A call site that only writes when its own inputs change must still write
// while the buffer has no text (see `alia_text_buffer_has_text`), since a
// growable buffer drops its text when its caches are cleared.
//
// LIFETIMES
//
// - A buffer from `alia_use_text_buffer` or `alia_use_growable_text_buffer`
//   lives as long as its substrate block, and it's the same buffer on every
//   pass.
// - The text of a fixed buffer lives with the buffer.
// - The text of a growable buffer (and any signal taken from it) is only
//   valid until the buffer's next write, which may move it, or until its
//   caches are cleared or it's deactivated. On discovery passes, it's only
//   valid until the end of its block.
// - The text written to a buffer must not come from the same buffer.

// flag in `alia_text_buffer::capacity_and_flags` for a growable buffer - This
// means that `chars` is a heap buffer that grows to fit the text (rather than
// storage of a fixed size).
#define ALIA_TEXT_BUFFER_GROWABLE_FLAG 0x80000000u

// mask for the capacity in `alia_text_buffer::capacity_and_flags`
#define ALIA_TEXT_BUFFER_CAPACITY_MASK 0x7fffffffu

// `alia_text_buffer` holds the text that a call site produces, along with its
// revision.
typedef struct alia_text_buffer
{
    // revision of the text - Its low bit says whether the buffer has text,
    // and the rest counts the buffer's changes. It never goes back (even when
    // the text is dropped), since a consumer may have seen the old revision.
    uint32_t revision;
    // the text (which is always null-terminated), or NULL if a growable
    // buffer has no storage yet
    char* chars;
    // length of the text, in bytes (not including the terminator)
    uint32_t length;
    // size of `chars`, in bytes (including the terminator), in the low bits,
    // and `ALIA_TEXT_BUFFER_GROWABLE_FLAG` - Sharing the field keeps the
    // struct at 16 bytes on 32-bit platforms, and it limits the capacity to
    // 2 GB.
    uint32_t capacity_and_flags;
} alia_text_buffer;

// FIXED BUFFERS
//
// A fixed buffer holds at most `capacity - 1` bytes of text. Writes that don't
// fit are truncated (and assert in debug builds, since truncated text is
// almost always a mistake). The capacity must be the same on every pass
// through the call site.

// Use a fixed text buffer from the current substrate block.
alia_text_buffer*
alia_use_text_buffer(alia_kernel_context* ctx, uint32_t capacity);

// Initialize `buffer` as a fixed buffer that stores its text in `chars`, which
// must be at least `capacity` bytes. This is for code that keeps a buffer
// inside its own substrate memory (rather than using one with
// `alia_use_text_buffer`).
void
alia_text_buffer_init(
    alia_text_buffer* buffer, char* chars, uint32_t capacity);

// GROWABLE BUFFERS
//
// A growable buffer stores its text on the heap and grows to fit it. This is
// for text with no natural bound (e.g., text that comes from the user). Its
// storage is released (and its text dropped) when its substrate block's caches
// are cleared or it's deactivated.

// Use a growable text buffer from the current substrate block.
alia_text_buffer*
alia_use_growable_text_buffer(alia_kernel_context* ctx);

// WRITING

// Format text according to `format` (as `snprintf` does) and write it to
// `buffer`.
void
alia_text_buffer_printf(
    alia_kernel_context* ctx,
    alia_text_buffer* buffer,
    char const* format,
    ...);

// Format text according to `format` (as `vsnprintf` does) and write it to
// `buffer`.
void
alia_text_buffer_vprintf(
    alia_kernel_context* ctx,
    alia_text_buffer* buffer,
    char const* format,
    va_list args);

// Write the `length` bytes at `chars` to `buffer`. This is also the way for
// bindings that can't call C varargs to write text (formatted in their own
// language).
void
alia_text_buffer_assign(
    alia_kernel_context* ctx,
    alia_text_buffer* buffer,
    char const* chars,
    size_t length);

// READING

// Does `buffer` have text?
static inline bool
alia_text_buffer_has_text(alia_text_buffer const* buffer)
{
    return (buffer->revision & 1u) != 0;
}

// Get the text in `buffer` as a text input signal.
static inline alia_text_input_signal
alia_text_buffer_signal(alia_text_buffer const* buffer)
{
    return alia_text_input_signal_make(
        buffer->chars ? buffer->chars : "",
        buffer->length,
        alia_id_view_make_u32(buffer->revision));
}

// ONE-CALL FORMS

// Use a fixed text buffer of `capacity` bytes, format text into it according
// to `format` (as `snprintf` does) and return it as a text input signal.
alia_text_input_signal
alia_snprintf(
    alia_kernel_context* ctx, uint32_t capacity, char const* format, ...);

// Use a fixed text buffer of `capacity` bytes, format text into it according
// to `format` (as `vsnprintf` does) and return it as a text input signal.
alia_text_input_signal
alia_vsnprintf(
    alia_kernel_context* ctx,
    uint32_t capacity,
    char const* format,
    va_list args);

// Use a growable text buffer, format text into it according to `format` (as
// `snprintf` does) and return it as a text input signal.
alia_text_input_signal
alia_sprintf(alia_kernel_context* ctx, char const* format, ...);

// Use a growable text buffer, format text into it according to `format` (as
// `vsnprintf` does) and return it as a text input signal.
alia_text_input_signal
alia_vsprintf(alia_kernel_context* ctx, char const* format, va_list args);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_KERNEL_TEXT_BUFFER_H */
