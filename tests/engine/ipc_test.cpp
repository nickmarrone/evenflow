// SPDX-License-Identifier: AGPL-3.0-or-later

// The operating-system pieces a Sandbox is built on (ADR 0014): shared memory,
// cross-process signals, and child processes. Both "processes" here are this
// one, through two mappings of one region; the Sandbox tests cross a real
// process boundary.

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/ipc.hpp>

#include "host/plugin_paths.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <new>
#include <thread>

using namespace evenflow::engine::ipc;
using namespace std::chrono_literals;

namespace {

struct TwoSignals {
    SignalStorage first;
    SignalStorage second;
};

double seconds_since(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

TEST_CASE("Shared memory starts zeroed and is seen through a second mapping", "[engine][PLG-11]")
{
    SharedMemory created = SharedMemory::create(64 * 1024);
    REQUIRE(created.data() != nullptr);
    REQUIRE(created.size() == 64 * 1024);
    CHECK_FALSE(created.name().empty());
    CHECK(created.name().find(' ') == std::string::npos);

    auto* bytes = static_cast<unsigned char*>(created.data());
    bool all_zero = true;
    for (std::size_t n = 0; n < created.size(); ++n) {
        all_zero = all_zero && bytes[n] == 0;
    }
    CHECK(all_zero);

    std::memcpy(bytes, "evenflow", 8);
    SharedMemory opened = SharedMemory::open(created.name(), created.size());
    auto* seen = static_cast<unsigned char*>(opened.data());
    CHECK(std::memcmp(seen, "evenflow", 8) == 0);
    seen[100] = 42;
    CHECK(bytes[100] == 42);
}

TEST_CASE("Two regions get different names", "[engine][PLG-11]")
{
    const SharedMemory first = SharedMemory::create(4096);
    const SharedMemory second = SharedMemory::create(4096);
    CHECK(first.name() != second.name());
}

TEST_CASE("Shared memory cannot be opened once its name is removed", "[engine][PLG-11]")
{
    SharedMemory created = SharedMemory::create(4096);
    const std::string name = created.name();
    created.unlink();
    // Still usable by whoever has it.
    static_cast<unsigned char*>(created.data())[0] = 1;
#ifdef _WIN32
    // On Windows a mapping lives as long as a handle to it, under its name.
    SUCCEED("Windows keeps the name while the region is open");
#else
    CHECK_THROWS_AS(SharedMemory::open(name, 4096), IpcError);
#endif
    created = SharedMemory{};
    CHECK_THROWS_AS(SharedMemory::open(name, 4096), IpcError);
}

TEST_CASE("A signal that nobody posts times out after its timeout", "[engine][PLG-11]")
{
    SharedMemory memory = SharedMemory::create(sizeof(TwoSignals));
    auto* storage = new (memory.data()) TwoSignals{};
    CrossProcessSignal signal = CrossProcessSignal::create(storage->first, memory.name() + "-a");

    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE(signal.wait_for(30ms));
    const double waited = seconds_since(start);
    CHECK(waited >= 0.02); // Windows may wake a little early
    CHECK(waited < 2.0);
}

TEST_CASE("A signal counts its posts", "[engine][PLG-11]")
{
    SharedMemory memory = SharedMemory::create(sizeof(TwoSignals));
    auto* storage = new (memory.data()) TwoSignals{};
    CrossProcessSignal signal = CrossProcessSignal::create(storage->first, memory.name() + "-a");

    signal.post();
    signal.post();
    CHECK(signal.wait_for(1ms));
    CHECK(signal.wait_for(1ms));
    CHECK_FALSE(signal.wait_for(1ms));
}

TEST_CASE("A post through one mapping wakes a waiter on the other", "[engine][PLG-11]")
{
    SharedMemory created = SharedMemory::create(sizeof(TwoSignals));
    auto* storage = new (created.data()) TwoSignals{};
    CrossProcessSignal waiting =
        CrossProcessSignal::create(storage->second, created.name() + "-b");

    SharedMemory opened = SharedMemory::open(created.name(), sizeof(TwoSignals));
    auto* other = static_cast<TwoSignals*>(opened.data());
    CrossProcessSignal posting = CrossProcessSignal::open(other->second, created.name() + "-b");

    std::atomic<bool> woke{false};
    std::atomic<double> waited{0.0};
    std::thread waiter([&] {
        const auto start = std::chrono::steady_clock::now();
        woke = waiting.wait_for(10s);
        waited = seconds_since(start);
    });
    std::this_thread::sleep_for(50ms);
    posting.post();
    waiter.join();
    CHECK(woke);
    CHECK(waited < 5.0);
}

TEST_CASE("A child process that ends by itself is seen to end", "[engine][PLG-11]")
{
    // The scanner with no arguments prints its usage and exits.
    ChildProcess child = ChildProcess::start(EVENFLOW_PLUGIN_SCANNER, {});
    CHECK(child.id() > 0);
    CHECK(child.wait_for_exit(10s));
    CHECK_FALSE(child.running());
}

TEST_CASE("A child process that hangs is ended by kill and by its destructor",
          "[engine][PLG-11][test_plugins][TEST-5]")
{
    namespace tp = evenflow::test_plugins;
    // The crash plugin hangs whoever scans it, when told to.
    tp::set_environment("EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR", "hang");
    const auto bundle = tp::plugin_bundle(tp::Format::clap, "crash");
    // The scanner never gets to write its answer here.
    const auto answer = std::filesystem::temp_directory_path() /
                        ("evenflow-ipc-test-" + std::to_string(current_process_id()) + ".out");
    const std::string parent = std::to_string(current_process_id());
    ChildProcess first =
        ChildProcess::start(EVENFLOW_PLUGIN_SCANNER, {bundle.string(), answer.string(), parent});
    ChildProcess second =
        ChildProcess::start(EVENFLOW_PLUGIN_SCANNER, {bundle.string(), answer.string(), parent});
    tp::clear_environment("EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR");

    CHECK(first.running());
    CHECK_FALSE(first.wait_for_exit(100ms));
    first.kill();
    CHECK_FALSE(first.running());

    CHECK(second.running());
    const std::int64_t id = second.id();
    CHECK(id != first.id());
    second = ChildProcess{};  // ends it
    CHECK(second.id() == 0);
    // Ending a process waits for it, so nothing is left to see it by.
    const ParentWatch watch(id);
    CHECK_FALSE(watch.alive());
    std::error_code ignored;
    std::filesystem::remove(answer, ignored);
}

TEST_CASE("A child process does not keep the files open that were when it started",
          "[engine][PLG-11][PRJ-10][test_plugins][TEST-5]")
{
    // On Windows nobody could then replace them while it runs.
    namespace fs = std::filesystem;
    namespace tp = evenflow::test_plugins;
    const std::string id = std::to_string(current_process_id());
    const fs::path folder = fs::temp_directory_path() / ("evenflow-ipc-files-" + id);
    fs::create_directories(folder);
    const fs::path written = folder / "written";
    const fs::path read = folder / "read";
    std::ofstream(read) << "old";

    std::ofstream writer(written, std::ios::binary);
    std::ifstream reader(read, std::ios::binary);
    REQUIRE(writer.is_open());
    REQUIRE(reader.is_open());
    tp::set_environment("EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR", "hang");
    ChildProcess child = ChildProcess::start(
        EVENFLOW_PLUGIN_SCANNER,
        {tp::plugin_bundle(tp::Format::clap, "crash").string(), (folder / "answer").string(), id});
    tp::clear_environment("EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR");
    writer << "new";
    writer.close();
    reader.close();

    CHECK(child.running());
    std::string failed;
    try {
        evenflow::engine::replace_file(written, read);
    } catch (const std::exception& error) {
        failed = error.what();
    }
    CHECK(failed.empty());
    CHECK(child.running());
    child.kill();
    std::error_code ignored;
    fs::remove_all(folder, ignored);
}

TEST_CASE("A scanner whose plugin hangs ends when the app has gone",
          "[engine][PLG-2][PLG-11][test_plugins][TEST-5]")
{
    namespace tp = evenflow::test_plugins;
    // Stands in for an app that was killed while it scanned.
    ChildProcess app = ChildProcess::start(EVENFLOW_PLUGIN_SCANNER, {});
    REQUIRE(app.wait_for_exit(10s));

    tp::set_environment("EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR", "hang");
    const auto bundle = tp::plugin_bundle(tp::Format::clap, "crash");
    const auto answer = std::filesystem::temp_directory_path() /
                        ("evenflow-ipc-test-" + std::to_string(current_process_id()) + ".out");
    ChildProcess scanner = ChildProcess::start(
        EVENFLOW_PLUGIN_SCANNER, {bundle.string(), answer.string(), std::to_string(app.id())});
    tp::clear_environment("EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR");
    CHECK(scanner.wait_for_exit(10s));
    std::error_code ignored;
    std::filesystem::remove(answer, ignored);
}

TEST_CASE("A watch on a process that has ended says it is gone", "[engine][PLG-11]")
{
    ChildProcess child = ChildProcess::start(EVENFLOW_PLUGIN_SCANNER, {});
    REQUIRE(child.wait_for_exit(10s));
    const ParentWatch watch(child.id());
    CHECK_FALSE(watch.alive());
}
