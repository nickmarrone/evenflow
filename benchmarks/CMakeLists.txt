# The benchmarks for the performance targets (PERF-1 to PERF-26). Run them on
# demand, from a Release build on an otherwise idle machine; CTest only checks
# that they run, with short versions that measure nothing.
find_package(Threads REQUIRED)
add_executable(evenflow_benchmarks
    browser_list.cpp
    controller_mappings.cpp
    cv_modules.cpp
    disk_files.cpp
    effects.cpp
    expressive_notes.cpp
    fourier_transform.cpp
    freezing.cpp
    job_progress.cpp
    lfo_destinations.cpp
    main.cpp
    open_project.cpp
    paced_playback.cpp
    projects.cpp
    long_sounds.cpp
    recorded_inputs.cpp
    slices.cpp
    stretched_tracks.cpp
    timeline_edits.cpp
    voice_modulators.cpp
)
set_target_properties(evenflow_benchmarks PROPERTIES OUTPUT_NAME evenflow-benchmarks)
# Media the benchmarks write goes on a disk, as a user's does, not in /tmp.
target_compile_definitions(evenflow_benchmarks PRIVATE
    EVENFLOW_BENCHMARK_FOLDER="${CMAKE_CURRENT_BINARY_DIR}"
    EVENFLOW_SANDBOX="$<TARGET_FILE:evenflow_sandbox>"
    EVENFLOW_BENCHMARK_PROJECT="${PROJECT_SOURCE_DIR}"
    EVENFLOW_BENCHMARK_BUILD="$<CONFIG>${EVENFLOW_SANITIZER}")
target_include_directories(evenflow_benchmarks PRIVATE "${PROJECT_SOURCE_DIR}/tests/engine")
target_link_libraries(evenflow_benchmarks PRIVATE
    evenflow::engine evenflow::kernels evenflow::app_ui evenflow_test_plugin_host Threads::Threads)
add_dependencies(evenflow_benchmarks evenflow_sandbox)
evenflow_target_defaults(evenflow_benchmarks)

add_test(NAME benchmarks.run COMMAND evenflow_benchmarks --brief)
set_tests_properties(benchmarks.run PROPERTIES
    LABELS "benchmarks;PERF-1;PERF-2;PERF-3;PERF-4;PERF-5;PERF-6;PERF-8;PERF-9;PERF-10;PERF-11;PERF-13;PERF-14;PERF-15;PERF-16;PERF-17;PERF-18;PERF-20;PERF-21;PERF-22;PERF-23;PERF-24;PERF-25;PERF-27" RUN_SERIAL TRUE)

# PERF-7, PERF-12, PERF-19 and PERF-26: against_milestone.py builds it in earlier sources too.
add_executable(evenflow_earlier_project EXCLUDE_FROM_ALL earlier_project.cpp)
target_include_directories(evenflow_earlier_project PRIVATE
    "${PROJECT_SOURCE_DIR}/tests/engine")
target_link_libraries(evenflow_earlier_project PRIVATE evenflow::engine)
evenflow_target_defaults(evenflow_earlier_project)
