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

# Focused reliability suites (one executable per subsystem so each can be run under sanitizers alone).
foreach(suite IN ITEMS persistence remote_api importers_hardening bridges)
    add_executable(prezent_test_${suite} test_${suite}.cpp)
    target_include_directories(prezent_test_${suite} PRIVATE
        ${CMAKE_SOURCE_DIR}/core/src
        ${CMAKE_SOURCE_DIR}/core/tests
        ${CMAKE_SOURCE_DIR}/engine/common
    )
    target_link_libraries(prezent_test_${suite} PRIVATE prezent_core_static ${PREZENT_SQLITE_TARGET})
    add_dependencies(prezent_test_${suite} prezent_sample_plugin)
    target_compile_definitions(prezent_test_${suite} PRIVATE
        PREZENT_SAMPLE_PLUGIN_PATH="$<TARGET_FILE:prezent_sample_plugin>"
    )
    if(MSVC)
        target_compile_options(prezent_test_${suite} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(prezent_test_${suite} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME prezent_test_${suite} COMMAND prezent_test_${suite})
endforeach()

# The HAP decoder lives in the engine tree and is not part of prezent_core_static.
target_sources(prezent_test_importers_hardening PRIVATE ${CMAKE_SOURCE_DIR}/engine/common/hap_decoder.cpp)
# Bridge reliability tests load the deliberately-faulty plugin alongside the sample plugin.
add_dependencies(prezent_test_bridges prezent_test_faulty_plugin)
if(WIN32)
    target_link_libraries(prezent_test_remote_api PRIVATE ws2_32)
endif()
