#include <alia/abi/kernel/ids.h>

#include <algorithm>
#include <cinttypes>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>

static alia_id_vtable const* alia_type_vtables[ALIA_MAX_ID_TYPES] = {nullptr};

#ifdef ALIA_THREADSAFE
#include <atomic>
static std::atomic<uint32_t> alia_type_count{ALIA_RESERVED_ID_TYPE_COUNT};
#else
static uint32_t alia_type_count = ALIA_RESERVED_ID_TYPE_COUNT;
#endif

static inline void const*
id_view_get_data(alia_id_view const& id)
{
    switch (id.type_id)
    {
        case ALIA_ID_TYPE_NONE:
        case ALIA_ID_TYPE_UNIT:
            return nullptr;
        case ALIA_ID_TYPE_I32:
        case ALIA_ID_TYPE_U32:
        case ALIA_ID_TYPE_I64:
        case ALIA_ID_TYPE_U64:
        case ALIA_ID_TYPE_POINTER:
            return id.payload.inline_data;
        case ALIA_ID_TYPE_BYTES:
            return (id.size_and_flags & ALIA_ID_EXTERNAL_FLAG)
                     ? id.payload.external_data
                     : id.payload.inline_data;
        case ALIA_ID_TYPE_PAIR:
            return id.payload.external_data;
        default:
            return (id.size_and_flags & ALIA_ID_EXTERNAL_FLAG)
                     ? id.payload.external_data
                     : id.payload.inline_data;
    }
}

static inline uint32_t
id_view_get_size(alia_id_view const& id)
{
    return id.size_and_flags & ~ALIA_ID_EXTERNAL_FLAG;
}

static inline bool
id_view_is_external(alia_id_view const& id)
{
    return (id.size_and_flags & ALIA_ID_EXTERNAL_FLAG) != 0;
}

static inline bool
id_view_is_inline(alia_id_view const& id)
{
    return !id_view_is_external(id);
}

static inline void const*
alia_id_data_ptr(alia_id_view const& id)
{
    return id_view_get_data(id);
}

// Get the vtable of `id`'s type, which must be a custom type.
static inline alia_id_vtable const*
custom_vtable(alia_id_view const& id)
{
    alia_id_vtable const* vt = alia_id_get_vtable(id.type_id);
    ALIA_ASSERT(vt);
    return vt;
}

// Determine whether `id` has out-of-line data.
static inline bool
id_view_has_storage(alia_id_view const& id)
{
    switch (id.type_id)
    {
        case ALIA_ID_TYPE_NONE:
        case ALIA_ID_TYPE_UNIT:
        case ALIA_ID_TYPE_I32:
        case ALIA_ID_TYPE_U32:
        case ALIA_ID_TYPE_I64:
        case ALIA_ID_TYPE_U64:
        case ALIA_ID_TYPE_POINTER:
            return false;
        case ALIA_ID_TYPE_PAIR:
            return true;
        default:
            return id_view_is_external(id);
    }
}

// Round `size` up to a multiple of the storage alignment.
static inline size_t
storage_round_up(size_t size)
{
    return alia_align_up(size, ALIA_ID_STORAGE_ALIGN);
}

// Get the size of the storage that a copy of `id`'s out-of-line data takes.
// The root's data comes first, and each pair's halves follow it, each starting
// at a multiple of the storage alignment.
static size_t
storage_size(alia_id_view const& id)
{
    if (!id_view_has_storage(id))
        return 0;
    if (id.type_id == ALIA_ID_TYPE_PAIR)
    {
        auto const* pair
            = static_cast<alia_id_pair const*>(id.payload.external_data);
        return storage_round_up(sizeof(alia_id_pair))
             + storage_size(pair->left) + storage_size(pair->right);
    }
    return storage_round_up(id_view_get_size(id));
}

// Copy `id` to `*cursor`, advancing `*cursor` past the copy's storage, and
// return a view of the copy.
static alia_id_view
copy_view(alia_id_view id, uint8_t** cursor)
{
    if (!id_view_has_storage(id))
    {
        // Inline custom data is copied bytewise, so its type can't have
        // copy or release hooks.
        ALIA_ASSERT(
            id.type_id < ALIA_RESERVED_ID_TYPE_COUNT
            || (!custom_vtable(id)->copy && !custom_vtable(id)->release));
        return id;
    }
    uint8_t* const dst = *cursor;
    switch (id.type_id)
    {
        case ALIA_ID_TYPE_BYTES: {
            uint32_t const size = id_view_get_size(id);
            std::memcpy(dst, id.payload.external_data, size);
            *cursor += storage_round_up(size);
            break;
        }
        case ALIA_ID_TYPE_PAIR: {
            auto const* src
                = static_cast<alia_id_pair const*>(id.payload.external_data);
            *cursor += storage_round_up(sizeof(alia_id_pair));
            alia_id_view const left = copy_view(src->left, cursor);
            alia_id_view const right = copy_view(src->right, cursor);
            new (dst) alia_id_pair{left, right};
            break;
        }
        default: {
            uint32_t const size = id_view_get_size(id);
            alia_id_vtable const* vt = custom_vtable(id);
            if (vt->copy)
                vt->copy(dst, id.payload.external_data, size);
            else
                std::memcpy(dst, id.payload.external_data, size);
            *cursor += storage_round_up(size);
            break;
        }
    }
    id.payload.external_data = dst;
    return id;
}

// Release what the copy `id` holds (but not its storage).
static void
release_copy(alia_id_view const& id)
{
    if (!id_view_has_storage(id))
        return;
    switch (id.type_id)
    {
        case ALIA_ID_TYPE_BYTES:
            break;
        case ALIA_ID_TYPE_PAIR: {
            auto const* pair
                = static_cast<alia_id_pair const*>(id.payload.external_data);
            release_copy(pair->right);
            release_copy(pair->left);
            break;
        }
        default: {
            alia_id_vtable const* vt = custom_vtable(id);
            if (vt->release)
            {
                vt->release(
                    const_cast<void*>(id.payload.external_data),
                    id_view_get_size(id));
            }
            break;
        }
    }
}

// fast non-cryptographic mixing finalizer (murmur3 fmix32)
static inline uint32_t
alia_hash_fmix32(uint32_t h)
{
    h ^= h >> 16;
    h *= 0x85ebca6bU;
    h ^= h >> 13;
    h *= 0xc2b2ae35U;
    h ^= h >> 16;
    return h;
}

static uint32_t
alia_hash_bytes(void const* data, uint32_t size, uint32_t seed)
{
    uint8_t const* bytes = static_cast<uint8_t const*>(data);
    uint32_t h = seed ^ size;
    for (uint32_t i = 0; i < size; ++i)
    {
        h ^= bytes[i];
        h *= 0x01000193U;
    }
    return alia_hash_fmix32(h);
}

static inline uint32_t
alia_hash_u32(uint32_t value, uint32_t seed)
{
    return alia_hash_fmix32(seed ^ value * 0x9e3779b9U);
}

static inline uint32_t
alia_hash_u64(uint64_t value, uint32_t seed)
{
    return alia_hash_u32(
        static_cast<uint32_t>(value) ^ static_cast<uint32_t>(value >> 32),
        seed);
}

static inline uint32_t
alia_hash_combine(uint32_t h, uint32_t item)
{
    return alia_hash_fmix32(h ^ (item + 0x9e3779b9U + (h << 6) + (h >> 2)));
}

extern "C" uint32_t
alia_id_register_type(alia_id_vtable const* vtable)
{
    ALIA_ASSERT(vtable);
    ALIA_ASSERT(vtable->equals && vtable->hash);
    uint32_t id;
#ifdef ALIA_THREADSAFE
    id = alia_type_count.fetch_add(1, std::memory_order_relaxed);
#else
    id = alia_type_count++;
#endif
    ALIA_ASSERT(id < ALIA_MAX_ID_TYPES);
    alia_type_vtables[id] = vtable;
    return id;
}

extern "C" alia_id_vtable const*
alia_id_get_vtable(uint32_t type_id)
{
    ALIA_ASSERT(
        type_id >= ALIA_RESERVED_ID_TYPE_COUNT && type_id < ALIA_MAX_ID_TYPES);
    return alia_type_vtables[type_id];
}

extern "C" bool
alia_id_equal(alia_id_view a, alia_id_view b)
{
    if (a.type_id != b.type_id || a.size_and_flags != b.size_and_flags)
        return false;

    switch (a.type_id)
    {
        case ALIA_ID_TYPE_NONE:
        case ALIA_ID_TYPE_UNIT:
            return true;

        case ALIA_ID_TYPE_I32:
        case ALIA_ID_TYPE_U32:
            return *reinterpret_cast<const uint32_t*>(a.payload.inline_data)
                == *reinterpret_cast<const uint32_t*>(b.payload.inline_data);

        case ALIA_ID_TYPE_I64:
        case ALIA_ID_TYPE_U64:
            return *reinterpret_cast<const uint64_t*>(a.payload.inline_data)
                == *reinterpret_cast<const uint64_t*>(b.payload.inline_data);

        case ALIA_ID_TYPE_POINTER:
            return *reinterpret_cast<const uintptr_t*>(a.payload.inline_data)
                == *reinterpret_cast<const uintptr_t*>(b.payload.inline_data);

        case ALIA_ID_TYPE_BYTES: {
            uint32_t const size = id_view_get_size(a);
            bool const is_external = id_view_is_external(a);
            void const* a_data = is_external ? a.payload.external_data
                                             : a.payload.inline_data;
            void const* b_data = is_external ? b.payload.external_data
                                             : b.payload.inline_data;
            return std::memcmp(a_data, b_data, size) == 0;
        }

        case ALIA_ID_TYPE_PAIR: {
            alia_id_pair const* a_pair
                = static_cast<alia_id_pair const*>(a.payload.external_data);
            alia_id_pair const* b_pair
                = static_cast<alia_id_pair const*>(b.payload.external_data);
            return alia_id_equal(a_pair->left, b_pair->left)
                && alia_id_equal(a_pair->right, b_pair->right);
        }

        default: {
            uint32_t const size = id_view_get_size(a);
            bool const is_external = id_view_is_external(a);
            void const* a_data = is_external ? a.payload.external_data
                                             : a.payload.inline_data;
            void const* b_data = is_external ? b.payload.external_data
                                             : b.payload.inline_data;
            alia_id_vtable const* vt = alia_id_get_vtable(a.type_id);
            ALIA_ASSERT(vt && vt->equals);
            return vt->equals(a_data, b_data, size);
        }
    }
}

extern "C" uint32_t
alia_id_hash(alia_id_view id)
{
    uint32_t const size = id_view_get_size(id);
    switch (id.type_id)
    {
        case ALIA_ID_TYPE_NONE:
            return 0u;

        case ALIA_ID_TYPE_UNIT:
            return 0x9e3779b9U;

        case ALIA_ID_TYPE_I32:
        case ALIA_ID_TYPE_U32: {
            uint32_t value;
            std::memcpy(&value, id.payload.inline_data, sizeof(value));
            return alia_hash_u32(value, 0x5d65b59eU);
        }

        case ALIA_ID_TYPE_I64:
        case ALIA_ID_TYPE_U64: {
            uint64_t value;
            std::memcpy(&value, id.payload.inline_data, sizeof(value));
            return alia_hash_u64(value, 0x1f123bb5U);
        }

        case ALIA_ID_TYPE_POINTER: {
            uintptr_t value;
            std::memcpy(&value, id.payload.inline_data, sizeof(value));
            if (sizeof(uintptr_t) == sizeof(uint64_t))
                return alia_hash_u64(
                    static_cast<uint64_t>(value), 0xbeef31c7U);
            else
                return alia_hash_u32(
                    static_cast<uint32_t>(value), 0xbeef31c7U);
        }

        case ALIA_ID_TYPE_BYTES:
            return alia_hash_bytes(alia_id_data_ptr(id), size, 0x6a09e667U);

        case ALIA_ID_TYPE_PAIR: {
            alia_id_pair const* pair
                = static_cast<alia_id_pair const*>(id.payload.external_data);
            uint32_t h = alia_hash_u32(ALIA_ID_TYPE_PAIR, 0x3c6ef372U);
            h = alia_hash_combine(h, alia_id_hash(pair->left));
            return alia_hash_combine(h, alia_id_hash(pair->right));
        }

        default: {
            alia_id_vtable const* vt = alia_id_get_vtable(id.type_id);
            ALIA_ASSERT(vt && vt->hash);
            return alia_hash_combine(
                alia_hash_u32(id.type_id, 0xa54ff53aU),
                vt->hash(alia_id_data_ptr(id), size));
        }
    }
}

extern "C" size_t
alia_id_storage_size(alia_id_view id)
{
    return storage_size(id);
}

extern "C" alia_id_view
alia_id_copy_into(alia_id_view id, void* storage, size_t size)
{
    ALIA_ASSERT(size >= storage_size(id));
    ALIA_ASSERT(
        (reinterpret_cast<uintptr_t>(storage) & (ALIA_ID_STORAGE_ALIGN - 1))
        == 0);
    (void) size;
    uint8_t* cursor = static_cast<uint8_t*>(storage);
    return copy_view(id, &cursor);
}

extern "C" void
alia_id_release_copy(alia_id_view copy)
{
    release_copy(copy);
}

extern "C" void
alia_captured_id_capture(
    alia_captured_id* captured,
    alia_id_view id,
    alia_general_allocator const* allocator)
{
    ALIA_ASSERT(captured && alia_captured_id_is_null(captured));
    size_t const size = storage_size(id);
    void* storage = nullptr;
    if (size != 0)
    {
        ALIA_ASSERT(allocator);
        storage = allocator->alloc(
            allocator->user_data, size, ALIA_ID_STORAGE_ALIGN);
        ALIA_ASSERT(storage);
    }
    uint8_t* cursor = static_cast<uint8_t*>(storage);
    captured->view = copy_view(id, &cursor);
}

extern "C" void
alia_captured_id_release(
    alia_captured_id* captured, alia_general_allocator const* allocator)
{
    ALIA_ASSERT(captured);
    alia_id_view const& view = captured->view;
    release_copy(view);
    // The storage begins with the root's data.
    size_t const size = storage_size(view);
    if (size != 0)
    {
        ALIA_ASSERT(allocator);
        allocator->free(
            allocator->user_data,
            const_cast<void*>(view.payload.external_data),
            size,
            ALIA_ID_STORAGE_ALIGN);
    }
    *captured = alia_captured_id_null();
}

extern "C" alia_id_view
alia_id_make_pair(alia_id_pair* storage, alia_id_view left, alia_id_view right)
{
    ALIA_ASSERT(storage);
    storage->left = left;
    storage->right = right;
    alia_id_view id = {ALIA_ID_TYPE_PAIR, 0};
    id.payload.external_data = storage;
    return id;
}

namespace {

// a buffer that a description is written into - It counts the length of the
// whole description, even when the buffer is too small to hold it.
struct id_formatter
{
    char* buffer;
    size_t capacity;
    size_t length;
};

void
append(id_formatter& f, char const* format, ...)
{
    va_list args;
    va_start(args, format);
    size_t const offset = (std::min) (f.length, f.capacity);
    int const n = std::vsnprintf(
        f.capacity != 0 ? f.buffer + offset : nullptr,
        f.capacity - offset,
        format,
        args);
    va_end(args);
    if (n > 0)
        f.length += static_cast<size_t>(n);
}

void
format_id(id_formatter& f, alia_id_view const& id)
{
    void const* const data = id_view_get_data(id);
    switch (id.type_id)
    {
        case ALIA_ID_TYPE_NONE:
            append(f, "none");
            break;
        case ALIA_ID_TYPE_UNIT:
            append(f, "unit");
            break;
        // Numbers and pointers are prefixed with their types, since the
        // same digits can come from different kinds of ID.
        case ALIA_ID_TYPE_I32: {
            int32_t value;
            std::memcpy(&value, data, sizeof(value));
            append(f, "i32 %" PRId32, value);
            break;
        }
        case ALIA_ID_TYPE_U32: {
            uint32_t value;
            std::memcpy(&value, data, sizeof(value));
            append(f, "u32 %" PRIu32, value);
            break;
        }
        case ALIA_ID_TYPE_I64: {
            int64_t value;
            std::memcpy(&value, data, sizeof(value));
            append(f, "i64 %" PRId64, value);
            break;
        }
        case ALIA_ID_TYPE_U64: {
            uint64_t value;
            std::memcpy(&value, data, sizeof(value));
            append(f, "u64 %" PRIu64, value);
            break;
        }
        case ALIA_ID_TYPE_POINTER: {
            // `%p` is spelled differently on each platform, so the address
            // is printed as a hexadecimal number.
            void const* value;
            std::memcpy(&value, data, sizeof(value));
            append(
                f,
                "ptr 0x%" PRIxMAX,
                static_cast<uintmax_t>(reinterpret_cast<uintptr_t>(value)));
            break;
        }
        case ALIA_ID_TYPE_BYTES: {
            // Bytes are usually text, so they're shown as a string, with
            // anything that isn't printable escaped.
            auto const* bytes = static_cast<unsigned char const*>(data);
            uint32_t const size = id_view_get_size(id);
            append(f, "\"");
            for (uint32_t i = 0; i != size; ++i)
            {
                unsigned char const c = bytes[i];
                if (c == '"' || c == '\\')
                    append(f, "\\%c", c);
                else if (c >= 0x20 && c < 0x7f)
                    append(f, "%c", c);
                else
                    append(f, "\\x%02x", c);
            }
            append(f, "\"");
            break;
        }
        case ALIA_ID_TYPE_PAIR: {
            auto const* pair = static_cast<alia_id_pair const*>(data);
            append(f, "(");
            format_id(f, pair->left);
            append(f, ", ");
            format_id(f, pair->right);
            append(f, ")");
            break;
        }
        default:
            append(
                f,
                "<type %" PRIu32 ", %" PRIu32 " bytes>",
                id.type_id,
                id_view_get_size(id));
            break;
    }
}

} // namespace

extern "C" size_t
alia_id_format(alia_id_view id, char* buffer, size_t capacity)
{
    ALIA_ASSERT(buffer || capacity == 0);
    id_formatter f{.buffer = buffer, .capacity = capacity, .length = 0};
    format_id(f, id);
    return f.length;
}
