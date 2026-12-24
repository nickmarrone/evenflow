// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>

#include <catch2/catch_test_macros.hpp>

#if defined(__linux__)

#include <fcntl.h>
#include <link.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

struct Pages {
    std::size_t all = 0;
    std::size_t there = 0; // which this process can read without waiting
};

int count_code(dl_phdr_info* object, std::size_t, void* into)
{
    if (object->dlpi_name != nullptr && *object->dlpi_name != '\0') {
        return 0; // a library
    }
    auto& pages = *static_cast<Pages*>(into);
    const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
    const int map = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    if (map < 0) {
        return 1;
    }
    for (std::size_t n = 0; n < object->dlpi_phnum; ++n) {
        const auto& part = object->dlpi_phdr[n];
        if (part.p_type != PT_LOAD || (part.p_flags & PF_X) == 0) {
            continue;
        }
        const std::uintptr_t begin = (object->dlpi_addr + part.p_vaddr) / page;
        const std::uintptr_t end = (object->dlpi_addr + part.p_vaddr + part.p_memsz - 1) / page + 1;
        std::vector<std::uint64_t> entries(end - begin);
        const std::size_t bytes = entries.size() * sizeof(std::uint64_t);
        if (pread(map, entries.data(), bytes, static_cast<off_t>(begin * sizeof(std::uint64_t)))
            != static_cast<ssize_t>(bytes)) {
            continue;
        }
        for (const std::uint64_t entry : entries) {
            ++pages.all;
            pages.there += entry >> 63U;
        }
    }
    close(map);
    return 1;
}

} // namespace

TEST_CASE("The program is in memory before the audio starts", "[engine][RT-1]")
{
    evenflow::engine::Engine engine;
    engine.prepare({.sample_rate = 48'000.0,
                    .max_block_frames = 128,
                    .output_channels = 2,
                    .realtime = true});
    Pages pages;
    (void)dl_iterate_phdr(&count_code, &pages);
    engine.release();
    if (pages.all == 0) {
        SKIP("this system does not tell which pages are there");
    }
    CHECK(pages.there == pages.all);
}

#endif
