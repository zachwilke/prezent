add_library(prezent_sample_plugin SHARED hello_plugin.cpp)
target_include_directories(prezent_sample_plugin PRIVATE ${CMAKE_SOURCE_DIR}/core/include)
set_target_properties(prezent_sample_plugin PROPERTIES OUTPUT_NAME "prezent_sample_plugin")
if(MSVC)
    target_compile_options(prezent_sample_plugin PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(prezent_sample_plugin PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Deliberately misbehaving plugin for core/tests/test_bridges.cpp (not an example, never shipped).
# Built whenever the sample is, so the test suites that depend on the sample find it next to it.
add_library(prezent_test_faulty_plugin SHARED test_fixtures/faulty_plugin.cpp)
target_include_directories(prezent_test_faulty_plugin PRIVATE ${CMAKE_SOURCE_DIR}/core/include)
set_target_properties(prezent_test_faulty_plugin PROPERTIES OUTPUT_NAME "prezent_test_faulty_plugin")
add_dependencies(prezent_sample_plugin prezent_test_faulty_plugin)
