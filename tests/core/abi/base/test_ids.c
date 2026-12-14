#include <alia/abi/base/ids.h>
#include <alia/abi/base/introspection.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_MSC_VER)
#include <malloc.h>
#endif

// Acutest main is provided by `tests/core/abi/runner.c`.
#define TEST_NO_MAIN
#include "acutest.h"

static void*
aligned_alloc_portable(size_t align, size_t size)
{
#if defined(_MSC_VER)
    return _aligned_malloc(size, align);
#else
    size_t rounded = (size + align - 1u) / align * align;
    return aligned_alloc(align, rounded);
#endif
}

static void
aligned_free_portable(void* p)
{
#if defined(_MSC_VER)
    _aligned_free(p);
#else
    free(p);
#endif
}

// number of allocations that `test_allocator` has made and not freed
static int g_live_allocations;

static void*
counting_alloc(void* user_data, size_t size, size_t alignment)
{
    (void) user_data;
    ++g_live_allocations;
    return aligned_alloc_portable(alignment, size);
}

static void
counting_free(void* user_data, void* ptr, size_t size, size_t alignment)
{
    (void) user_data;
    (void) size;
    (void) alignment;
    --g_live_allocations;
    aligned_free_portable(ptr);
}

static alia_general_allocator const test_allocator
    = {.alloc = counting_alloc, .free = counting_free, .user_data = NULL};

typedef struct custom_payload
{
    uint32_t a;
    uint32_t b;
    uint32_t c;
} custom_payload;

// numbers of copies that the custom type's hooks have made and released
static int g_custom_copy_count;
static int g_custom_release_count;

static uint32_t
hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static bool
custom_equals(void const* a_data, void const* b_data, uint32_t size)
{
    return size == sizeof(custom_payload)
        && memcmp(a_data, b_data, sizeof(custom_payload)) == 0;
}

static uint32_t
custom_hash(void const* data, uint32_t size)
{
    custom_payload const* payload = (custom_payload const*) data;
    uint32_t h = 0x1234abcdu ^ size;
    h = hash_u32(h ^ payload->a);
    h = hash_u32(h ^ payload->b);
    h = hash_u32(h ^ payload->c);
    return h;
}

static void
custom_copy(void* dst, void const* src, uint32_t size)
{
    TEST_CHECK(((uintptr_t) dst & (ALIA_ID_STORAGE_ALIGN - 1)) == 0);
    memcpy(dst, src, (size_t) size);
    ++g_custom_copy_count;
}

static void
custom_release(void* payload, uint32_t size)
{
    (void) payload;
    (void) size;
    ++g_custom_release_count;
}

static alia_id_vtable const custom_vtable
    = {.equals = custom_equals,
       .hash = custom_hash,
       .copy = custom_copy,
       .release = custom_release};

typedef struct small_custom_payload
{
    uint32_t a;
    uint16_t b;
    uint16_t c;
} small_custom_payload;

static bool
small_custom_equals(void const* a_data, void const* b_data, uint32_t size)
{
    return size == sizeof(small_custom_payload)
        && memcmp(a_data, b_data, sizeof(small_custom_payload)) == 0;
}

static uint32_t
small_custom_hash(void const* data, uint32_t size)
{
    small_custom_payload const* payload = (small_custom_payload const*) data;
    uint32_t h = 0x9e3779b9u ^ size;
    h = hash_u32(h ^ payload->a);
    h = hash_u32(h ^ payload->b);
    h = hash_u32(h ^ payload->c);
    return h;
}

// Report a small custom ID's value (its first member) and its other members
// as details.
static void
small_custom_describe(
    void const* data, uint32_t size, alia_value_sink const* sink)
{
    small_custom_payload const* payload = (small_custom_payload const*) data;
    (void) size;
    alia_report_uint(sink, NULL, payload->a);
    alia_report_uint(sink, "b", payload->b);
    alia_report_uint(sink, "c", payload->c);
}

// module of the small custom type
static alia_module const test_module = {.name = "test"};

// a custom type whose data is inline, so it has no copy or release hooks -
// It's named and describes its values, while the other custom type does
// neither.
static alia_id_vtable const small_custom_vtable
    = {.equals = small_custom_equals,
       .hash = small_custom_hash,
       .module = &test_module,
       .name = "small",
       .describe = small_custom_describe};

// Register the custom types (once) and get their type IDs.
static uint32_t
custom_type(void)
{
    static uint32_t type_id = 0;
    if (type_id == 0)
        type_id = alia_id_register_type(&custom_vtable);
    return type_id;
}

static uint32_t
small_custom_type(void)
{
    static uint32_t type_id = 0;
    if (type_id == 0)
        type_id = alia_id_register_type(&small_custom_vtable);
    return type_id;
}

static void
test_builtin_constructors_and_matchers(void)
{
    int dummy = 0;
    char const small[] = "abc";
    char const large[] = "abcdefghijk";

    alia_id_view i32 = alia_id_make_i32(-17);
    TEST_CHECK(alia_id_equal(i32, alia_id_make_i32(-17)));
    TEST_CHECK(!alia_id_equal(i32, alia_id_make_i32(-18)));

    alia_id_view u32 = alia_id_make_u32(123u);
    TEST_CHECK(alia_id_equal(u32, alia_id_make_u32(123u)));
    TEST_CHECK(!alia_id_equal(u32, alia_id_make_u32(124u)));

    alia_id_view i64 = alia_id_make_i64(-9000000000ll);
    TEST_CHECK(alia_id_equal(i64, alia_id_make_i64(-9000000000ll)));

    alia_id_view u64 = alia_id_make_u64(9000000000ull);
    TEST_CHECK(alia_id_equal(u64, alia_id_make_u64(9000000000ull)));

    alia_id_view ptr = alia_id_make_pointer(&dummy);
    TEST_CHECK(alia_id_equal(ptr, alia_id_make_pointer(&dummy)));
    TEST_CHECK(i32.size_and_flags == 0);
    TEST_CHECK(u64.size_and_flags == 0);
    TEST_CHECK(ptr.size_and_flags == 0);

    alia_id_view bytes_inline = alia_id_make_bytes(small, 3u);
    TEST_CHECK((bytes_inline.size_and_flags & ALIA_ID_EXTERNAL_FLAG) == 0);
    TEST_CHECK(alia_id_equal(bytes_inline, alia_id_make_bytes(small, 3u)));

    alia_id_view bytes_external = alia_id_make_bytes(large, 11u);
    TEST_CHECK((bytes_external.size_and_flags & ALIA_ID_EXTERNAL_FLAG) != 0);
    TEST_CHECK(alia_id_equal(bytes_external, alia_id_make_bytes(large, 11u)));
}

static void
test_null_ids(void)
{
    alia_id_view null_view = alia_id_null();
    TEST_CHECK(alia_id_is_null(null_view));
    TEST_CHECK(null_view.type_id == ALIA_ID_TYPE_NONE);
    TEST_CHECK(null_view.size_and_flags == 0);
    TEST_CHECK(alia_id_hash(null_view) == 0u);
    TEST_CHECK(alia_id_equal(null_view, alia_id_null()));

    alia_captured_id null_cap = alia_captured_id_null();
    TEST_CHECK(alia_captured_id_is_null(&null_cap));
    TEST_CHECK(null_cap.view.type_id == ALIA_ID_TYPE_NONE);

    // Capturing a null ID needs no storage (or allocator), and releasing a
    // null captured ID does nothing.
    TEST_CHECK(alia_id_storage_size(null_view) == 0);
    alia_captured_id_capture(&null_cap, null_view, NULL);
    TEST_CHECK(alia_captured_id_is_null(&null_cap));
    alia_captured_id_release(&null_cap, NULL);
    TEST_CHECK(alia_captured_id_is_null(&null_cap));
}

static void
test_unit_ids(void)
{
    alia_id_view unit_view = alia_id_unit();
    TEST_CHECK(alia_id_is_unit(unit_view));
    TEST_CHECK(!alia_id_is_null(unit_view));
    TEST_CHECK(unit_view.type_id == ALIA_ID_TYPE_UNIT);
    TEST_CHECK(alia_id_equal(unit_view, alia_id_unit()));
    TEST_CHECK(!alia_id_equal(unit_view, alia_id_null()));
    TEST_CHECK(alia_id_hash(unit_view) != 0u);
    TEST_CHECK(alia_id_hash(unit_view) != alia_id_hash(alia_id_null()));

    TEST_CHECK(alia_id_storage_size(unit_view) == 0);
    alia_captured_id captured = alia_captured_id_null();
    alia_captured_id_capture(&captured, unit_view, NULL);
    TEST_CHECK(alia_id_is_unit(captured.view));
    alia_captured_id_release(&captured, NULL);
    TEST_CHECK(alia_captured_id_is_null(&captured));
}

static void
test_equality_and_hash_for_builtin_ids(void)
{
    char const value_a[] = "abcdefghijk";
    char const value_b[] = "abcdefghijk";
    char const value_c[] = "abcxefghijk";

    alia_id_view a = alia_id_make_u64(42u);
    alia_id_view b = alia_id_make_u64(42u);
    alia_id_view c = alia_id_make_u64(43u);
    TEST_CHECK(alia_id_equal(a, b));
    TEST_CHECK(!alia_id_equal(a, c));
    TEST_CHECK(alia_id_hash(a) == alia_id_hash(b));

    alia_id_view bytes1 = alia_id_make_bytes(value_a, 11u);
    alia_id_view bytes2 = alia_id_make_bytes(value_b, 11u);
    alia_id_view bytes3 = alia_id_make_bytes(value_c, 11u);
    TEST_CHECK(alia_id_equal(bytes1, bytes2));
    TEST_CHECK(!alia_id_equal(bytes1, bytes3));
    TEST_CHECK(alia_id_hash(bytes1) == alia_id_hash(bytes2));
}

static alia_id_view
make_three_leaf_tree(
    alia_id_pair* ab_storage,
    alia_id_pair* root_storage,
    alia_id_view first,
    alia_id_view second,
    alia_id_view third)
{
    return alia_id_make_pair(
        root_storage, alia_id_make_pair(ab_storage, first, second), third);
}

static void
test_pair_equality_and_hash(void)
{
    alia_id_pair ab_a, root_a;
    alia_id_pair ab_b, root_b;
    alia_id_pair ab_c, root_c;

    alia_id_view a = make_three_leaf_tree(
        &ab_a,
        &root_a,
        alia_id_make_i32(1),
        alia_id_make_u32(2),
        alia_id_make_u64(3));
    alia_id_view b = make_three_leaf_tree(
        &ab_b,
        &root_b,
        alia_id_make_i32(1),
        alia_id_make_u32(2),
        alia_id_make_u64(3));
    alia_id_view c = make_three_leaf_tree(
        &ab_c,
        &root_c,
        alia_id_make_u32(2),
        alia_id_make_i32(1),
        alia_id_make_u64(3));

    TEST_CHECK(alia_id_equal(a, b));
    TEST_CHECK(!alia_id_equal(a, c));
    TEST_CHECK(alia_id_hash(a) == alia_id_hash(b));
    TEST_CHECK(alia_id_hash(a) != alia_id_hash(c));
}

static void
test_pair_tree_shape(void)
{
    alia_id_view a = alia_id_make_i32(1);
    alia_id_view b = alia_id_make_u32(2);
    alia_id_view c = alia_id_make_u64(3);

    alia_id_pair ab_left_deep, root_left_deep;
    alia_id_view left_deep = alia_id_make_pair(
        &root_left_deep, alia_id_make_pair(&ab_left_deep, a, b), c);

    alia_id_pair bc_right_deep, root_right_deep;
    alia_id_view right_deep = alia_id_make_pair(
        &root_right_deep, a, alia_id_make_pair(&bc_right_deep, b, c));

    TEST_CHECK(!alia_id_equal(left_deep, right_deep));
    TEST_CHECK(alia_id_hash(left_deep) != alia_id_hash(right_deep));
}

static void
test_hash_bucket_spread_for_sequential_values(void)
{
    enum
    {
        bucket_count = 64,
        sample_count = 512
    };
    uint16_t buckets[bucket_count];
    uint32_t used = 0;
    uint32_t max_bucket = 0;

    memset(buckets, 0, sizeof(buckets));
    for (uint32_t i = 0; i < sample_count; ++i)
    {
        alia_id_view id = alia_id_make_u32(i);
        uint32_t bucket = alia_id_hash(id) % bucket_count;
        buckets[bucket]++;
    }

    for (uint32_t i = 0; i < bucket_count; ++i)
    {
        if (buckets[i] > 0)
            used++;
        if (buckets[i] > max_bucket)
            max_bucket = buckets[i];
    }

    TEST_CHECK(used >= 48);
    TEST_CHECK(max_bucket <= 24);
}

// Check that `alia_id_equal_inline` agrees with `alia_id_equal` on
// `a` and `b`, and that they're equal iff `expected`.
static void
check_inline_equality(alia_id_view a, alia_id_view b, bool expected)
{
    TEST_CHECK(alia_id_equal(a, b) == expected);
    TEST_CHECK(alia_id_equal_inline(a, b) == expected);
}

static void
test_inline_equality(void)
{
    char const long_a[] = "abcdefghijk";
    char const long_b[] = "abcdefghijk";
    alia_id_pair pair_a, pair_b;

    check_inline_equality(alia_id_null(), alia_id_null(), true);
    check_inline_equality(alia_id_null(), alia_id_unit(), false);
    check_inline_equality(alia_id_make_i32(5), alia_id_make_i32(5), true);
    check_inline_equality(alia_id_make_i32(5), alia_id_make_i32(6), false);
    // The same bits in different types aren't equal.
    check_inline_equality(alia_id_make_i32(5), alia_id_make_u32(5u), false);
    check_inline_equality(
        alia_id_make_u64(1ull << 40), alia_id_make_u64(1ull << 40), true);
    check_inline_equality(
        alia_id_make_bytes("abc", 3u), alia_id_make_bytes("abc", 3u), true);
    check_inline_equality(
        alia_id_make_bytes("abc", 3u), alia_id_make_bytes("abd", 3u), false);
    check_inline_equality(
        alia_id_make_bytes("abc", 3u), alia_id_make_bytes("abc", 2u), false);
    // IDs with out-of-line data are compared out of line.
    check_inline_equality(
        alia_id_make_bytes(long_a, 11u),
        alia_id_make_bytes(long_b, 11u),
        true);
    check_inline_equality(
        alia_id_make_pair(&pair_a, alia_id_make_i32(1), alia_id_make_i32(2)),
        alia_id_make_pair(&pair_b, alia_id_make_i32(1), alia_id_make_i32(2)),
        true);
}

static void
test_storage_size(void)
{
    char const external_bytes[] = "abcdefghijk";
    size_t const pair_size = (sizeof(alia_id_pair) + ALIA_ID_STORAGE_ALIGN - 1)
                           / ALIA_ID_STORAGE_ALIGN * ALIA_ID_STORAGE_ALIGN;

    // IDs that fit in their views need no storage.
    TEST_CHECK(alia_id_storage_size(alia_id_make_u64(7u)) == 0);
    TEST_CHECK(alia_id_storage_size(alia_id_make_bytes("abc", 3u)) == 0);

    // Sizes are rounded up to the storage alignment, so that a pair's halves
    // both start aligned.
    TEST_CHECK(
        alia_id_storage_size(alia_id_make_bytes(external_bytes, 11u)) == 16u);
    alia_id_pair inner, outer;
    alia_id_view const id = alia_id_make_pair(
        &outer,
        alia_id_make_pair(
            &inner,
            alia_id_make_bytes(external_bytes, 11u),
            alia_id_make_i32(1)),
        alia_id_make_bytes(external_bytes, 9u));
    TEST_CHECK(alia_id_storage_size(id) == pair_size * 2 + 16u + 16u);
}

static void
test_capture_bytes_and_pair(void)
{
    char external_bytes[] = "abcdefghijk";
    g_live_allocations = 0;

    // A long string is copied into an allocation of its own, which the
    // captured view points to.
    alia_id_view const transient_bytes
        = alia_id_make_bytes(external_bytes, 11u);
    alia_captured_id cap = alia_captured_id_null();
    alia_captured_id_capture(&cap, transient_bytes, &test_allocator);
    TEST_CHECK(g_live_allocations == 1);
    TEST_CHECK(alia_id_equal(transient_bytes, cap.view));
    TEST_CHECK(cap.view.payload.external_data != external_bytes);
    // Changing the original doesn't change the captured ID.
    external_bytes[0] = 'A';
    TEST_CHECK(!alia_id_equal(transient_bytes, cap.view));
    alia_captured_id_release(&cap, &test_allocator);
    TEST_CHECK(g_live_allocations == 0);
    TEST_CHECK(alia_captured_id_is_null(&cap));

    // A pair and its halves share one allocation, which begins with the
    // root's data.
    alia_id_pair pair_storage;
    alia_id_view const transient_pair = alia_id_make_pair(
        &pair_storage,
        alia_id_make_i32(7),
        alia_id_make_bytes(external_bytes, 11u));
    alia_captured_id_capture(&cap, transient_pair, &test_allocator);
    TEST_CHECK(g_live_allocations == 1);
    TEST_CHECK(alia_id_equal(transient_pair, cap.view));
    TEST_CHECK(cap.view.payload.external_data != &pair_storage);
    alia_id_pair const* captured_pair = alia_id_pair_payload(cap.view);
    uint8_t const* const storage = (uint8_t const*) captured_pair;
    uint8_t const* const right_data
        = (uint8_t const*) captured_pair->right.payload.external_data;
    TEST_CHECK(right_data > storage);
    TEST_CHECK(
        right_data + 11u <= storage + alia_id_storage_size(transient_pair));
    alia_captured_id_release(&cap, &test_allocator);
    TEST_CHECK(g_live_allocations == 0);
}

static void
test_copy_into(void)
{
    char const external_bytes[] = "abcdefghijk";
    alia_id_pair pair_storage;
    alia_id_view const id = alia_id_make_pair(
        &pair_storage,
        alia_id_make_bytes(external_bytes, 11u),
        alia_id_make_u32(3u));

    // A copy can live in storage that the caller provides.
    size_t const size = alia_id_storage_size(id);
    void* storage = aligned_alloc_portable(ALIA_ID_STORAGE_ALIGN, size);
    TEST_ASSERT(storage != NULL);
    alia_id_view const copy = alia_id_copy_into(id, storage, size);
    TEST_CHECK(copy.payload.external_data == storage);
    TEST_CHECK(alia_id_equal(copy, id));
    TEST_CHECK(alia_id_hash(copy) == alia_id_hash(id));
    alia_id_release_copy(copy);
    aligned_free_portable(storage);

    // An ID without out-of-line data is its own copy.
    alia_id_view const small = alia_id_make_i64(-5);
    alia_id_view const small_copy = alia_id_copy_into(small, NULL, 0);
    TEST_CHECK(memcmp(&small, &small_copy, sizeof(small)) == 0);
}

static void
test_custom_type_copy_and_release(void)
{
    uint32_t const type_id = custom_type();
    TEST_ASSERT(type_id >= ALIA_RESERVED_ID_TYPE_COUNT);
    TEST_CHECK(alia_id_get_vtable(type_id) == &custom_vtable);
    g_custom_copy_count = 0;
    g_custom_release_count = 0;
    g_live_allocations = 0;

    custom_payload p1 = {1u, 2u, 3u};
    custom_payload p2 = {1u, 2u, 3u};
    custom_payload p3 = {1u, 2u, 4u};

    alia_id_view id1
        = alia_id_make_custom_external(type_id, &p1, sizeof(custom_payload));
    alia_id_view id2
        = alia_id_make_custom_external(type_id, &p2, sizeof(custom_payload));
    alia_id_view id3
        = alia_id_make_custom_external(type_id, &p3, sizeof(custom_payload));

    TEST_CHECK(alia_id_equal(id1, id2));
    TEST_CHECK(!alia_id_equal(id1, id3));
    TEST_CHECK(alia_id_hash(id1) == alia_id_hash(id2));
    TEST_CHECK(alia_id_storage_size(id1) == 16u);

    // Capturing a custom ID copies its data with the type's hook, and
    // releasing it runs the type's release hook.
    alia_captured_id cap = alia_captured_id_null();
    alia_captured_id_capture(&cap, id1, &test_allocator);
    TEST_CHECK(g_custom_copy_count == 1);
    TEST_CHECK(g_live_allocations == 1);
    TEST_CHECK(alia_id_equal(id1, cap.view));
    TEST_CHECK(g_custom_release_count == 0);
    alia_captured_id_release(&cap, &test_allocator);
    TEST_CHECK(g_custom_release_count == 1);
    TEST_CHECK(g_live_allocations == 0);

    // In a pair, each custom half is copied and released.
    alia_id_pair pair_storage;
    alia_id_view const pair = alia_id_make_pair(&pair_storage, id1, id3);
    alia_captured_id_capture(&cap, pair, &test_allocator);
    TEST_CHECK(g_custom_copy_count == 3);
    TEST_CHECK(alia_id_equal(pair, cap.view));
    alia_captured_id_release(&cap, &test_allocator);
    TEST_CHECK(g_custom_release_count == 3);
    TEST_CHECK(g_live_allocations == 0);
}

static void
test_custom_inline_constructor(void)
{
    uint32_t const type_id = small_custom_type();
    TEST_ASSERT(type_id >= ALIA_RESERVED_ID_TYPE_COUNT);

    small_custom_payload p1 = {1u, 2u, 3u};
    small_custom_payload p2 = {1u, 2u, 3u};
    small_custom_payload p3 = {1u, 2u, 4u};

    alia_id_view id1 = alia_id_make_custom_inline(
        type_id, &p1, sizeof(small_custom_payload));
    alia_id_view id2 = alia_id_make_custom_inline(
        type_id, &p2, sizeof(small_custom_payload));
    alia_id_view id3 = alia_id_make_custom_inline(
        type_id, &p3, sizeof(small_custom_payload));

    TEST_CHECK(alia_id_equal(id1, id2));
    TEST_CHECK(!alia_id_equal(id1, id3));
    TEST_CHECK(alia_id_equal_inline(id1, id2));
    TEST_CHECK(alia_id_hash(id1) == alia_id_hash(id2));

    // Inline data is captured in the view, without storage.
    TEST_CHECK(alia_id_storage_size(id1) == 0);
    alia_captured_id cap = alia_captured_id_null();
    alia_captured_id_capture(&cap, id1, NULL);
    TEST_CHECK(alia_id_equal(cap.view, id1));
    alia_captured_id_release(&cap, NULL);
}

// Check that `id` is formatted (with `flags`) as `expected`.
static void
check_format(alia_id_view id, alia_format_flags flags, char const* expected)
{
    char buffer[64];
    size_t const length = alia_id_format(id, flags, buffer, sizeof(buffer));
    TEST_CHECK(strcmp(buffer, expected) == 0);
    TEST_MSG("formatted: %s, expected: %s", buffer, expected);
    TEST_CHECK(length == strlen(expected));
}

static void
test_format(void)
{
    alia_format_flags const typed = ALIA_FORMAT_ID_TYPES;
    check_format(alia_id_null(), typed, "none");
    check_format(alia_id_unit(), typed, "unit");
    check_format(alia_id_make_i32(-7), typed, "i32 -7");
    check_format(alia_id_make_u32(7u), typed, "u32 7");
    check_format(alia_id_make_i64(-8), typed, "i64 -8");
    check_format(alia_id_make_u64(12345u), typed, "u64 12345");
    check_format(alia_id_make_pointer((void*) 0x19cc), typed, "ptr 0x19cc");
    check_format(alia_id_make_bytes("row", 3), typed, "\"row\"");
    // Long strings are stored externally.
    check_format(
        alia_id_make_bytes("a longer \"name\"", 15),
        typed,
        "\"a longer \\\"name\\\"\"");
    check_format(alia_id_make_bytes("\n", 1), typed, "\"\\x0a\"");

    alia_id_pair pair;
    alia_id_view const pair_id = alia_id_make_pair(
        &pair, alia_id_make_i32(1), alia_id_make_bytes("x", 1));
    check_format(pair_id, typed, "(i32 1, \"x\")");

    // Without the flag, numbers and pointers have no types.
    check_format(alia_id_make_i32(-7), 0, "-7");
    check_format(alia_id_make_u64(12345u), 0, "12345");
    check_format(alia_id_make_pointer((void*) 0x19cc), 0, "0x19cc");
    check_format(pair_id, 0, "(1, \"x\")");

    // A small buffer gets as much as fits, and the whole length is returned.
    char small[4];
    size_t const length
        = alia_id_format(alia_id_make_u64(123456u), typed, small, 4);
    TEST_CHECK(length == 10);
    TEST_CHECK(strcmp(small, "u64") == 0);
    TEST_CHECK(alia_id_format(alia_id_make_u64(42u), typed, NULL, 0) == 6);

    // A custom ID is shown with its type's module and name and the value
    // that the type describes.
    small_custom_payload const small_value = {7u, 2u, 3u};
    check_format(
        alia_id_make_custom_inline(
            small_custom_type(), &small_value, sizeof(small_value)),
        typed,
        "test / small(7)");
    // A custom type that has neither is shown by its number and its size.
    custom_payload const value = {1u, 2u, 3u};
    char expected[32];
    snprintf(expected, sizeof(expected), "<type %u>(12 bytes)", custom_type());
    check_format(
        alia_id_make_custom_external(custom_type(), &value, sizeof(value)),
        typed,
        expected);
}

void
ids_tests(void)
{
    test_null_ids();
    test_unit_ids();
    test_builtin_constructors_and_matchers();
    test_equality_and_hash_for_builtin_ids();
    test_pair_equality_and_hash();
    test_pair_tree_shape();
    test_hash_bucket_spread_for_sequential_values();
    test_inline_equality();
    test_storage_size();
    test_capture_bytes_and_pair();
    test_copy_into();
    test_custom_type_copy_and_release();
    test_custom_inline_constructor();
    test_format();
}
