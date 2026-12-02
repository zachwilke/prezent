add_executable(prezent_core_tests
    test_core.cpp
    ${CMAKE_SOURCE_DIR}/engine/common/hap_decoder.cpp
)
target_include_directories(prezent_core_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/core/src
    ${CMAKE_SOURCE_DIR}/engine/common
)
target_link_libraries(prezent_core_tests PRIVATE prezent_core_static ${PREZENT_SQLITE_TARGET})
add_dependencies(prezent_core_tests prezent_sample_plugin)
target_compile_definitions(prezent_core_tests PRIVATE
    PREZENT_SAMPLE_PLUGIN_PATH="$<TARGET_FILE:prezent_sample_plugin>"
)
if(MSVC)
    target_compile_options(prezent_core_tests PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(prezent_core_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME prezent_core_tests COMMAND prezent_core_tests)
