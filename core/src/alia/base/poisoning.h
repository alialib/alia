#pragma once

#include <cstddef>

// These tell AddressSanitizer when the program shouldn't be using some memory
// that it owns (e.g., the memory of a pool whose contents have expired). In
// builds without AddressSanitizer, they do nothing.

#if defined(__SANITIZE_ADDRESS__)
#define ALIA_HAS_ADDRESS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define ALIA_HAS_ADDRESS_SANITIZER 1
#endif
#endif

#if defined(ALIA_HAS_ADDRESS_SANITIZER)
#include <sanitizer/asan_interface.h>
#endif

namespace alia {

// Make any use of the `size` bytes at `memory` an error, until they're
// unpoisoned.
inline void
poison_memory([[maybe_unused]] void* memory, [[maybe_unused]] size_t size)
{
#if defined(ALIA_HAS_ADDRESS_SANITIZER)
    if (size != 0)
        __asan_poison_memory_region(memory, size);
#endif
}

// Allow the `size` bytes at `memory` to be used again. This must be done
// before memory is given back to wherever it came from.
inline void
unpoison_memory([[maybe_unused]] void* memory, [[maybe_unused]] size_t size)
{
#if defined(ALIA_HAS_ADDRESS_SANITIZER)
    if (size != 0)
        __asan_unpoison_memory_region(memory, size);
#endif
}

} // namespace alia
