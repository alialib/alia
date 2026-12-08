#include <alia/abi/base/clock.h>

#include <chrono>

extern "C" {

alia_nanosecond_count
alia_steady_clock_now(void)
{
    auto const now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
}

} // extern "C"
