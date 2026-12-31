// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/crash_handler.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <system_error>
#include <typeinfo>

#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

namespace evenflow::app {

namespace {

// Everything the handler uses is here from the start: it cannot make anything.
constexpr std::size_t state_capacity = 60'000;
constexpr int max_frames = 64;
constexpr unsigned give_up_seconds = 10;
constexpr int answer_milliseconds = 200;

struct State {
    std::array<char, state_capacity> text{};
    std::size_t size = 0;
};
std::array<State, 2> states;
std::atomic<int> current_state{0};

std::array<char, 3000> folder_path{};
std::array<char, 64> build_id{};
std::array<char, 300> exception_type{};
std::array<char, 1000> exception_text{};
std::array<char, 64 * 1024> spare_stack{};

std::atomic<int> crashed_thread{0};

// One thread at a time is asked for its stack.
std::atomic<int> asked_thread{0};
struct Stack {
    std::array<void*, max_frames> frames{};
    int size = 0;
    std::uintptr_t at = 0; // where it was when the signal came
};
Stack answer;
std::atomic<bool> answered{false};

constexpr std::array crash_signals{SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};

int stack_signal() noexcept { return SIGRTMIN + 9; }

int own_thread() noexcept { return static_cast<int>(syscall(SYS_gettid)); }

const char* name_of(int signal) noexcept
{
    switch (signal) {
    case SIGSEGV: return "SIGSEGV, memory that is not there";
    case SIGBUS: return "SIGBUS, memory that cannot be reached";
    case SIGILL: return "SIGILL, an instruction that is none";
    case SIGFPE: return "SIGFPE, arithmetic";
    case SIGABRT: return "SIGABRT, the program gave up";
    default: return "another signal";
    }
}

// Writes with write(2) alone.
class Writer {
public:
    explicit Writer(int file) noexcept : file_(file) {}

    Writer& operator<<(const char* text) noexcept { return put(text, std::strlen(text)); }
    Writer& operator<<(std::uint64_t number) noexcept { return digits(number, 10); }
    Writer& operator<<(int number) noexcept
    {
        return *this << static_cast<std::uint64_t>(number < 0 ? 0 : number);
    }
    Writer& hex(std::uint64_t number) noexcept { return (*this << "0x").digits(number, 16); }

    Writer& put(const char* text, std::size_t size) noexcept
    {
        for (std::size_t n = 0; n < size; ++n) {
            if (size_ == buffer_.size()) {
                flush();
            }
            buffer_[size_++] = text[n];
        }
        return *this;
    }

    void flush() noexcept
    {
        for (std::size_t done = 0; done < size_;) {
            const ssize_t wrote = ::write(file_, buffer_.data() + done, size_ - done);
            if (wrote <= 0) {
                if (wrote < 0 && errno == EINTR) {
                    continue;
                }
                break;
            }
            done += static_cast<std::size_t>(wrote);
        }
        size_ = 0;
    }

private:
    Writer& digits(std::uint64_t number, unsigned base) noexcept
    {
        std::array<char, 20> text{};
        std::size_t at = text.size();
        do {
            text[--at] = "0123456789abcdef"[number % base];
            number /= base;
        } while (number != 0);
        return put(text.data() + at, text.size() - at);
    }

    int file_;
    std::array<char, 1024> buffer_{};
    std::size_t size_ = 0;
};

// Puts text together without a file, for paths.
class PathText {
public:
    PathText& operator<<(const char* text) noexcept
    {
        while (*text != '\0' && size_ + 1 < text_.size()) {
            text_[size_++] = *text++;
        }
        return *this;
    }
    PathText& operator<<(std::uint64_t number) noexcept
    {
        std::array<char, 21> digits{};
        std::size_t at = digits.size() - 1;
        do {
            digits[--at] = static_cast<char>('0' + number % 10);
            number /= 10;
        } while (number != 0);
        return *this << (digits.data() + at);
    }
    [[nodiscard]] const char* c_str() const noexcept { return text_.data(); }

private:
    std::array<char, 3200> text_{};
    std::size_t size_ = 0;
};

std::uintptr_t place_in(const void* context) noexcept
{
    if (context == nullptr) {
        return 0;
    }
    const auto& registers = static_cast<const ucontext_t*>(context)->uc_mcontext;
#if defined(__x86_64__)
    return static_cast<std::uintptr_t>(registers.gregs[REG_RIP]);
#elif defined(__aarch64__)
    return static_cast<std::uintptr_t>(registers.pc);
#else
    (void)registers;
    return 0;
#endif
}

void take_stack(Stack& stack, const void* context) noexcept
{
    stack.at = place_in(context);
    stack.size = backtrace(stack.frames.data(), max_frames);
}

void write_stack(Writer& out, const Stack& stack) noexcept
{
    // The first ones are the handler's own, up to where the signal came.
    int first = 0;
    for (int n = 0; n < stack.size; ++n) {
        if (reinterpret_cast<std::uintptr_t>(stack.frames[static_cast<std::size_t>(n)])
            == stack.at) {
            first = n;
            break;
        }
    }
    if (first == 0 && stack.at != 0) {
        out << "  at ";
        out.hex(stack.at) << "\n";
    }
    for (int n = first; n < stack.size; ++n) {
        // A caller's address is the one after its call; the first is exact.
        const auto address =
            reinterpret_cast<std::uintptr_t>(stack.frames[static_cast<std::size_t>(n)]);
        out << (n == first && first != 0 ? "  at " : "  by ");
        out.hex(address) << "\n";
    }
}

void copy_file(Writer& out, const char* path, const char* before_lines) noexcept
{
    const int file = ::open(path, O_RDONLY | O_CLOEXEC);
    if (file < 0) {
        return;
    }
    std::array<char, 1024> part{};
    bool at_start = true;
    for (;;) {
        const ssize_t size = ::read(file, part.data(), part.size());
        if (size < 0 && errno == EINTR) {
            continue;
        }
        if (size <= 0) {
            break;
        }
        for (std::size_t n = 0; n < static_cast<std::size_t>(size); ++n) {
            if (at_start) {
                out << before_lines;
            }
            out.put(&part[n], 1);
            at_start = part[n] == '\n';
        }
    }
    ::close(file);
}

void write_thread_name(Writer& out, int thread) noexcept
{
    PathText path;
    path << "/proc/self/task/" << static_cast<std::uint64_t>(thread) << "/comm";
    out << "\nThread " << thread << ", ";
    copy_file(out, path.c_str(), ""); // it ends the line
}

void sleep_a_millisecond() noexcept
{
    timespec time{.tv_sec = 0, .tv_nsec = 1'000'000};
    (void)nanosleep(&time, nullptr);
}

void write_other_threads(Writer& out, int crashed) noexcept
{
    const int tasks = ::open("/proc/self/task", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (tasks < 0) {
        return;
    }
    struct Entry { // linux_dirent64
        std::uint64_t inode;
        std::int64_t next;
        std::uint16_t size;
        std::uint8_t type;
    };
    constexpr std::size_t name_at = 19;
    alignas(8) std::array<char, 4096> entries{};
    for (;;) {
        const long size = syscall(SYS_getdents64, tasks, entries.data(), entries.size());
        if (size <= 0) {
            break;
        }
        for (std::size_t at = 0; at < static_cast<std::size_t>(size);) {
            Entry entry{};
            std::memcpy(&entry, entries.data() + at, name_at);
            int thread = 0;
            for (const char* name = entries.data() + at + name_at; *name >= '0' && *name <= '9';
                 ++name) {
                thread = thread * 10 + (*name - '0');
            }
            at += entry.size;
            if (thread == 0 || thread == crashed) {
                continue;
            }
            write_thread_name(out, thread);
            answered.store(false);
            asked_thread.store(thread);
            if (syscall(SYS_tgkill, getpid(), thread, stack_signal()) == 0) {
                for (int n = 0; n < answer_milliseconds && !answered.load(); ++n) {
                    sleep_a_millisecond();
                }
            }
            // It may just have begun: then it is worth the wait, which alarm() ends.
            int expected = thread;
            if (!asked_thread.compare_exchange_strong(expected, 0)) {
                while (!answered.load()) {
                    sleep_a_millisecond();
                }
            }
            if (answered.load()) {
                write_stack(out, answer);
            } else {
                out << "  no answer\n";
            }
            out.flush();
        }
    }
    ::close(tasks);
}

void write_report(Writer& out, int signal, const siginfo_t* info, void* context) noexcept
{
    const int thread = own_thread();
    out << "Evenflow crashed: " << name_of(signal) << "\n";
    if (info != nullptr && (signal == SIGSEGV || signal == SIGBUS) && info->si_code > 0) {
        out << "Address: ";
        out.hex(reinterpret_cast<std::uintptr_t>(info->si_addr)) << "\n";
    }
    if (exception_type[0] != '\0') {
        out << "Exception: " << exception_type.data() << "\n";
        if (exception_text[0] != '\0') {
            out << "~  " << exception_text.data() << "\n";
        }
    }
    out << "Time: " << static_cast<std::uint64_t>(::time(nullptr)) << "\n";
    out << "Build id: " << build_id.data() << "\n";
    const State& state = states[static_cast<std::size_t>(current_state.load())];
    out.put(state.text.data(), state.size);
    out << "\nThe thread that crashed:";
    write_thread_name(out, thread);
    out.flush(); // what is there stays, should the rest fail
    static Stack stack;
    take_stack(stack, context);
    write_stack(out, stack);
    out.flush();
    out << "\nLoaded:\n";
    copy_file(out, "/proc/self/maps", "~");
    out.flush();
    out << "\nThe others:\n";
    write_other_threads(out, thread);
    out << "\nEnd of the report\n";
    out.flush();
}

void on_crash(int signal, siginfo_t* info, void* context) noexcept
{
    const int saved = errno;
    // A thread that is being cancelled would end at the first call below that can wait, and
    // the app with it, without a report. In glibc this only sets a flag of the thread's.
    int cancelled = 0;
    (void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cancelled);
    int none = 0;
    const int thread = own_thread();
    if (!crashed_thread.compare_exchange_strong(none, thread)) {
        if (none != thread) {
            // Another one crashed first, and ends the app when its report is done.
            for (;;) {
                sleep_a_millisecond();
            }
        }
    } else {
        // Whatever the report hangs on, the app ends.
        ::signal(SIGALRM, SIG_DFL);
        sigset_t wakes;
        sigemptyset(&wakes);
        sigaddset(&wakes, SIGALRM);
        (void)pthread_sigmask(SIG_UNBLOCK, &wakes, nullptr);
        ::alarm(give_up_seconds);
        PathText path;
        path << folder_path.data() << "/new-" << static_cast<std::uint64_t>(::time(nullptr)) << "-"
             << static_cast<std::uint64_t>(getpid()) << ".txt";
        const int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (file >= 0) {
            Writer out(file);
            write_report(out, signal, info, context);
            ::close(file);
        }
        ::alarm(0);
    }
    // The app ends as it would have without this: by the same signal.
    ::signal(signal, SIG_DFL);
    (void)syscall(SYS_tgkill, getpid(), thread, signal);
    errno = saved;
}

void on_asked(int, siginfo_t*, void* context) noexcept
{
    const int saved = errno;
    int own = own_thread();
    if (asked_thread.compare_exchange_strong(own, 0)) {
        take_stack(answer, context);
        answered.store(true);
    }
    errno = saved;
}

template <std::size_t Size>
void keep(std::array<char, Size>& into, const char* text) noexcept
{
    std::size_t n = 0;
    for (; n + 1 < Size && text[n] != '\0'; ++n) {
        into[n] = text[n] == '\n' ? ' ' : text[n];
    }
    into[n] = '\0';
}

// Says which exception nobody caught; SIGABRT does the rest.
[[noreturn]] void on_terminate() noexcept
{
    if (const std::exception_ptr thrown = std::current_exception()) {
        try {
            std::rethrow_exception(thrown);
        } catch (const std::exception& exception) {
            keep(exception_type, typeid(exception).name());
            keep(exception_text, exception.what());
        } catch (...) {
            keep(exception_type, "not a std::exception");
        }
    }
    std::abort();
}

} // namespace

bool install_crash_handler(const std::filesystem::path& folder)
{
    std::error_code failed;
    std::filesystem::create_directories(folder, failed);
    if (failed || folder.string().size() >= folder_path.size()) {
        return false;
    }
    keep(folder_path, folder.c_str());
    keep(build_id, own_build_id().c_str());

    // The first call loads a library, which the handler must not.
    std::array<void*, 4> frames{};
    (void)backtrace(frames.data(), static_cast<int>(frames.size()));

    // For a thread that has used its stack up; the others' own are enough else.
    stack_t spare{};
    spare.ss_sp = spare_stack.data();
    spare.ss_size = spare_stack.size();
    (void)sigaltstack(&spare, nullptr);

    struct sigaction action{};
    sigfillset(&action.sa_mask);
    action.sa_sigaction = on_asked;
    action.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;
    (void)sigaction(stack_signal(), &action, nullptr);
    action.sa_sigaction = on_crash;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    // The same signal again while it is handled ends the app.
    sigemptyset(&action.sa_mask);
    for (const int signal : crash_signals) {
        (void)sigaction(signal, &action, nullptr);
    }
    std::set_terminate(on_terminate);
    return true;
}

void set_crash_state(std::string_view text) noexcept
{
    if (crashed_thread.load() != 0) {
        return; // another thread is writing it out
    }
    const int next = 1 - current_state.load();
    State& state = states[static_cast<std::size_t>(next)];
    state.size = std::min(text.size(), state.text.size());
    std::memcpy(state.text.data(), text.data(), state.size);
    current_state.store(next);
}

} // namespace evenflow::app
