#include <alia/abi/base/stack.h>

#include <alia/abi/panic.h>
#include <alia/base/stack.h>
#include <alia/impl/base/arena.hpp>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <new>

// TODO: Split out into utility files.

static inline bool
alia_is_pow2_u32(uint32_t x)
{
    return x && ((x & (x - 1u)) == 0u);
}

static inline uintptr_t
alia_align_up_uintptr(uintptr_t v, uint32_t align)
{
    ALIA_ASSERT(alia_is_pow2_u32(align));
    uintptr_t mask = uintptr_t(align - 1u);
    return (v + mask) & ~mask;
}

static inline uint32_t
alia_align_up_u32(uint32_t v, uint32_t align)
{
    ALIA_ASSERT(alia_is_pow2_u32(align));
    uint32_t mask = align - 1u;
    return (v + mask) & ~mask;
}

// Reserve exactly ALIA_MIN_ALIGN bytes at the start of each entry for the
// header area.
static constexpr uint32_t ALIA_STACK_HEADER_AREA
    = uint32_t(alia::align_up(sizeof(alia_stack_entry_header)));

// Largest entry size that fits in 16 bits and is a multiple of ALIA_MIN_ALIGN.
static constexpr uint32_t ALIA_STACK_MAX_ENTRY_SIZE_U32
    = (0xFFFFu & ~(uint32_t(ALIA_MIN_ALIGN) - 1u));

static_assert(
    (ALIA_STACK_HEADER_AREA % ALIA_MIN_ALIGN) == 0,
    "header area must be min-aligned");

static inline alia_stack_entry_header*
alia_stack_header_at(uint8_t* entry_start)
{
    return reinterpret_cast<alia_stack_entry_header*>(entry_start);
}

static inline alia_stack_entry_header const*
alia_stack_header_at(uint8_t const* entry_start)
{
    return reinterpret_cast<alia_stack_entry_header const*>(entry_start);
}

// `stack_link` is what's stored at the start of every chunk but the first one
// (before its first entry). It says where the stack was when it switched to
// this chunk. That isn't always in the previous chunk, since a big entry can
// skip chunks that are too small for it.
struct stack_link
{
    alia_memory_chunk* chunk;
    size_t top;
    uint16_t top_entry_size;
};

static constexpr size_t STACK_LINK_AREA = alia::align_up(sizeof(stack_link));

static void
panic_stack(char const* msg)
{
    alia_panic_info info = {
        .reason = ALIA_PANIC_OUT_OF_MEMORY,
        .subsystem = "memory",
        .msg = msg,
    };
    alia_panic_now(&info);
}

// Switch to another position (which can be in the same chunk).
static void
stack_jump(
    alia_stack* s,
    alia_memory_chunk* chunk,
    size_t top,
    uint16_t top_entry_size)
{
    if (chunk != s->chunk)
    {
        s->previous_peak = alia_stack_peak(s);
        s->chunk = chunk;
        s->base = chunk->base;
        s->capacity = chunk->capacity;
        s->chunk_peak = top;
    }
    s->top = top;
    s->top_entry_size = top_entry_size;
}

// Make room for an entry that doesn't fit in the current chunk.
// `max_entry_size` is how much it needs at most, wherever it ends up.
static void
stack_reserve(alia_stack* s, size_t max_entry_size)
{
    if (!s->grow.fn)
        panic_stack("stack exceeded its buffer");

    // If this switches to another chunk, that also has to fit the link.
    size_t const bytes_requested = STACK_LINK_AREA + max_entry_size;
    alia_memory_chunk* const chunk
        = s->grow.fn(s->grow.user_data, s->chunk, s->top, bytes_requested);
    size_t const start = chunk == s->chunk ? s->top : 0;
    // A callback that breaks its contract would let the stack overrun its
    // chunk, so this is checked in every build.
    if (start > chunk->capacity || bytes_requested > chunk->capacity - start)
        panic_stack("stack grow callback returned too little");

    if (chunk == s->chunk)
    {
        s->capacity = chunk->capacity;
        return;
    }
    new (chunk->base) stack_link{
        .chunk = s->chunk, .top = s->top, .top_entry_size = s->top_entry_size};
    stack_jump(s, chunk, STACK_LINK_AREA, 0);
}

static inline uint8_t*
alia_stack_top_entry_start(alia_stack const* s)
{
    ALIA_ASSERT(s->top_entry_size != 0);
    ALIA_ASSERT(s->top >= s->top_entry_size);
    return s->base + (s->top - s->top_entry_size);
}

// API IMPLEMENTATION

extern "C" {
void
alia_stack_reset(alia_stack* s)
{
    ALIA_ASSERT(s);
    alia_memory_chunk* first = s->chunk;
    while (first && first->previous)
        first = first->previous;
    stack_jump(s, first, 0, 0);
}

void*
alia_stack_push(
    alia_stack* s, uint16_t payload_size, alia_stack_vtable const* vt)
{
    // In this path, `payload_size` must be a multiple of `ALIA_MIN_ALIGN`.
    ALIA_ASSERT((payload_size % ALIA_MIN_ALIGN) == 0);
    return alia_stack_push_aligned(s, payload_size, ALIA_MIN_ALIGN, vt);
}

void*
alia_stack_push_aligned(
    alia_stack* s,
    uint16_t payload_size,
    uint16_t payload_align,
    alia_stack_vtable const* vt)
{
    ALIA_ASSERT(s);
    ALIA_ASSERT(s->base);

    // Validate alignment constraints.
    ALIA_ASSERT(payload_align != 0);
    ALIA_ASSERT(alia_is_pow2_u32(payload_align));
    ALIA_ASSERT(payload_align <= ALIA_MAX_ALIGN);

    // Validate payload size constraint.
    ALIA_ASSERT(
        payload_size
        <= 0xFFFFu - ALIA_STACK_HEADER_AREA - ALIA_MIN_ALIGN - ALIA_MAX_ALIGN);

    // Get the offset of the payload within an entry that starts at the current
    // top. This depends on where that is, since the payload has to be aligned.
    auto const get_payload_offset = [&]() -> uint32_t {
        uintptr_t const header_end = reinterpret_cast<uintptr_t>(s->base)
                                   + s->top + ALIA_STACK_HEADER_AREA;
        return ALIA_STACK_HEADER_AREA
             + uint32_t(
                   alia_align_up_uintptr(header_end, payload_align)
                   - header_end);
    };
    uint32_t const payload_area
        = alia_align_up_u32(payload_size, uint32_t(ALIA_MIN_ALIGN));

    // The entry starts at the current top (which is always aligned to
    // `ALIA_MIN_ALIGN`).
    ALIA_ASSERT((s->top % ALIA_MIN_ALIGN) == 0);
    uint32_t payload_offset = get_payload_offset();
    if (payload_offset + payload_area > s->capacity - s->top)
    {
        // This can switch to another chunk, where the padding is different.
        stack_reserve(
            s, ALIA_STACK_HEADER_AREA + payload_align + payload_area);
        payload_offset = get_payload_offset();
    }
    uint32_t const entry_size = payload_offset + payload_area;

    // Enforce 16-bit entry size and alignment.
    ALIA_ASSERT((entry_size % ALIA_MIN_ALIGN) == 0);
    ALIA_ASSERT(entry_size <= ALIA_STACK_MAX_ENTRY_SIZE_U32);

    // Write header.
    uint8_t* const entry_start = s->base + s->top;
    alia_stack_entry_header* h = alia_stack_header_at(entry_start);
    h->prev_entry_size = s->top_entry_size;
    h->payload_offset = uint16_t(payload_offset);
    h->payload_size = payload_size;
    h->reserved = 0;
    h->vtable = vt;

    // Advance stack state.
    s->top += entry_size;
    s->top_entry_size = uint16_t(entry_size);
    if (s->top > s->chunk_peak)
        s->chunk_peak = s->top;

    return entry_start + payload_offset;
}

alia_stack_entry_header const*
alia_stack_peek_header(alia_stack const* s)
{
    ALIA_ASSERT(s);
    if (s->top_entry_size == 0)
        return nullptr;

    uint8_t const* entry_start = alia_stack_top_entry_start(s);
    return alia_stack_header_at(entry_start);
}

void*
alia_stack_peek_payload(alia_stack const* s)
{
    alia_stack_entry_header const* h = alia_stack_peek_header(s);
    if (!h)
        return nullptr;

    uint8_t* entry_start = alia_stack_top_entry_start(s);
    return entry_start + h->payload_offset;
}

void
alia_stack_pop(alia_stack* s)
{
    ALIA_ASSERT(s);

    if (s->top_entry_size == 0)
        return; // Or assert, depending on your preference.

    // Locate current top entry start and read prev size before mutating.
    uint8_t* entry_start = alia_stack_top_entry_start(s);
    alia_stack_entry_header const* h = alia_stack_header_at(entry_start);

    uint16_t cur_size = s->top_entry_size;
    uint16_t prev_size = h->prev_entry_size;

    // Sanity checks.
    ALIA_ASSERT(cur_size != 0);
    ALIA_ASSERT((cur_size % ALIA_MIN_ALIGN) == 0);

    // Pop.
    s->top -= cur_size;
    s->top_entry_size = prev_size;
    if (prev_size == 0)
        alia_stack_leave_empty_chunk(s);
}

void
alia_stack_leave_empty_chunk(alia_stack* s)
{
    ALIA_ASSERT(s->top_entry_size == 0);
    // Only the first chunk doesn't start with a link.
    if (s->top == 0)
        return;
    ALIA_ASSERT(s->top == STACK_LINK_AREA);
    stack_link const link = *reinterpret_cast<stack_link const*>(s->base);
    stack_jump(s, link.chunk, link.top, link.top_entry_size);
}

} // extern "C"
