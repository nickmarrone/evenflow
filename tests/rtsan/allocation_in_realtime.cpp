// SPDX-License-Identifier: AGPL-3.0-or-later

// Deliberately breaks RT-1: allocates inside a function marked real-time.
// Built only for the `rtsan` preset, where the CTest test
// `realtime.detects-allocation` runs it and expects RealtimeSanitizer to stop
// it. That keeps the job honest: it cannot pass with the sanitizer inactive or
// the EVENFLOW_REALTIME marker not reaching the compiler.

#include <evenflow/engine/realtime.hpp>

#include <cstdio>
#include <cstdlib>

namespace {

// Volatile, so the compiler cannot remove the allocation.
void* volatile allocation = nullptr;

void allocate_in_realtime_context() noexcept EVENFLOW_REALTIME;

void allocate_in_realtime_context() noexcept EVENFLOW_REALTIME
{
    allocation = std::malloc(16);
}

} // namespace

int main()
{
    allocate_in_realtime_context();
    // Reached only if nothing stopped the allocation above.
    std::free(allocation);
    std::puts("the allocation in a real-time function was not detected");
    return 0;
}
