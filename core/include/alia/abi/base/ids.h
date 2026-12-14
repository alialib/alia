#ifndef ALIA_ABI_BASE_IDS_H
#define ALIA_ABI_BASE_IDS_H

#include <alia/abi/base/allocator.h>
#include <alia/abi/prelude.h>

#include <stdint.h>
#include <string.h>

// This file defines structured IDs, Alia's general-purpose identity values
// (see "Structured IDs" in `docs/design/ids_and_routing.md`). A structured ID
// is built from typed primitives (integers, pointers, byte strings, pairs and
// custom types) and can be compared for equality and hashed. The same type
// serves several roles: keys, value IDs, path IDs and context IDs.
//
// Since this is the one general-purpose kind of ID, an unqualified "ID" in a
// type name (`alia_id_*`) means a structured ID. Fixed-size handles have
// qualified names (e.g., `alia_instance_id` and `alia_element_id`).
// Parameters and fields that hold structured IDs are named by their roles
// (e.g., `key`, `value_id` or `path`).
//
// An ID comes in two forms, which share a representation but not ownership:
//
// - An ID view (`alia_id_view`) borrows its out-of-line data (e.g., a pair's
//   node or a long string's bytes), which often lives on the stack. It's
//   cheap to make and pass around, but it's only valid for as long as that
//   data is.
// - A captured ID (`alia_captured_id`) owns a copy of its out-of-line data,
//   so it can be stored across passes. It's released explicitly.
//
// Functions are named after the concept rather than the form. Operations on
// IDs are `alia_id_*` and take views (e.g., `alia_id_make_u64` and
// `alia_id_equal`). Only operations on the owned form are
// `alia_captured_id_*`.

ALIA_EXTERN_C_BEGIN

// These are defined in `alia/abi/base/introspection.h`, which includes this
// file, since an ID can be a value. (IDs are formatted as text there too.)
struct alia_module;
struct alia_value_sink;

// IDs for built-in value types
enum
{
    // null/empty ID - represents the absence of an ID
    ALIA_ID_TYPE_NONE,
    // unit ID - represents the unique inhabitant of a unit type
    ALIA_ID_TYPE_UNIT,
    ALIA_ID_TYPE_I32,
    ALIA_ID_TYPE_U32,
    ALIA_ID_TYPE_I64,
    ALIA_ID_TYPE_U64,
    ALIA_ID_TYPE_POINTER,
    ALIA_ID_TYPE_BYTES,
    ALIA_ID_TYPE_PAIR,

    ALIA_RESERVED_ID_TYPE_COUNT,
};

#define ALIA_MAX_ID_TYPES 64

// alignment of the storage that holds a copy of an ID's out-of-line data -
// This is also the most that the data of a custom ID type can require.
#define ALIA_ID_STORAGE_ALIGN 8

// vtable for custom, user-defined ID types
//
// A custom ID's data is either inline (in the view) or external (pointed to
// by the view). Inline data is copied bytewise and never released, so a type
// whose data needs `copy` or `release` must make external IDs. A copy of
// external data lives in storage that the copier owns, and the type's data
// owns anything that it points to (e.g., the heap memory of a C++
// `std::string`).
typedef struct alia_id_vtable
{
    // Given the data of two IDs of the type that have the same size, return
    // whether they're equal.
    bool (*equals)(void const* a_data, void const* b_data, uint32_t size);

    // Return a 32-bit hash of an ID's data.
    // Note that this is only used for internal hash table lookups and is not
    // required to be unique.
    uint32_t (*hash)(void const* data, uint32_t size);

    // Copy the data at `src` (`size` bytes) into `dst`, which is uninitialized
    // storage of the same size, aligned to `ALIA_ID_STORAGE_ALIGN` (e.g., with
    // a C++ copy constructor). If this is null, the data is copied bytewise.
    void (*copy)(void* dst, void const* src, uint32_t size);

    // Release what a copy made by `copy` holds (e.g., with a C++ destructor),
    // without freeing its storage. If this is null, there's nothing to
    // release.
    void (*release)(void* data, uint32_t size);

    // module that defines the type (for inspection), or null for the
    // application
    struct alia_module const* module;

    // name of the type (for inspection), or null - Like a field type's name,
    // it leaves out its module's prefix.
    char const* name;

    // Report the value of an ID's data (`size` bytes at `data`) to `sink`
    // (for inspection), as its own value (with a null name), optionally
    // followed by named details. If this is null, tools show the ID's size.
    void (*describe)(
        void const* data, uint32_t size, struct alia_value_sink const* sink);
} alia_id_vtable;

// Register a new ID type and return its ID.
uint32_t
alia_id_register_type(alia_id_vtable const* vtable);

// Get the vtable for a registered ID type.
alia_id_vtable const*
alia_id_get_vtable(uint32_t type_id);

#define ALIA_ID_INLINE_CAPACITY 8
// Storage-mode bit for families that use variable/external payloads.
// Note that this is only used in types where it is relevant (i.e., BYTES and
// CUSTOM). Extension-level code may need this for custom constructors, but
// normal callers should construct IDs via the `alia_id_make_*` helpers.
#define ALIA_ID_EXTERNAL_FLAG 0x80000000

// borrowed / transient logical ID (may point to data in the stack)
//
// The bytes of an inline payload that the ID doesn't use are zero (as the
// constructors leave them), so inline IDs can be compared bytewise (see
// `alia_id_equal_inline`).
typedef struct alia_id_view
{
    uint32_t type_id;
    // Type-family-dependent metadata (opaque to normal callers):
    // - NONE / UNIT / fixed-size built-ins: ignored
    // - BYTES / CUSTOM: top bit storage mode (external vs inline), lower bits
    // size
    // - PAIR: ignored (external `alia_id_pair` implied)
    uint32_t size_and_flags;

    union
    {
        uint8_t inline_data[ALIA_ID_INLINE_CAPACITY];
        void const* external_data;
    } payload;
} alia_id_view;

typedef struct alia_id_pair
{
    alia_id_view left;
    alia_id_view right;
} alia_id_pair;

// owned copy of an ID - This is used to store an ID outside of the scope in
// which it was created. If the ID has out-of-line data (e.g., a long string
// or a pair), the captured ID owns a copy of it, in one block of storage
// that begins with the root's data (`view.payload.external_data`). So the
// view is all that's needed to release it.
typedef struct alia_captured_id
{
    alia_id_view view;
} alia_captured_id;

static inline alia_id_view
alia_id_null(void)
{
    return ALIA_BRACED_INIT(alia_id_view, 0);
}

static inline bool
alia_id_is_null(alia_id_view id)
{
    return id.type_id == ALIA_ID_TYPE_NONE;
}

static inline alia_captured_id
alia_captured_id_null(void)
{
    return ALIA_BRACED_INIT(alia_captured_id, alia_id_null());
}

static inline bool
alia_captured_id_is_null(alia_captured_id const* id)
{
    return id->view.type_id == ALIA_ID_TYPE_NONE;
}

// Construct "the" unit ID. This is distinct from the null ID in that it is a
// valid ID representing the unique inhabitant of a unit type.
static inline alia_id_view
alia_id_unit(void)
{
    alia_id_view id = {ALIA_ID_TYPE_UNIT, 0};
    return id;
}

static inline bool
alia_id_is_unit(alia_id_view id)
{
    return id.type_id == ALIA_ID_TYPE_UNIT;
}

bool
alia_id_equal(alia_id_view a, alia_id_view b);
ALIA_DEFINE_EQUALITY_OPERATOR_FROM(alia_id_view, alia_id_equal);

uint32_t
alia_id_hash(alia_id_view id);

// Determine whether `a` and `b` are equal, as `alia_id_equal` does,
// comparing inline built-in IDs here, without a call. (This relies on the
// unused bytes of inline payloads being zero.)
static inline bool
alia_id_equal_inline(alia_id_view a, alia_id_view b)
{
    if (a.type_id != b.type_id || a.size_and_flags != b.size_and_flags)
        return false;
    if (a.type_id < ALIA_ID_TYPE_BYTES
        || (a.type_id == ALIA_ID_TYPE_BYTES
            && (a.size_and_flags & ALIA_ID_EXTERNAL_FLAG) == 0))
    {
        return memcmp(
                   a.payload.inline_data,
                   b.payload.inline_data,
                   ALIA_ID_INLINE_CAPACITY)
            == 0;
    }
    return alia_id_equal(a, b);
}

// CAPTURE

// Get the size in bytes of the storage that a copy of `id` needs for its
// out-of-line data (a multiple of `ALIA_ID_STORAGE_ALIGN`), or 0 if it has
// none (i.e., the whole ID fits in its view).
size_t
alia_id_storage_size(alia_id_view id);

// Copy `id` into `storage` and return a view of the copy. `storage` must be
// aligned to `ALIA_ID_STORAGE_ALIGN`, hold `size` bytes (at least
// `alia_id_storage_size(id)`) and not overlap `id`'s data. The copy's
// root data is at the start of `storage`. If `id` has no out-of-line data,
// `storage` can be null.
alia_id_view
alia_id_copy_into(alia_id_view id, void* storage, size_t size);

// Release what a copy that `alia_id_copy_into` made holds (by running
// the release hooks of its custom IDs), without freeing its storage.
void
alia_id_release_copy(alia_id_view copy);

// Capture `id` in `captured`, which must be null. Storage for its out-of-line
// data (if it has any) is allocated with `allocator`, which can be null if it
// has none.
void
alia_captured_id_capture(
    alia_captured_id* captured,
    alia_id_view id,
    alia_general_allocator const* allocator);

// Release `captured` (if it isn't null), freeing its storage with `allocator`
// (which must be the one that captured it), and leave it null.
void
alia_captured_id_release(
    alia_captured_id* captured, alia_general_allocator const* allocator);

// Constructors for built-in ID types...

static inline alia_id_view
alia_id_make_i32(int32_t val)
{
    alia_id_view id = {ALIA_ID_TYPE_I32, 0};
    memcpy(id.payload.inline_data, &val, sizeof(int32_t));
    return id;
}

static inline alia_id_view
alia_id_make_u32(uint32_t val)
{
    alia_id_view id = {ALIA_ID_TYPE_U32, 0};
    memcpy(id.payload.inline_data, &val, sizeof(uint32_t));
    return id;
}

static inline alia_id_view
alia_id_make_i64(int64_t val)
{
    alia_id_view id = {ALIA_ID_TYPE_I64, 0};
    memcpy(id.payload.inline_data, &val, sizeof(int64_t));
    return id;
}

static inline alia_id_view
alia_id_make_u64(uint64_t val)
{
    alia_id_view id = {ALIA_ID_TYPE_U64, 0};
    memcpy(id.payload.inline_data, &val, sizeof(uint64_t));
    return id;
}

static inline alia_id_view
alia_id_make_pointer(void const* ptr)
{
    alia_id_view id = {ALIA_ID_TYPE_POINTER, 0};
    memcpy(id.payload.inline_data, &ptr, sizeof(void*));
    return id;
}

static inline alia_id_view
alia_id_make_string_literal(char const* static_text)
{
    return alia_id_make_pointer((void const*) static_text);
}

static inline alia_id_view
alia_id_make_bytes(char const* text, uint32_t length)
{
    alia_id_view id = {ALIA_ID_TYPE_BYTES, length};
    if (length <= ALIA_ID_INLINE_CAPACITY)
    {
        memcpy(id.payload.inline_data, text, length);
    }
    else
    {
        id.size_and_flags |= ALIA_ID_EXTERNAL_FLAG;
        id.payload.external_data = text;
    }
    return id;
}

alia_id_view
alia_id_make_pair(
    alia_id_pair* storage, alia_id_view left, alia_id_view right);

// Construct an external custom ID view.
// `type_id` must be a registered custom type ID.
static inline alia_id_view
alia_id_make_custom_external(uint32_t type_id, void const* data, uint32_t size)
{
    alia_id_view id = {type_id, size | ALIA_ID_EXTERNAL_FLAG};
    id.payload.external_data = data;
    return id;
}

// Construct an inline custom ID view.
// `type_id` must be a registered custom type ID.
static inline alia_id_view
alia_id_make_custom_inline(uint32_t type_id, void const* data, uint32_t size)
{
    ALIA_ASSERT(size <= ALIA_ID_INLINE_CAPACITY);
    alia_id_view id = {type_id, size};
    memcpy(id.payload.inline_data, data, size);
    return id;
}

static inline alia_id_pair const*
alia_id_pair_payload(alia_id_view id)
{
    ALIA_ASSERT(id.type_id == ALIA_ID_TYPE_PAIR);
    return (alia_id_pair const*) id.payload.external_data;
}

static inline alia_id_view
alia_id_pair_left(alia_id_view id)
{
    return alia_id_pair_payload(id)->left;
}

static inline alia_id_view
alia_id_pair_right(alia_id_view id)
{
    return alia_id_pair_payload(id)->right;
}

ALIA_EXTERN_C_END

#endif // ALIA_ABI_BASE_IDS_H
