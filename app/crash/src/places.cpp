// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/crash_handler.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include <cxxabi.h>
#include <elf.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace evenflow::app {

namespace {

// A program or library file, read as far as it says what lies where. Any part of it can be
// wrong: whatever does not fit the file is left out.
class Program {
public:
    explicit Program(const std::string& path)
    {
        const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (file < 0) {
            return;
        }
        struct stat about{};
        if (::fstat(file, &about) == 0 && S_ISREG(about.st_mode) && about.st_size > 0) {
            size_ = static_cast<std::size_t>(about.st_size);
            void* const at = ::mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, file, 0);
            data_ = at != MAP_FAILED ? static_cast<const unsigned char*>(at) : nullptr;
        }
        ::close(file);
        const auto header = read<Elf64_Ehdr>(0);
        if (!header || std::memcmp(header->e_ident, ELFMAG, SELFMAG) != 0
            || header->e_ident[EI_CLASS] != ELFCLASS64) {
            return;
        }
        for (std::size_t n = 0; n < header->e_phnum; ++n) {
            if (const auto part = read<Elf64_Phdr>(header->e_phoff + n * sizeof(Elf64_Phdr));
                part && part->p_type == PT_LOAD) {
                parts_.push_back(*part);
            }
        }
        std::vector<Elf64_Shdr> sections;
        for (std::size_t n = 0; n < header->e_shnum; ++n) {
            if (const auto section = read<Elf64_Shdr>(header->e_shoff + n * sizeof(Elf64_Shdr))) {
                sections.push_back(*section);
            }
        }
        for (const Elf64_Shdr& section : sections) {
            if ((section.sh_type == SHT_SYMTAB || section.sh_type == SHT_DYNSYM)
                && section.sh_link < sections.size()) {
                names_.push_back({section, sections[section.sh_link]});
            }
        }
    }
    ~Program()
    {
        if (data_ != nullptr) {
            ::munmap(const_cast<unsigned char*>(data_), size_);
        }
    }
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;
    Program(Program&&) = delete;
    Program& operator=(Program&&) = delete;

    // The address, as the program's own files count, of a place in its file.
    [[nodiscard]] std::uint64_t address_of(std::uint64_t offset) const
    {
        for (const Elf64_Phdr& part : parts_) {
            if (offset >= part.p_offset && offset < part.p_offset + part.p_filesz) {
                return offset - part.p_offset + part.p_vaddr;
            }
        }
        return offset;
    }

    [[nodiscard]] std::string function_at(std::uint64_t address) const
    {
        for (const Names& names : names_) {
            for (std::uint64_t at = 0; at + sizeof(Elf64_Sym) <= names.table.sh_size;
                 at += sizeof(Elf64_Sym)) {
                const auto symbol = read<Elf64_Sym>(names.table.sh_offset + at);
                if (!symbol) {
                    break;
                }
                if (ELF64_ST_TYPE(symbol->st_info) == STT_FUNC && address >= symbol->st_value
                    && address < symbol->st_value + symbol->st_size) {
                    return readable(text_at(names.text.sh_offset + symbol->st_name));
                }
            }
        }
        return {};
    }

    [[nodiscard]] static std::string readable(const std::string& name)
    {
        int failed = 0;
        const std::unique_ptr<char, decltype(&std::free)> text(
            abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &failed), &std::free);
        return failed == 0 && text ? text.get() : name;
    }

private:
    struct Names {
        Elf64_Shdr table;
        Elf64_Shdr text;
    };

    template <typename T>
    [[nodiscard]] std::optional<T> read(std::uint64_t at) const
    {
        if (data_ == nullptr || at > size_ || size_ - at < sizeof(T)) {
            return std::nullopt;
        }
        T value{};
        std::memcpy(&value, data_ + at, sizeof value);
        return value;
    }
    [[nodiscard]] std::string text_at(std::uint64_t at) const
    {
        std::string text;
        for (; data_ != nullptr && at < size_ && data_[at] != 0; ++at) {
            text += static_cast<char>(data_[at]);
        }
        return text;
    }

    const unsigned char* data_ = nullptr;
    std::size_t size_ = 0;
    std::vector<Elf64_Phdr> parts_;
    std::vector<Names> names_;
};

struct Loaded {
    std::uint64_t from = 0;
    std::uint64_t to = 0;
    std::uint64_t offset = 0;
    std::string path;
};

std::string in_hex(std::uint64_t number)
{
    std::ostringstream text;
    text << std::hex << number;
    return text.str();
}

} // namespace

std::string with_places(const std::string& report, const std::filesystem::path& own_program)
{
    std::vector<std::string> lines;
    std::vector<Loaded> loaded;
    std::string first_program; // the kernel lists the app itself first
    bool same_build = false;
    bool in_loaded = false;
    std::istringstream text(report);
    for (std::string line; std::getline(text, line);) {
        if (line == "Loaded:") {
            in_loaded = true;
            continue;
        }
        if (in_loaded && line.starts_with('~')) {
            Loaded part;
            char rights[5] = {};
            int path_at = 0;
            unsigned long long from = 0;
            unsigned long long to = 0;
            unsigned long long offset = 0;
            if (std::sscanf(line.c_str(), "~%llx-%llx %4s %llx %*s %*s %n", &from, &to, rights,
                            &offset, &path_at)
                    == 4
                && path_at > 0 && static_cast<std::size_t>(path_at) < line.size()) {
                part = {from, to, offset, line.substr(static_cast<std::size_t>(path_at))};
                if (first_program.empty()) {
                    first_program = part.path;
                }
                if (rights[2] == 'x') {
                    loaded.push_back(std::move(part));
                }
            }
            continue;
        }
        in_loaded = false;
        if (line.starts_with("Build id: ")) {
            const std::string own = own_build_id();
            same_build = !own.empty() && line.substr(10) == own;
        }
        if (line.starts_with("Time: ")) {
            const std::chrono::sys_seconds time{
                std::chrono::seconds{std::strtoll(line.c_str() + 6, nullptr, 10)}};
            line = "Time: " + std::format("{:%Y-%m-%d %H:%M:%S} UTC", time);
        }
        lines.push_back(std::move(line));
    }

    std::map<std::string, std::unique_ptr<Program>> programs;
    std::string result;
    for (const std::string& line : lines) {
        const bool exact = line.starts_with("  at 0x");
        if (!exact && !line.starts_with("  by 0x")) {
            result += line + "\n";
            continue;
        }
        const std::uint64_t address = std::strtoull(line.c_str() + 5, nullptr, 16);
        const auto part = std::ranges::find_if(loaded, [&](const Loaded& each) {
            return address >= each.from && address < each.to;
        });
        result += line.substr(0, 5);
        if (part == loaded.end()) {
            result += line.substr(5) + "\n";
            continue;
        }
        const bool own = part->path == first_program;
        std::unique_ptr<Program>& program = programs[part->path];
        if (!program) {
            // Another build of the app says nothing about this one's functions.
            program = std::make_unique<Program>(own ? (same_build ? own_program.string() : "")
                                                    : part->path);
        }
        // Within the call, where the address is the one after it.
        const std::uint64_t place = address - (exact ? 0 : 1) - part->from + part->offset;
        const std::uint64_t in_program = program->address_of(place);
        result += std::filesystem::path(part->path).filename().string() + "+0x" + in_hex(in_program);
        if (const std::string function = program->function_at(in_program); !function.empty()) {
            result += "  " + function;
        }
        result += "\n";
    }
    return result;
}

} // namespace evenflow::app
