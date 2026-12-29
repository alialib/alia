#ifndef ALIA_ABI_BASE_MEMORY_H
#define ALIA_ABI_BASE_MEMORY_H

#include <alia/abi/base/allocator.h>
#include <alia/abi/base/arena.h>
#include <alia/abi/base/growable_buffer.h>
#include <alia/abi/base/stack.h>
#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_memory_system alia_memory_system;

// index of a pool slot
typedef uint8_t alia_memory_pool_id;

// kind of a pool, which is what it's opened as
typedef enum alia_memory_pool_kind
{
    // arena (see `alia_arena_allocator`) - Without virtual memory, this grows
    // by adding chunks.
    ALIA_MEMORY_POOL_ARENA = 0,
    // `alia_growable_buffer` - Without virtual memory, this grows by moving to
    // a bigger block, so only one cursor can be open at a time.
    ALIA_MEMORY_POOL_BUFFER,
    // `alia_stack` - Without virtual memory, this grows by adding chunks.
    ALIA_MEMORY_POOL_STACK,
    // counted heap allocations
    ALIA_MEMORY_POOL_GENERAL,
} alia_memory_pool_kind;

// published figure that `alia_memory_trim` keeps committed
typedef enum alia_memory_retain
{
    // high-water mark of committed cursors
    ALIA_MEMORY_RETAIN_PEAK = 0,
    // last published cursor
    ALIA_MEMORY_RETAIN_USED,
} alia_memory_retain;

// The contents of this pool are only needed while it's open. They must not be
// used after that. (AddressSanitizer reports it if they are.) This allows
// `alia_memory_consolidate` and `alia_memory_release_idle` to free the pool's
// memory whenever it's closed. Illegal on a general pool.
#define ALIA_MEMORY_PASS_LOCAL (1u << 0)

// Keep this arena in a single chunk. Without virtual memory, it can't grow, so
// it starts out as big as its cap. This is temporary. It's only for the
// general scratch pool, since color programs need their steps to be next to
// each other. It can be removed once the new style system replaces those.
#define ALIA_MEMORY_ONE_CHUNK (1u << 1)

// vtable for an allocator that supports virtual memory management
typedef struct alia_memory_ops_virtual
{
    void* user;
    // commit granule in bytes
    size_t page_size;
    // Reserve an address range of `size` bytes. (Do not commit any pages.)
    void* (*reserve)(void* user, size_t size);
    // Commit `size` bytes at `base`. `base` and `size` are page-aligned and
    // lie inside a reservation. False means the platform refused.
    bool (*commit)(void* user, void* base, size_t size);
    // Drop commit for a page-aligned range and keep the reservation.
    void (*decommit)(void* user, void* base, size_t size);
    // Release a whole reservation.
    void (*release)(void* user, void* base, size_t size);
} alia_vm_ops;

// vtable for a heap - This is like an `alia_general_allocator`, except that it
// can fail. It's meant to be used through a memory system, which checks for
// that and reports which pool ran out.
typedef struct alia_heap_ops
{
    void* user;
    // Allocate `size` bytes. `alignment` is a power of 2.
    // A return value of `NULL` means that the allocation failed.
    void* (*alloc)(void* user, size_t size, size_t alignment);
    // Free `ptr`. `size` and `alignment` are what it was allocated with.
    void (*free)(void* user, void* ptr, size_t size, size_t alignment);
} alia_heap_ops;

// platform allocation capabilities
typedef struct alia_memory_ops
{
    // virtual memory allocator capabilities - This can be NULL and the system
    // will fall back to using the heap for all allocations.
    alia_vm_ops const* vm;
    // heap allocator capabilities - This is always present.
    alia_heap_ops heap;
} alia_memory_ops;

// Get an `alia_memory_ops` structure that models the capabilities of the
// native system.
alia_memory_ops
alia_memory_ops_system(void);

// Set the memory ops that Alia uses wherever it isn't given any, in place of
// the system's: for memory that every UI system shares (i.e., block types) and
// for UI systems that the platform creates. This is intended to be used at the
// application's discretion to exert broad control of memory management. It
// must be called before anything else in Alia is used. `ops.vm` isn't copied,
// so it must live as long as the process does.
//
// Note that a UI system that's created directly still uses the ops that it's
// given, and that not everything goes through these yet (e.g., the storage for
// top-level objects).
void
alia_memory_set_default_ops(alia_memory_ops ops);

// Get the memory ops that `alia_memory_set_default_ops` set, or the system's
// if it wasn't called.
alia_memory_ops
alia_memory_default_ops(void);

// callback for when a pool hits its cap or the platform refuses a commit -
// This must not return to the allocator.
typedef void (*alia_memory_exhausted_fn)(
    void* user, alia_memory_pool_id pool, size_t needed);

// Get the size and alignment of `alia_memory_system`.
alia_struct_spec
alia_memory_system_object_spec(void);

// Initialize memory system in `object_storage`.
alia_memory_system*
alia_memory_system_init(void* object_storage, alia_memory_ops ops);

// Release every pool backing and end the lifetime of `memory`.
// (Caller-provided storage is not freed.)
void
alia_memory_system_destroy(alia_memory_system* memory);

// Install `fn` as the exhaustion handler. `fn` must not return.
// Pass `NULL` to restore the default handler, which panics with
// `ALIA_PANIC_OUT_OF_MEMORY`.
void
alia_memory_set_exhausted_handler(
    alia_memory_system* memory, alia_memory_exhausted_fn fn, void* user);

// Register a pool and return its ID. `name` says what the pool holds, for
// tools and error messages. It's a path, so that related pools can be shown
// together (e.g., "display/render/scopes"). It isn't copied, so it must live
// as long as the pool does. (It's normally a literal.)
alia_memory_pool_id
alia_memory_register_pool(
    alia_memory_system* memory,
    char const* name,
    alia_memory_pool_kind kind,
    uint32_t flags);

// Drop a pool and release its backing. (Caller-provided storage is not freed.)
void
alia_memory_unregister_pool(
    alia_memory_system* memory, alia_memory_pool_id id);

// Set the pool ceiling. Pass `0` to keep the default.
// This can only be called before the first use of the pool.
void
alia_memory_set_cap(
    alia_memory_system* memory, alia_memory_pool_id id, size_t cap);

// Install `storage` as the (caller-owned) backing memory for a pool.
// The pool's `cap` becomes `size`. (It will not try to grow.)
// This can only be called before the first use of the pool.
void
alia_memory_set_storage(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    void* storage,
    size_t size);

// Open an arena pool at its start. This counts as a use of the pool in that it
// will reserve the backing and freeze the cap.
alia_arena_allocator
alia_memory_open_arena(alia_memory_system* memory, alia_memory_pool_id id);

// Get a marker for the start of an arena pool. This is good for as long as the
// pool is registered, whether it's open or not.
alia_arena_marker
alia_memory_arena_start(alia_memory_system* memory, alia_memory_pool_id id);

// Open a buffer pool with a size of zero. This counts as a use of the pool in
// that it will reserve the backing and freeze the cap.
alia_growable_buffer
alia_memory_open_buffer(alia_memory_system* memory, alia_memory_pool_id id);

// Open a stack cursor at the bottom. This counts as a use of the pool in that
// it will reserve the backing and freeze the cap.
alia_stack
alia_memory_open_stack(alia_memory_system* memory, alia_memory_pool_id id);

// Publish `arena`'s cursor and close it. The cursor must already sit at the
// end of the allocated space for proper tracking of peak usage.
void
alia_memory_commit_arena(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    alia_arena_allocator const* arena);

// Publish `buffer`'s size and close it.
void
alia_memory_commit_buffer(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    alia_growable_buffer const* buffer);

// Publish `stack`'s position and peak, then close it.
void
alia_memory_commit_stack(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    alia_stack const* stack);

// Close a pool's cursor without publishing it. The pool's published usage
// stays as it was.
void
alia_memory_discard(alia_memory_system* memory, alia_memory_pool_id id);

// If the pool is backed by virtual memory, drop commit above `retain`.
// Otherwise, do nothing.
void
alia_memory_trim(
    alia_memory_system* memory,
    alia_memory_pool_id id,
    alia_memory_retain retain);

// Return an allocator for a general pool. (This does not reserve any memory.)
// The pool's `cap` freezes on the first allocation. An allocation that can't
// be provided goes to the exhaustion handler, so it never returns null.
alia_general_allocator
alia_memory_bind_general(alia_memory_system* memory, alia_memory_pool_id id);

// Replace the chunks of pass-local pools that have several with single ones
// that fit everything, so that the next update doesn't have to. This is cheap
// if there's nothing to do, so it can be done after every update.
// (`alia_ui_system_end_update` does it.) Pools that are open are left alone.
void
alia_memory_consolidate(alia_memory_system* memory);

// Say that the contents of a pool are no longer needed. The pool's owner
// should do this whenever it's about to start over in a pool that isn't
// pass-local. If the pool has several chunks, this frees them, and it gets a
// single one that fits everything when it's opened. (If the owner doesn't do
// this, the pool still works, but it stays in chunks once it has them.) The
// pool must be closed.
void
alia_memory_clear_pool(alia_memory_system* memory, alia_memory_pool_id id);

// Give back memory for pass-local pools, which must all be closed.
// Virtual reservations stay. Heap blocks are freed and allocated again on
// the next open. Caller buffers stay. The published cursor and the trim
// retain line are cleared so the next commit cannot republish dropped
// pages. The lifetime peak stays.
void
alia_memory_release_idle(alia_memory_system* memory);

typedef struct alia_memory_pool_stats
{
    // name that the pool was registered with
    char const* name;
    size_t cap;
    size_t reserved;
    size_t committed;
    // last published cursor, or outstanding bytes for a general pool
    size_t used;
    // high water of `used` across idle releases
    size_t peak_used;
    int registered;
} alia_memory_pool_stats;

// Get the stats for a pool. An unknown ID yields zeroes.
alia_memory_pool_stats
alia_memory_pool_query(
    alia_memory_system const* memory, alia_memory_pool_id id);

ALIA_EXTERN_C_END

#endif
