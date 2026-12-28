#include <alia/abi/base/growable_buffer.h>

#include <alia/abi/panic.h>

namespace {

void
panic_buffer(void)
{
    alia_panic_info info = {
        .reason = ALIA_PANIC_OUT_OF_MEMORY,
        .subsystem = "memory",
        .msg = "growable buffer exceeded its capacity",
    };
    alia_panic_now(&info);
}

} // namespace

extern "C" {

void
alia_growable_buffer_handle_out_of_memory(
    alia_growable_buffer* buffer, size_t bytes_requested)
{
    if (!buffer->grow.fn)
        panic_buffer();

    ALIA_ASSERT(bytes_requested > buffer->capacity - buffer->size);
    size_t const size = buffer->size;
    buffer->grow.fn(buffer->grow.user_data, buffer, bytes_requested);
    // A callback that breaks its contract would let the buffer be overrun, so
    // this is checked in every build.
    if (buffer->size != size || buffer->capacity < size
        || bytes_requested > buffer->capacity - size)
    {
        panic_buffer();
    }
}

} // extern "C"
