#include <alia/base/memory.h>

#include <alia/abi/panic.h>
#include <alia/base/poisoning.h>
#include <alia/impl/base/prelude.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#if defined(_MSC_VER)
#include <malloc.h>
#endif
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace alia;

namespace {

// the ops that `alia_memory_set_default_ops` set, if any
alia_memory_ops default_ops = {};

// whether anything has asked for the default ops - This is only for catching
// calls to `alia_memory_set_default_ops` that come too late.
std::atomic<bool> default_ops_used{false};

enum alia_memory_backing
{
    ALIA_MEMORY_BACKING_NONE = 0,
    ALIA_MEMORY_BACKING_VM,
    ALIA_MEMORY_BACKING_HEAP,
    ALIA_MEMORY_BACKING_CALLER,
};

size_t
align_up_size(size_t value, size_t align)
{
    if (align <= 1)
        return value;
    return (value + align - 1u) & ~(align - 1u);
}

void
panic_memory(alia_panic_reason reason, char const* msg)
{
    alia_panic_info info
        = {.reason = reason, .subsystem = "memory", .msg = msg};
    alia_panic_now(&info);
}

// Recover the system from a slot. `pools` is an embedded array and `id` is
// the slot index, so this is the inverse of `&system->pools[id]`.
alia_memory_system*
system_from_pool(alia_memory_pool* pool)
{
    return reinterpret_cast<alia_memory_system*>(
        reinterpret_cast<char*>(pool - pool->id)
        - offsetof(alia_memory_system, pools));
}

void
call_exhausted(alia_memory_pool* pool, size_t needed)
{
    alia_memory_system* system = system_from_pool(pool);
    if (system->on_exhausted)
        system->on_exhausted(system->exhausted_user, pool->id, needed);
    char message[128];
    std::snprintf(
        message,
        sizeof(message),
        "The pool \"%s\" is exhausted. (It needed %zu bytes, and its cap is "
        "%zu.)",
        pool->name,
        needed,
        pool->cap);
    panic_memory(ALIA_PANIC_OUT_OF_MEMORY, message);
}

alia_memory_pool*
pool_at(alia_memory_system* memory, alia_memory_pool_id id)
{
    ALIA_ASSERT(memory);
    ALIA_ASSERT(id < ALIA_MEMORY_POOL_SLOT_COUNT);
    return &memory->pools[id];
}

alia_memory_pool*
pool_registered(alia_memory_system* memory, alia_memory_pool_id id)
{
    alia_memory_pool* pool = pool_at(memory, id);
    ALIA_ASSERT(pool->registered);
    return pool;
}

// Is the memory in `pool` only meaningful while the pool is open? (Other pools
// are closed and then read, or opened in order to be read.)
bool
is_pass_local(alia_memory_pool const* pool)
{
    return (pool->flags & ALIA_MEMORY_PASS_LOCAL) != 0;
}

// Can `pool` add chunks when it can't grow in place?
bool
can_add_chunks(alia_memory_pool const* pool)
{
    return pool->kind == ALIA_MEMORY_POOL_ARENA
        && (pool->flags & ALIA_MEMORY_ONE_CHUNK) == 0;
}

// Pass-local memory is poisoned while its pool is closed, so that sanitizers
// catch anything that uses it after its pass.

void
poison_pool(alia_memory_pool* pool)
{
    for (alia_memory_chunk* chunk = &pool->cursor.first; chunk;
         chunk = chunk->next)
    {
        poison_memory(chunk->base, chunk->capacity);
    }
}

void
unpoison_pool(alia_memory_pool* pool)
{
    for (alia_memory_chunk* chunk = &pool->cursor.first; chunk;
         chunk = chunk->next)
    {
        unpoison_memory(chunk->base, chunk->capacity);
    }
}

void
note_open(alia_memory_pool* pool)
{
    ALIA_ASSERT(pool->cursor.open_count < UINT8_MAX);
    // If a buffer moved, another cursor would still have the old block.
    ALIA_ASSERT(
        pool->cursor.open_count == 0 || pool->kind != ALIA_MEMORY_POOL_BUFFER);
    if (pool->cursor.open_count == 0 && is_pass_local(pool))
        unpoison_pool(pool);
    ++pool->cursor.open_count;
}

void
note_close(alia_memory_pool* pool)
{
    ALIA_ASSERT(pool->cursor.open_count > 0);
    --pool->cursor.open_count;
    if (pool->cursor.open_count == 0 && is_pass_local(pool))
        poison_pool(pool);
}

size_t
commit_quantum(alia_memory_system const* memory)
{
    size_t page = ALIA_MEMORY_COMMIT_CHUNK;
    if (memory->ops.vm && memory->ops.vm->page_size > page)
        page = memory->ops.vm->page_size;
    return page;
}

size_t
default_cap(alia_memory_pool const* pool, alia_memory_ops const* ops)
{
    if (pool->kind == ALIA_MEMORY_POOL_GENERAL)
        return ALIA_MEMORY_DEFAULT_GENERAL_CAP;
    if (pool->kind == ALIA_MEMORY_POOL_STACK
        || (pool->kind == ALIA_MEMORY_POOL_ARENA && ops->vm == nullptr
            && !can_add_chunks(pool)))
    {
        return ALIA_MEMORY_DEFAULT_HEAP_CAP;
    }
    return ALIA_MEMORY_DEFAULT_GROWABLE_CAP;
}

// size of the `alia_memory_chunk` at the end of the block of every chunk but
// the first
constexpr size_t CHUNK_HEADER_SIZE
    = ALIA_MIN_ALIGNED_SIZE(sizeof(alia_memory_chunk));

// Get the smallest size for a heap block of `pool` that's a power of two and
// at least `size` (or the pool's cap, if that's smaller).
size_t
round_up_block_size(alia_memory_pool const* pool, size_t size)
{
    size_t rounded = ALIA_MEMORY_FIRST_BLOCK_SIZE;
    while (rounded < size && rounded < pool->cap)
        rounded *= 2;
    return rounded < pool->cap ? rounded : pool->cap;
}

// Release the memory of `pool`. (Its usage figures are left alone.)
void
release_backing(alia_memory_pool* pool)
{
    if (pool->kind == ALIA_MEMORY_POOL_GENERAL)
        return;

    auto& cursor = pool->cursor;
    if (!cursor.first.base)
        return;
    unpoison_pool(pool);

    alia_memory_system* system = system_from_pool(pool);
    alia_memory_ops const* ops = &system->ops;
    if (cursor.backing == ALIA_MEMORY_BACKING_VM)
    {
        ops->vm->release(ops->vm->user, cursor.first.base, cursor.reserved);
    }
    else if (cursor.backing == ALIA_MEMORY_BACKING_HEAP)
    {
        if (cursor.first.next)
            --system->chunked_pool_count;
        // The later chunks' headers are in the blocks that this frees.
        for (alia_memory_chunk* chunk = cursor.first.next; chunk;)
        {
            alia_memory_chunk* const next = chunk->next;
            ops->heap.free(
                ops->heap.user,
                chunk->base,
                chunk->capacity + CHUNK_HEADER_SIZE,
                ALIA_MAX_ALIGN);
            chunk = next;
        }
        ops->heap.free(
            ops->heap.user,
            cursor.first.base,
            cursor.first.capacity,
            ALIA_MAX_ALIGN);
    }

    cursor.first = {};
    cursor.last = nullptr;
    cursor.reserved = 0;
    cursor.backing = ALIA_MEMORY_BACKING_NONE;
}

// Set the first chunk of `pool`.
void
install_backing(
    alia_memory_pool* pool,
    alia_memory_backing backing,
    void* base,
    size_t reserved,
    size_t capacity)
{
    pool->cursor.backing = backing;
    pool->cursor.first
        = {.base = static_cast<uint8_t*>(base),
           .capacity = capacity,
           .preceding_capacity = 0,
           .previous = nullptr,
           .next = nullptr};
    pool->cursor.last = &pool->cursor.first;
    pool->cursor.reserved = reserved;
}

// Grow the first chunk of a pool in place and return its new capacity. This is
// the grow callback for stacks. Arenas and growable buffers use it if they
// have virtual memory.
size_t
grow_in_place(
    void* user_data,
    void* base,
    size_t existing_capacity,
    size_t bytes_requested)
{
    alia_memory_pool* pool = static_cast<alia_memory_pool*>(user_data);
    alia_memory_system* system = system_from_pool(pool);
    if (pool->cursor.backing != ALIA_MEMORY_BACKING_VM
        || system->ops.vm == nullptr || system->ops.vm->commit == nullptr)
    {
        call_exhausted(pool, bytes_requested);
    }

    // `bytes_requested` counts from the caller's capacity.
    if (bytes_requested > SIZE_MAX - existing_capacity)
        call_exhausted(pool, bytes_requested);
    size_t const required = existing_capacity + bytes_requested;

    // Another cursor may already have committed past this one. Catch up
    // before reserving another chunk, and never record a smaller prefix.
    if (existing_capacity < pool->cursor.first.capacity)
        existing_capacity = pool->cursor.first.capacity;
    if (existing_capacity >= required)
        return existing_capacity;

    size_t const quantum = commit_quantum(system);
    size_t extra = bytes_requested + ALIA_MAX_ALIGN;
    if (extra < quantum)
        extra = quantum;

    size_t new_capacity = existing_capacity + extra;
    if (new_capacity < existing_capacity)
        call_exhausted(pool, bytes_requested);
    new_capacity = align_up_size(new_capacity, quantum);
    if (new_capacity > pool->cap)
        new_capacity = pool->cap;
    // Clamping to the cap can leave less than the caller needs. Check that
    // before committing anything.
    if (new_capacity < required)
        call_exhausted(pool, bytes_requested);

    size_t const grow_bytes = new_capacity - existing_capacity;
    void* commit_at = static_cast<uint8_t*>(base) + existing_capacity;
    if (!system->ops.vm->commit(system->ops.vm->user, commit_at, grow_bytes))
        call_exhausted(pool, bytes_requested);

    pool->cursor.first.capacity = new_capacity;
    return new_capacity;
}

// Move the contents of `pool` to a heap block with enough capacity for
// `bytes_requested` bytes past the size of `buffer` (the pool's cursor).
void
grow_by_moving(
    alia_memory_pool* pool,
    alia_growable_buffer* buffer,
    size_t bytes_requested)
{
    ALIA_ASSERT(buffer->base == pool->cursor.first.base);
    if (bytes_requested > pool->cap
        || buffer->size > pool->cap - bytes_requested)
    {
        call_exhausted(pool, bytes_requested);
    }
    size_t const required = buffer->size + bytes_requested;

    size_t new_size = pool->cursor.reserved;
    while (new_size < required)
        new_size = new_size > pool->cap / 2 ? pool->cap : new_size * 2;

    alia_heap_ops const* heap = &system_from_pool(pool)->ops.heap;
    void* const block = heap->alloc(heap->user, new_size, ALIA_MAX_ALIGN);
    if (!block)
        call_exhausted(pool, new_size);
    std::memcpy(block, buffer->base, buffer->size);
    heap->free(
        heap->user, buffer->base, pool->cursor.reserved, ALIA_MAX_ALIGN);

    install_backing(pool, ALIA_MEMORY_BACKING_HEAP, block, new_size, new_size);
    buffer->base = static_cast<uint8_t*>(block);
    buffer->capacity = new_size;
}

// This is the grow callback for growable buffers.
void
grow_buffer(
    void* user_data, alia_growable_buffer* buffer, size_t bytes_requested)
{
    alia_memory_pool* pool = static_cast<alia_memory_pool*>(user_data);
    if (pool->cursor.backing == ALIA_MEMORY_BACKING_HEAP)
    {
        grow_by_moving(pool, buffer, bytes_requested);
        return;
    }
    // `bytes_requested` counts from the size, but growing in place takes
    // what's needed beyond the current capacity.
    if (bytes_requested > SIZE_MAX - buffer->size)
        call_exhausted(pool, bytes_requested);
    buffer->capacity = grow_in_place(
        pool,
        buffer->base,
        buffer->capacity,
        buffer->size + bytes_requested - buffer->capacity);
}

// Add a chunk to the end of `pool` that fits at least `bytes_requested` bytes.
alia_memory_chunk*
add_chunk(alia_memory_pool* pool, size_t bytes_requested)
{
    auto& cursor = pool->cursor;
    size_t const available = pool->cap - cursor.reserved;
    if (available < CHUNK_HEADER_SIZE
        || bytes_requested > available - CHUNK_HEADER_SIZE)
    {
        call_exhausted(pool, bytes_requested);
    }

    alia_memory_chunk* const last = cursor.last;
    size_t block_size
        = last->capacity + (last == &cursor.first ? 0 : CHUNK_HEADER_SIZE);
    do
    {
        block_size = block_size > available / 2 ? available : block_size * 2;
    } while (block_size < bytes_requested + CHUNK_HEADER_SIZE);

    alia_memory_system* system = system_from_pool(pool);
    alia_heap_ops const* heap = &system->ops.heap;
    void* const block = heap->alloc(heap->user, block_size, ALIA_MAX_ALIGN);
    if (!block)
        call_exhausted(pool, block_size);

    size_t const capacity = block_size - CHUNK_HEADER_SIZE;
    auto* const chunk
        = new (static_cast<uint8_t*>(block) + capacity) alia_memory_chunk{
            .base = static_cast<uint8_t*>(block),
            .capacity = capacity,
            .preceding_capacity = last->preceding_capacity + last->capacity,
            .previous = last,
            .next = nullptr};
    if (last == &cursor.first)
        ++system->chunked_pool_count;
    last->next = chunk;
    cursor.last = chunk;
    cursor.reserved += block_size;
    return chunk;
}

// This is the grow callback for arenas.
alia_memory_chunk*
provide_chunk(
    void* user_data,
    alia_memory_chunk* chunk,
    size_t offset,
    size_t bytes_requested)
{
    alia_memory_pool* pool = static_cast<alia_memory_pool*>(user_data);
    // An allocator keeps its own copy of the chunk's capacity, which is out of
    // date if another allocator on the same pool has grown the chunk since.
    // (Note that this doesn't require concurrent access. A second allocator
    // might be synchronously adding data to the same pool that this allocator
    // is consuming.)
    if (offset <= chunk->capacity
        && bytes_requested <= chunk->capacity - offset)
    {
        return chunk;
    }

    if (pool->cursor.backing != ALIA_MEMORY_BACKING_HEAP
        || !can_add_chunks(pool))
    {
        // `bytes_requested` counts from the offset, but growing in place takes
        // what's needed beyond the current capacity.
        if (bytes_requested > SIZE_MAX - offset)
            call_exhausted(pool, bytes_requested);
        grow_in_place(
            pool,
            chunk->base,
            chunk->capacity,
            offset + bytes_requested - chunk->capacity);
        return chunk;
    }

    // Use the first later chunk that's big enough. Chunks are only added at
    // the end, so this always gives the same answer for the same request.
    for (alia_memory_chunk* later = chunk->next; later; later = later->next)
    {
        if (bytes_requested <= later->capacity)
            return later;
    }
    return add_chunk(pool, bytes_requested);
}

void
freeze_cap(alia_memory_pool* pool)
{
    if (pool->frozen)
        return;

    alia_memory_system* memory = system_from_pool(pool);
    if (pool->kind != ALIA_MEMORY_POOL_GENERAL
        && pool->cursor.backing == ALIA_MEMORY_BACKING_CALLER)
    {
        pool->frozen = 1;
        return;
    }

    if (pool->cap == 0)
        pool->cap = default_cap(pool, &memory->ops);

    if (pool->kind != ALIA_MEMORY_POOL_GENERAL)
    {
        pool->cap = align_up_size(pool->cap, ALIA_MAX_ALIGN);
        if (memory->ops.vm)
            pool->cap = align_up_size(pool->cap, commit_quantum(memory));
    }
    pool->frozen = 1;
}

void
ensure_backing(alia_memory_pool* pool)
{
    freeze_cap(pool);
    if (pool->kind == ALIA_MEMORY_POOL_GENERAL || pool->cursor.first.base)
        return;

    alia_memory_system* memory = system_from_pool(pool);
    if (memory->ops.vm)
    {
        void* base = memory->ops.vm->reserve(memory->ops.vm->user, pool->cap);
        if (!base)
            call_exhausted(pool, pool->cap);
        install_backing(pool, ALIA_MEMORY_BACKING_VM, base, pool->cap, 0);
        return;
    }

    // A pool that can't grow has to start with everything that it can use. If
    // this one can, it starts with enough for what it has needed so far. (This
    // is how a pool that had several chunks gets a single one that fits
    // everything.)
    size_t const size
        = pool->kind == ALIA_MEMORY_POOL_BUFFER || can_add_chunks(pool)
            ? round_up_block_size(pool, pool->cursor.retain_peak)
            : pool->cap;
    void* base
        = memory->ops.heap.alloc(memory->ops.heap.user, size, ALIA_MAX_ALIGN);
    if (!base)
        call_exhausted(pool, size);
    install_backing(pool, ALIA_MEMORY_BACKING_HEAP, base, size, size);
}

void*
general_alloc(void* user, size_t size, size_t alignment)
{
    alia_memory_pool* pool = static_cast<alia_memory_pool*>(user);
    ALIA_ASSERT(pool->kind == ALIA_MEMORY_POOL_GENERAL);
    ALIA_ASSERT(pool->registered);
    freeze_cap(pool);
    if (size > pool->cap || pool->general.outstanding > pool->cap - size)
        call_exhausted(pool, size);

    alia_memory_system* system = system_from_pool(pool);
    alia_heap_ops const* heap = &system->ops.heap;
    void* block = heap->alloc(heap->user, size, alignment);
    if (!block)
        call_exhausted(pool, size);

    pool->general.outstanding += size;
    if (pool->general.outstanding > pool->general.peak)
        pool->general.peak = pool->general.outstanding;
    return block;
}

void
general_free(void* user, void* ptr, size_t size, size_t alignment)
{
    alia_memory_pool* pool = static_cast<alia_memory_pool*>(user);
    if (pool->general.outstanding >= size)
        pool->general.outstanding -= size;
    else
        pool->general.outstanding = 0;

    alia_memory_system* system = system_from_pool(pool);
    alia_heap_ops const* heap = &system->ops.heap;
    if (heap->free)
        heap->free(heap->user, ptr, size, alignment);
}

void*
system_heap_alloc(void* user, size_t size, size_t alignment)
{
    (void) user;
    if (alignment <= sizeof(void*))
        return std::malloc(size);
#if defined(_MSC_VER)
    return _aligned_malloc(size, alignment);
#else
    size_t const rounded = align_up_size(size, alignment);
    return aligned_alloc(alignment, rounded);
#endif
}

void
system_heap_free(void* user, void* ptr, size_t size, size_t alignment)
{
    (void) user;
    (void) size;
    if (!ptr)
        return;
#if defined(_MSC_VER)
    if (alignment > sizeof(void*))
        _aligned_free(ptr);
    else
        std::free(ptr);
#else
    (void) alignment;
    std::free(ptr);
#endif
}

#if !defined(__EMSCRIPTEN__)

void*
system_vm_reserve(void* user, size_t size)
{
    (void) user;
#if defined(_WIN32)
    return VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
#else
    void* block
        = mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return block == MAP_FAILED ? nullptr : block;
#endif
}

bool
system_vm_commit(void* user, void* base, size_t size)
{
    (void) user;
#if defined(_WIN32)
    return VirtualAlloc(base, size, MEM_COMMIT, PAGE_READWRITE) != nullptr;
#else
    return mprotect(base, size, PROT_READ | PROT_WRITE) == 0;
#endif
}

void
system_vm_decommit(void* user, void* base, size_t size)
{
    (void) user;
#if defined(_WIN32)
    VirtualFree(base, size, MEM_DECOMMIT);
#else
    mprotect(base, size, PROT_NONE);
#if defined(MADV_DONTNEED)
    madvise(base, size, MADV_DONTNEED);
#endif
#endif
}

void
system_vm_release(void* user, void* base, size_t size)
{
    (void) user;
#if defined(_WIN32)
    (void) size;
    VirtualFree(base, 0, MEM_RELEASE);
#else
    munmap(base, size);
#endif
}

size_t
system_page_size(void)
{
#if defined(_WIN32)
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    long page = sysconf(_SC_PAGESIZE);
    return page > 0 ? static_cast<size_t>(page) : 4096u;
#endif
}

#endif

void
decommit_tail(alia_memory_pool* pool, size_t keep)
{
    if (pool->cursor.backing != ALIA_MEMORY_BACKING_VM
        || !pool->cursor.first.base)
        return;

    alia_memory_system* system = system_from_pool(pool);
    if (system->ops.vm == nullptr || system->ops.vm->decommit == nullptr)
        return;

    size_t const quantum = commit_quantum(system);
    keep = align_up_size(keep, quantum);
    if (keep >= pool->cursor.first.capacity)
        return;

    void* tail = pool->cursor.first.base + keep;
    size_t const tail_size = pool->cursor.first.capacity - keep;
    unpoison_memory(tail, tail_size);
    system->ops.vm->decommit(system->ops.vm->user, tail, tail_size);
    pool->cursor.first.capacity = keep;
}

// If `pool` has several chunks, release them, so that it can have a single one
// that fits everything instead. The contents must be dead. Return whether
// there was anything to do.
bool
release_chunks(alia_memory_pool* pool)
{
    ALIA_ASSERT(pool->cursor.open_count == 0);
    if (!pool->cursor.first.next)
        return false;
    release_backing(pool);
    return true;
}

void
clear_published(alia_memory_pool* pool)
{
    pool->cursor.used = 0;
    pool->cursor.retain_peak = 0;
}

void
raise_peak(alia_memory_pool* pool, size_t high)
{
    if (high > pool->cursor.retain_peak)
        pool->cursor.retain_peak = high;
    if (high > pool->cursor.peak)
        pool->cursor.peak = high;
}

} // namespace

extern "C" {

alia_memory_ops
alia_memory_ops_system(void)
{
    alia_memory_ops ops = {};
    ops.heap.user = nullptr;
    ops.heap.alloc = system_heap_alloc;
    ops.heap.free = system_heap_free;

    // Emscripten has no real address space reservation. An anonymous `mmap`
    // allocates and zeroes the whole range from the wasm heap, and `mprotect`
    // does nothing, so every pool with a cursor would cost its full VM cap up
    // front. Pools there fall back to (much smaller) heap blocks instead.
#if !defined(__EMSCRIPTEN__)
    static alia_vm_ops const vm = {
        .user = nullptr,
        .page_size = system_page_size(),
        .reserve = system_vm_reserve,
        .commit = system_vm_commit,
        .decommit = system_vm_decommit,
        .release = system_vm_release,
    };
    ops.vm = &vm;
#endif

    return ops;
}

void
alia_memory_set_default_ops(alia_memory_ops ops)
{
    // If something has already used the defaults, this is too late.
    ALIA_ASSERT(!default_ops_used.load(std::memory_order_relaxed));
    ALIA_ASSERT(ops.heap.alloc);
    ALIA_ASSERT(ops.heap.free);
    ALIA_ASSERT(!ops.vm || ops.vm->page_size != 0);
    default_ops = ops;
}

alia_memory_ops
alia_memory_default_ops(void)
{
    default_ops_used.store(true, std::memory_order_relaxed);
    return default_ops.heap.alloc ? default_ops : alia_memory_ops_system();
}

alia_struct_spec
alia_memory_system_object_spec(void)
{
    return alia_struct_spec{
        .size = sizeof(alia_memory_system),
        .align = alignof(alia_memory_system)};
}

alia_memory_system*
alia_memory_system_init(void* object_storage, alia_memory_ops ops)
{
    ALIA_ASSERT(object_storage);
    ALIA_ASSERT(ops.heap.alloc);
    ALIA_ASSERT(ops.heap.free);
    ALIA_ASSERT(!ops.vm || ops.vm->page_size != 0);

    return new (object_storage)
        alia_memory_system{ops, nullptr, nullptr, {}, 0};
}

void
alia_memory_system_destroy(alia_memory_system* memory)
{
    if (!memory)
        return;

    for (uint16_t id = 0; id < ALIA_MEMORY_POOL_SLOT_COUNT; ++id)
    {
        alia_memory_pool* pool = &memory->pools[id];
        if (!pool->registered)
            continue;
        release_backing(pool);
        pool->registered = 0;
    }
    memory->pool_count = 0;
}

void
alia_memory_set_exhausted_handler(
    alia_memory_system* memory, alia_memory_exhausted_fn fn, void* user)
{
    ALIA_ASSERT(memory);
    memory->on_exhausted = fn;
    memory->exhausted_user = user;
}

alia_memory_pool_id
alia_memory_register_pool(
    alia_memory_system* memory,
    char const* name,
    alia_memory_pool_kind kind,
    uint32_t flags)
{
    ALIA_ASSERT(memory);
    ALIA_ASSERT(name);
    ALIA_ASSERT(
        kind == ALIA_MEMORY_POOL_ARENA || kind == ALIA_MEMORY_POOL_BUFFER
        || kind == ALIA_MEMORY_POOL_STACK || kind == ALIA_MEMORY_POOL_GENERAL);
    ALIA_ASSERT(
        (flags & ~uint32_t(ALIA_MEMORY_PASS_LOCAL | ALIA_MEMORY_ONE_CHUNK))
        == 0);
    ALIA_ASSERT(
        kind != ALIA_MEMORY_POOL_GENERAL
        || (flags & ALIA_MEMORY_PASS_LOCAL) == 0);
    ALIA_ASSERT(
        kind == ALIA_MEMORY_POOL_ARENA
        || (flags & ALIA_MEMORY_ONE_CHUNK) == 0);
    if (memory->pool_count == ALIA_MEMORY_POOL_SLOT_COUNT)
    {
        panic_memory(ALIA_PANIC_API_MISUSE, "memory pool table is full");
        return 0;
    }

    alia_memory_pool_id const start = memory->pool_count;
    for (alia_memory_pool_id n = 0; n < ALIA_MEMORY_POOL_SLOT_COUNT; ++n)
    {
        alia_memory_pool_id const id
            = (start + n) % ALIA_MEMORY_POOL_SLOT_COUNT;
        alia_memory_pool* pool = &memory->pools[id];
        if (pool->registered)
            continue;
        *pool = {};
        pool->name = name;
        pool->id = id;
        pool->kind = static_cast<uint8_t>(kind);
        pool->flags = flags;
        pool->registered = 1;
        ++memory->pool_count;
        return id;
    }

    panic_memory(ALIA_PANIC_API_MISUSE, "memory pool table is full");
    return 0;
}

void
alia_memory_unregister_pool(alia_memory_system* memory, alia_memory_pool_id id)
{
    alia_memory_pool* pool = pool_at(memory, id);
    if (!pool->registered)
        return;
    release_backing(pool);
    *pool = {};
    ALIA_ASSERT(memory->pool_count > 0);
    --memory->pool_count;
}

void
alia_memory_set_cap(
    alia_memory_system* memory, alia_memory_pool_id id, size_t cap)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(!pool->frozen);
    ALIA_ASSERT(
        pool->kind == ALIA_MEMORY_POOL_GENERAL
        || pool->cursor.backing != ALIA_MEMORY_BACKING_CALLER);
    if (cap == 0)
        return;
    pool->cap = cap;
}

void
alia_memory_set_storage(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    void* storage,
    size_t size)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(!pool->frozen);
    ALIA_ASSERT(pool->kind != ALIA_MEMORY_POOL_GENERAL);
    ALIA_ASSERT(storage);
    ALIA_ASSERT(size > 0);
    ALIA_ASSERT(
        (reinterpret_cast<uintptr_t>(storage) & (ALIA_MAX_ALIGN - 1u)) == 0);

    install_backing(pool, ALIA_MEMORY_BACKING_CALLER, storage, size, size);
    pool->cap = size;
}

alia_arena_allocator
alia_memory_open_arena(alia_memory_system* memory, alia_memory_pool_id id)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(pool->kind == ALIA_MEMORY_POOL_ARENA);

    ensure_backing(pool);
    note_open(pool);

    alia_arena_allocator arena;
    arena.base = pool->cursor.first.base;
    arena.capacity = pool->cursor.first.capacity;
    arena.offset = 0;
    arena.chunk = &pool->cursor.first;
    arena.grow = {.fn = provide_chunk, .user_data = pool};
    return arena;
}

alia_arena_marker
alia_memory_arena_start(alia_memory_system* memory, alia_memory_pool_id id)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(pool->kind == ALIA_MEMORY_POOL_ARENA);
    // The memory of the first chunk can change, but its `alia_memory_chunk`
    // is part of the pool.
    return {.chunk = &pool->cursor.first, .offset = 0};
}

alia_growable_buffer
alia_memory_open_buffer(alia_memory_system* memory, alia_memory_pool_id id)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(pool->kind == ALIA_MEMORY_POOL_BUFFER);

    ensure_backing(pool);
    note_open(pool);

    alia_growable_buffer buffer;
    buffer.base = pool->cursor.first.base;
    buffer.capacity = pool->cursor.first.capacity;
    buffer.size = 0;
    buffer.grow = {.fn = grow_buffer, .user_data = pool};
    return buffer;
}

alia_stack
alia_memory_open_stack(alia_memory_system* memory, alia_memory_pool_id id)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(pool->kind == ALIA_MEMORY_POOL_STACK);

    ensure_backing(pool);
    ALIA_ASSERT(pool->cursor.first.capacity <= size_t(0xFFFFFFFFu));
    note_open(pool);

    alia_stack stack;
    stack.base = pool->cursor.first.base;
    stack.capacity = pool->cursor.first.capacity;
    stack.top = 0;
    stack.top_entry_size = 0;
    stack.peak = 0;
    stack.grow = {.fn = grow_in_place, .user_data = pool};
    return stack;
}

void
alia_memory_commit_arena(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    alia_arena_allocator const* arena)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(pool->kind == ALIA_MEMORY_POOL_ARENA);
    ALIA_ASSERT(arena);
    size_t const used = alia_arena_marker_position(alia_arena_mark(arena));
    raise_peak(pool, used);
    pool->cursor.used = used;
    note_close(pool);
}

void
alia_memory_commit_buffer(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    alia_growable_buffer const* buffer)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(pool->kind == ALIA_MEMORY_POOL_BUFFER);
    ALIA_ASSERT(buffer);
    raise_peak(pool, buffer->size);
    pool->cursor.used = buffer->size;
    note_close(pool);
}

void
alia_memory_commit_stack(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    alia_stack const* stack)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(stack);

    size_t high = stack->peak;
    if (size_t(stack->top) > high)
        high = stack->top;
    raise_peak(pool, high);
    pool->cursor.used = stack->top;
    note_close(pool);
}

void
alia_memory_discard(alia_memory_system* memory, alia_memory_pool_id id)
{
    note_close(pool_registered(memory, id));
}

void
alia_memory_trim(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    alia_memory_retain retain)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(
        retain == ALIA_MEMORY_RETAIN_PEAK
        || retain == ALIA_MEMORY_RETAIN_USED);
    if (pool->kind == ALIA_MEMORY_POOL_GENERAL)
        return;

    size_t const keep = retain == ALIA_MEMORY_RETAIN_PEAK
                          ? pool->cursor.retain_peak
                          : pool->cursor.used;
    decommit_tail(pool, keep);
}

alia_general_allocator
alia_memory_bind_general(alia_memory_system* memory, alia_memory_pool_id id)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(pool->kind == ALIA_MEMORY_POOL_GENERAL);

    alia_general_allocator allocator = {};
    allocator.user_data = pool;
    allocator.alloc = general_alloc;
    allocator.free = general_free;
    return allocator;
}

void
alia_memory_consolidate(alia_memory_system* memory)
{
    ALIA_ASSERT(memory);
    if (memory->chunked_pool_count == 0)
        return;

    // Release all of the old chunks before allocating anything, so that the
    // heap can reuse the space.
    bool released[ALIA_MEMORY_POOL_SLOT_COUNT] = {};
    for (uint16_t id = 0; id < ALIA_MEMORY_POOL_SLOT_COUNT; ++id)
    {
        alia_memory_pool* pool = &memory->pools[id];
        if (pool->registered && is_pass_local(pool)
            && pool->cursor.open_count == 0)
        {
            released[id] = release_chunks(pool);
        }
    }
    // Allocate the consolidated buffers so that they're ready for the next
    // use.
    for (uint16_t id = 0; id < ALIA_MEMORY_POOL_SLOT_COUNT; ++id)
    {
        if (released[id])
        {
            ensure_backing(&memory->pools[id]);
            poison_pool(&memory->pools[id]);
        }
    }
}

void
alia_memory_clear_pool(alia_memory_system* memory, alia_memory_pool_id id)
{
    alia_memory_pool* pool = pool_registered(memory, id);
    ALIA_ASSERT(pool->kind != ALIA_MEMORY_POOL_GENERAL);
    ALIA_ASSERT(pool->cursor.open_count == 0);
    // The pool is about to be opened, which will allocate the new chunk.
    release_chunks(pool);
    pool->cursor.used = 0;
}

void
alia_memory_release_idle(alia_memory_system* memory)
{
    if (!memory)
        return;

    for (uint16_t id = 0; id < ALIA_MEMORY_POOL_SLOT_COUNT; ++id)
    {
        alia_memory_pool* pool = &memory->pools[id];
        if (!pool->registered || !is_pass_local(pool))
            continue;
        ALIA_ASSERT(pool->cursor.open_count == 0);
        if (pool->cursor.backing == ALIA_MEMORY_BACKING_CALLER)
            continue;

        if (pool->cursor.backing == ALIA_MEMORY_BACKING_VM)
            decommit_tail(pool, 0);
        else if (pool->cursor.backing == ALIA_MEMORY_BACKING_HEAP)
            release_backing(pool);

        clear_published(pool);
    }
}

alia_memory_pool_stats
alia_memory_pool_query(
    alia_memory_system const* memory, alia_memory_pool_id id)
{
    alia_memory_pool_stats stats = {};
    if (!memory || id >= ALIA_MEMORY_POOL_SLOT_COUNT)
        return stats;

    alia_memory_pool const* pool = &memory->pools[id];
    stats.registered = pool->registered ? 1 : 0;
    if (!pool->registered)
        return stats;

    stats.name = pool->name;
    stats.cap = pool->cap;
    if (pool->kind == ALIA_MEMORY_POOL_GENERAL)
    {
        stats.used = pool->general.outstanding;
        stats.peak_used = pool->general.peak;
    }
    else
    {
        stats.reserved = pool->cursor.reserved;
        // (This leaves out the chunk headers, which aren't usable.)
        if (alia_memory_chunk const* const last = pool->cursor.last)
            stats.committed = last->preceding_capacity + last->capacity;
        stats.used = pool->cursor.used;
        stats.peak_used = pool->cursor.peak;
    }
    return stats;
}

} // extern "C"
