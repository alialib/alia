#ifndef ALIA_ABI_PRELUDE_H
#define ALIA_ABI_PRELUDE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// C / C++ LINKAGE

#ifdef __cplusplus
#define ALIA_EXTERN_C_BEGIN extern "C" {
#define ALIA_EXTERN_C_END }
#else
#define ALIA_EXTERN_C_BEGIN
#define ALIA_EXTERN_C_END
#endif

// EXPORT / IMPORT

// Define ALIA_BUILD_SHARED when building the Alia shared library.
// Consumers should NOT define this.

// TODO: Sort this out.
#define ALIA_API
// #if defined(_WIN32) || defined(__CYGWIN__)
// #if defined(ALIA_BUILD_SHARED)
// #define ALIA_API __declspec(dllexport)
// #else
// #define ALIA_API __declspec(dllimport)
// #endif
// #else
// #define ALIA_API __attribute__((visibility("default")))
// #endif

// DEBUG / ASSERT

#include <assert.h>

#if defined(NDEBUG)
#define ALIA_ASSERT(expr) ((void) 0)
#else
#define ALIA_ASSERT(expr) assert(expr)
#endif

// DEVELOPMENT BUILDS

// `ALIA_DEVELOPMENT` enables the features that are meant for development
// rather than for release. These are extra checks and extra information for
// tools (e.g., descriptions of things and where they are in the source code).
// It's on by default in debug builds, and it can be defined as 1 to turn it on
// in optimized builds.
//
// It doesn't change the layout of any ABI type, but the inline functions of
// the C++ API depend on it, so all of the C++ code that's linked into one
// program has to agree on it. (The CMake build makes it a public definition of
// the core, so that everything that links to the core does.)
//
// C code doesn't have to agree with the core. If the core has the development
// features on and some C code doesn't, everything still works, but the sites
// and descriptions in that C code are null, so tools can't show them.
//
#ifndef ALIA_DEVELOPMENT
#if defined(NDEBUG)
#define ALIA_DEVELOPMENT 0
#else
#define ALIA_DEVELOPMENT 1
#endif
#endif

// HARDENING

// `ALIA_HARDENED` enables cheap checks that keep a contract violation from
// corrupting memory (e.g., a block that uses more memory than its type
// declares). Unlike the checks under `ALIA_DEVELOPMENT`, these are meant for
// release builds too, so it's on by default in every build. Defining it as 0
// removes them, for applications that would rather trust their own code.
// Most of the checks are in the core, so that has to be done when the core is
// built. Inline substrate uses make their own checks, so it also applies to
// each caller's inline uses. Like `ALIA_DEVELOPMENT`, it doesn't change the
// layout of any ABI type.
#ifndef ALIA_HARDENED
#define ALIA_HARDENED 1
#endif

// INLINING CONTROL

// Ask the compiler to inline a function even where its heuristics wouldn't.
// This is meant for small paths that are taken on every pass (e.g., the path
// through C++ `format` when nothing changed), which otherwise can end up as
// real calls.
#if defined(_MSC_VER)
#define ALIA_ALWAYS_INLINE __forceinline
#else
#define ALIA_ALWAYS_INLINE inline __attribute__((always_inline))
#endif

// Keep the compiler from inlining a function. This is meant for slow paths
// (e.g., recording a block's fields, or reporting a misuse) that are called
// from a fast path, so that the fast path stays small.
#if defined(_MSC_VER)
#define ALIA_NEVER_INLINE __declspec(noinline)
#else
#define ALIA_NEVER_INLINE __attribute__((noinline))
#endif

// BRACED INITIALIZATION

// clang-format off
#ifdef __cplusplus
#  define ALIA_BRACED_INIT(T, ...) T{ __VA_ARGS__ }
#else
#  define ALIA_BRACED_INIT(T, ...) (T){ __VA_ARGS__ }
#endif
// clang-format on

// INLINE C++

// Add C++ interface code inline in a C ABI file.
#ifdef __cplusplus
#define ALIA_INLINE_CPP(ns, code)                                             \
    ALIA_EXTERN_C_END                                                         \
    namespace ns {                                                            \
    code                                                                      \
    }                                                                         \
    ALIA_EXTERN_C_BEGIN
#else
#define ALIA_INLINE_CPP(...)
#endif

// OPERATORS - These are used to define C++ operator overloads for C types.

// Using this tricks clang-format into doing top-level alignment on the macro
// code below.
#define ALIA_CONCAT_BLOCKS(a, b) a b

// Define `==` and `!=` from the function `equal`.
#ifdef __cplusplus
#define ALIA_DEFINE_EQUALITY_OPERATOR_FROM(type, equal)                       \
    ALIA_INLINE_CPP(                                                          \
        alia::operators,                                                      \
        ALIA_CONCAT_BLOCKS(                                                   \
            static inline bool operator==(type a, type b) {                   \
                return equal(a, b);                                           \
            },                                                                \
            static inline bool operator!=(type a, type b) {                   \
                return !equal(a, b);                                          \
            }))
#else
#define ALIA_DEFINE_EQUALITY_OPERATOR_FROM(type, equal)
#endif

// Define `==` and `!=` from the `<type>_equal` function.
#define ALIA_DEFINE_EQUALITY_OPERATOR(type)                                   \
    ALIA_DEFINE_EQUALITY_OPERATOR_FROM(type, type##_equal)

// Define `+` and `+=` from `<type>_add` and `<type>_add_inplace`.
#ifdef __cplusplus
#define ALIA_DEFINE_PLUS_OPERATOR(type)                                       \
    ALIA_INLINE_CPP(                                                          \
        alia::operators,                                                      \
        ALIA_CONCAT_BLOCKS(                                                   \
            static inline type operator+(type a, type b) {                    \
                return type##_add(a, b);                                      \
            },                                                                \
            static inline type& operator+=(type& a, type b) {                 \
                type##_add_inplace(&a, b);                                    \
                return a;                                                     \
            }))
#else
#define ALIA_DEFINE_PLUS_OPERATOR(type)
#endif

// Define `-` and `-=` from `<type>_sub` and `<type>_sub_inplace`.
#ifdef __cplusplus
#define ALIA_DEFINE_MINUS_OPERATOR(type)                                      \
    ALIA_INLINE_CPP(                                                          \
        alia::operators,                                                      \
        ALIA_CONCAT_BLOCKS(                                                   \
            static inline type operator-(type a, type b) {                    \
                return type##_sub(a, b);                                      \
            },                                                                \
            static inline type& operator-=(type& a, type b) {                 \
                type##_sub_inplace(&a, b);                                    \
                return a;                                                     \
            }))
#else
#define ALIA_DEFINE_MINUS_OPERATOR(type)
#endif

// Define `*` and `*=` from `<type>_scale` and `<type>_scale_inplace`.
// Note that this defines `*` with the scalar on both the left and the right.
#ifdef __cplusplus
#define ALIA_DEFINE_SCALE_OPERATOR(type, scalar)                              \
    ALIA_INLINE_CPP(                                                          \
        alia::operators,                                                      \
        ALIA_CONCAT_BLOCKS(                                                   \
            ALIA_CONCAT_BLOCKS(                                               \
                static inline type operator*(type a, scalar b) {              \
                    return type##_scale(a, b);                                \
                },                                                            \
                static inline type operator*(scalar a, type b) {              \
                    return type##_scale(b, a);                                \
                }),                                                           \
            static inline type& operator*=(type& a, scalar b) {               \
                type##_scale_inplace(&a, b);                                  \
                return a;                                                     \
            }))
#else
#define ALIA_DEFINE_SCALE_OPERATOR(type, scalar)
#endif

// OPAQUE OBJECT INITIALIZATION

// `alia_struct_spec` defines the size and alignment of an opaque object.
typedef struct alia_struct_spec
{
    size_t size;
    size_t align;
} alia_struct_spec;

// ALIGNMENT

// `ALIA_MIN_ALIGN` is the global minimum and *default* alignment for all
// allocations done by Alia. All allocations are aligned to at least this
// value, and in the allocation 'fast path', sizes must be a multiple of this
// value.
#define ALIA_MIN_ALIGN (8u)
// `ALIA_MAX_ALIGN` is the global maximum alignment for all allocations done by
// Alia. Allocations are aligned to at most this value.
#define ALIA_MAX_ALIGN (256u)

// Align a value up to a power-of-two.
static inline size_t
alia_align_up(size_t x, size_t a)
{
    return (x + (a - 1)) & ~(a - 1);
}

// Align a value up to the global minimum alignment.
// macro version
#define ALIA_MIN_ALIGNED_SIZE(n)                                              \
    (((n) + ALIA_MIN_ALIGN - 1) & ~(ALIA_MIN_ALIGN - 1))
// function version
static inline size_t
alia_min_aligned_size(size_t n)
{
    return ((n) + ALIA_MIN_ALIGN - 1) & ~(ALIA_MIN_ALIGN - 1);
}

// PREFETCHING

#if defined(__GNUC__) || defined(__clang__)
#define ALIA_PREFETCH_READ_ONLY(ptr)                                          \
    __builtin_prefetch((const void*) (ptr), 0, 3)
#define ALIA_PREFETCH_READ_WRITE(ptr)                                         \
    __builtin_prefetch((const void*) (ptr), 1, 3)
#elif defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <intrin.h>
#define ALIA_PREFETCH_READ_ONLY(ptr)                                          \
    _mm_prefetch((const char*) (ptr), _MM_HINT_T0)
#define ALIA_PREFETCH_READ_WRITE(ptr)                                         \
    _m_prefetchw((volatile const void*) (ptr))
#else
#define ALIA_PREFETCH_READ_ONLY(ptr)
#define ALIA_PREFETCH_READ_WRITE(ptr)
#endif

// COUNTERS - TODO: Move these to a separate file?

typedef int64_t alia_nanosecond_count;

static inline alia_nanosecond_count
alia_nanoseconds(int64_t ns)
{
    return (alia_nanosecond_count) ns;
}

static inline alia_nanosecond_count
alia_milliseconds(int32_t ms)
{
    return (alia_nanosecond_count) ms * 1000000;
}

typedef uint32_t alia_generation_counter;

// FOURCC - Little-endian packing of four ASCII bytes into an uint32_t
#define ALIA_FOURCC(a, b, c, d)                                               \
    ((uint32_t) (uint8_t) (a) | ((uint32_t) (uint8_t) (b) << 8)               \
     | ((uint32_t) (uint8_t) (c) << 16) | ((uint32_t) (uint8_t) (d) << 24))

// MATH - TODO: Move these to a separate file?

static inline float
alia_lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

static inline float
alia_min(float a, float b)
{
    return a < b ? a : b;
}

static inline float
alia_max(float a, float b)
{
    return a < b ? b : a;
}

#endif
