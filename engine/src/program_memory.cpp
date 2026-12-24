// SPDX-License-Identifier: AGPL-3.0-or-later

#include "program_memory.hpp"

#if defined(__linux__)

#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>

#ifndef MADV_POPULATE_READ
#define MADV_POPULATE_READ 22 // from Linux 5.14 on
#endif

namespace evenflow::engine {
namespace {

// The program itself, and the libraries that the engine calls while it renders.
bool renders_with(std::string_view library) noexcept
{
    if (library.empty()) {
        return true; // the program
    }
    const std::string_view file = library.substr(library.rfind('/') + 1);
    for (const std::string_view used : {"libc.so", "libm.so", "libstdc++.so", "libgcc_s.so"}) {
        if (file.starts_with(used)) {
            return true;
        }
    }
    return false;
}

int bring_in(dl_phdr_info* object, std::size_t, void*) noexcept
{
    if (!renders_with(object->dlpi_name != nullptr ? object->dlpi_name : "")) {
        return 0;
    }
    const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
    for (std::size_t n = 0; n < object->dlpi_phnum; ++n) {
        const auto& part = object->dlpi_phdr[n];
        if (part.p_type != PT_LOAD || (part.p_flags & PF_R) == 0) {
            continue;
        }
        const std::uintptr_t begin = (object->dlpi_addr + part.p_vaddr) / page * page;
        const std::uintptr_t end = object->dlpi_addr + part.p_vaddr + part.p_memsz;
        void* const from = reinterpret_cast<void*>(begin); // NOLINT(performance-no-int-to-ptr)
        if (madvise(from, end - begin, MADV_POPULATE_READ) != 0) {
            // An older system: it starts to read them, at least.
            (void)madvise(from, end - begin, MADV_WILLNEED);
        }
    }
    return 0;
}

} // namespace

void bring_in_program() noexcept
{
    static std::once_flag once;
    std::call_once(once, [] { (void)dl_iterate_phdr(&bring_in, nullptr); });
}

} // namespace evenflow::engine

#else

namespace evenflow::engine {

void bring_in_program() noexcept {}

} // namespace evenflow::engine

#endif
