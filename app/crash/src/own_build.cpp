// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/crash_handler.hpp>

#include "evenflow_commit.hpp" // written by each build

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <elf.h>
#include <link.h>

namespace evenflow::app {

namespace {

int read_first(dl_phdr_info* info, std::size_t, void* into)
{
    // The program itself comes first.
    for (std::size_t n = 0; n < info->dlpi_phnum; ++n) {
        const auto& part = info->dlpi_phdr[n];
        if (part.p_type != PT_NOTE) {
            continue;
        }
        const auto* const notes =
            reinterpret_cast<const unsigned char*>(info->dlpi_addr + part.p_vaddr);
        for (std::size_t at = 0; at + sizeof(ElfW(Nhdr)) <= part.p_memsz;) {
            ElfW(Nhdr) note{};
            std::memcpy(&note, notes + at, sizeof note);
            const auto whole = [](std::size_t size) { return (size + 3U) & ~std::size_t{3}; };
            const std::size_t content = at + sizeof note + whole(note.n_namesz);
            if (note.n_type == NT_GNU_BUILD_ID && content + note.n_descsz <= part.p_memsz) {
                auto& text = *static_cast<std::string*>(into);
                for (std::size_t byte = 0; byte < note.n_descsz; ++byte) {
                    text += "0123456789abcdef"[notes[content + byte] >> 4U];
                    text += "0123456789abcdef"[notes[content + byte] & 15U];
                }
                return 1;
            }
            at = content + whole(note.n_descsz);
        }
    }
    return 1;
}

} // namespace

std::string own_build_id()
{
    std::string text;
    (void)dl_iterate_phdr(read_first, &text);
    return text;
}

std::string_view built_from() noexcept { return EVENFLOW_COMMIT; }

} // namespace evenflow::app
