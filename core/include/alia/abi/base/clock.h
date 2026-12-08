#ifndef ALIA_ABI_BASE_CLOCK_H
#define ALIA_ABI_BASE_CLOCK_H

#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

// Read the steady clock. This is monotonic, and its readings are only
// meaningful relative to each other. The resolution depends on the platform.
// (On the web, browsers coarsen it to somewhere between 5 and 100
// microseconds.)
alia_nanosecond_count
alia_steady_clock_now(void);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_BASE_CLOCK_H */
