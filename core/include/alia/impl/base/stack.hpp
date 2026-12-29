#pragma once

#include <alia/abi/base/stack.h>
#include <alia/abi/kernel/context.h>

#include <alia/impl/base/prelude.hpp>

#include <type_traits>

namespace alia {

// size of the area at the start of each stack entry that holds its header
// (which matches `alia_stack_push`)
constexpr uint32_t stack_header_area
    = uint32_t(ALIA_MIN_ALIGNED_SIZE(sizeof(alia_stack_entry_header)));

// Push a `T` onto the context's stack and return it. This does what
// `alia_stack_push` and `alia_stack_push_aligned` do, but it handles the
// common case inline (where the type needs no more than `ALIA_MIN_ALIGN`
// and the stack has room).
template<typename T>
T&
stack_push(alia_kernel_context* ctx)
{
    static_assert(
        std::is_trivially_destructible_v<T>,
        "T must be trivially destructible");
    static_assert(std::is_standard_layout_v<T>, "T must be standard layout");
    alia_stack* s = ctx->stack;
    void* ptr;
    if constexpr (alignof(T) <= ALIA_MIN_ALIGN)
    {
        // The payload directly follows the header, and the entry is padded
        // to `ALIA_MIN_ALIGN`.
        constexpr uint32_t entry_size
            = stack_header_area + uint32_t(ALIA_MIN_ALIGNED_SIZE(sizeof(T)));
        static_assert(entry_size <= ALIA_STACK_MAX_ENTRY_SIZE);
        size_t const start = s->top;
        size_t const end = start + entry_size;
        if (end <= s->capacity)
        {
            auto* h
                = reinterpret_cast<alia_stack_entry_header*>(s->base + start);
            h->prev_entry_size = s->top_entry_size;
            h->payload_offset = uint16_t(stack_header_area);
            h->payload_size = uint16_t(sizeof(T));
            h->reserved = 0;
            h->vtable = nullptr;
            s->top = end;
            s->top_entry_size = uint16_t(entry_size);
            if (end > s->chunk_peak)
                s->chunk_peak = end;
            ptr = s->base + start + stack_header_area;
        }
        else if constexpr (alignof(T) == ALIA_MIN_ALIGN)
        {
            ptr = alia_stack_push(s, uint16_t(sizeof(T)), nullptr);
        }
        else
        {
            ptr = alia_stack_push_aligned(
                s, uint16_t(sizeof(T)), uint16_t(alignof(T)), nullptr);
        }
    }
    else
    {
        ptr = alia_stack_push_aligned(
            s, uint16_t(sizeof(T)), uint16_t(alignof(T)), nullptr);
    }
    return *(new (ptr) T);
}

// Pop the `T` on top of the context's stack and return it. (It stays valid
// until the next push.) This does what `alia_stack_peek_payload` and
// `alia_stack_pop` do, inline.
template<typename T>
T&
stack_pop(alia_kernel_context* ctx)
{
    alia_stack* s = ctx->stack;
    ALIA_ASSERT(s->top_entry_size != 0);
    uint8_t* entry = s->base + (s->top - s->top_entry_size);
    auto const* h = reinterpret_cast<alia_stack_entry_header const*>(entry);
    T* ptr;
    if constexpr (alignof(T) <= ALIA_MIN_ALIGN)
        ptr = reinterpret_cast<T*>(entry + stack_header_area);
    else
        ptr = reinterpret_cast<T*>(entry + h->payload_offset);
    ALIA_ASSERT(h->payload_size == sizeof(T));
    uint16_t const prev_entry_size = h->prev_entry_size;
    s->top -= s->top_entry_size;
    s->top_entry_size = prev_entry_size;
    if (prev_entry_size == 0)
        alia_stack_leave_empty_chunk(s);
    return *ptr;
}

} // namespace alia
