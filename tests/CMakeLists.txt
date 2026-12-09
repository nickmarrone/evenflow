include("${PROJECT_SOURCE_DIR}/third_party/Catch2/extras/Catch.cmake")

# One runner for all unit tests. Add new test files to this list.
add_executable(evenflow_tests
    engine/version_test.cpp
)
evenflow_target_defaults(evenflow_tests)
target_compile_definitions(evenflow_tests PRIVATE EVENFLOW_EXPECTED_VERSION="${PROJECT_VERSION}")
target_link_libraries(evenflow_tests PRIVATE evenflow::engine Catch2::Catch2WithMain)

# Each TEST_CASE becomes a CTest test; its tags (such as [PLAT-2]) become
# labels, so `ctest -L PLAT-2` runs the tests covering a requirement.
catch_discover_tests(evenflow_tests
    ADD_TAGS_AS_LABELS
    DISCOVERY_MODE PRE_TEST
)

add_test(NAME engine.without-juce
    COMMAND "${CMAKE_COMMAND}"
        "-DLINK_CLOSURE_FILE=${EVENFLOW_ENGINE_LINK_CLOSURE_FILE}"
        "-DENGINE_DIR=${PROJECT_SOURCE_DIR}/engine"
        -P "${PROJECT_SOURCE_DIR}/cmake/check_engine_without_juce.cmake"
)
set_tests_properties(engine.without-juce PROPERTIES LABELS "engine")
