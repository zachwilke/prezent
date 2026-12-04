if(APPLE)
    add_library(prezent_engine SHARED
        common/hap_decoder.cpp
        macos/metal_renderer.mm
    )
    target_include_directories(prezent_engine
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/common
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/macos
    )
    target_link_libraries(prezent_engine
        PUBLIC prezent_core
        PRIVATE
            "-framework Metal"
            "-framework QuartzCore"
            "-framework AppKit"
            "-framework AVFoundation"
            "-framework CoreAudio"
            "-framework CoreMedia"
            "-framework MediaToolbox"
            "-framework CoreVideo"
            "-framework CoreGraphics"
            "-framework CoreText"
            "-framework ImageIO"
            "-framework IOSurface"
            "-framework Foundation"
    )
    target_compile_options(prezent_engine PRIVATE -fobjc-arc -Wall -Wextra)
elseif(WIN32)
    configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/prezent_engine.rc.in
        ${CMAKE_CURRENT_BINARY_DIR}/prezent_engine.rc
        @ONLY
    )
    add_library(prezent_engine SHARED
        common/hap_decoder.cpp
        windows/d3d11_renderer.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/prezent_engine.rc
    )
    target_include_directories(prezent_engine
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/common
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/windows
    )
    target_link_libraries(prezent_engine
        PUBLIC prezent_core
        PRIVATE
            d3d11
            d3dcompiler
            dxgi
            d2d1
            dwrite
            mf
            mfplat
            mfreadwrite
            mfuuid
            windowscodecs
            user32
            gdi32
            ole32
            oleaut32
            uuid
    )
    # NOMINMAX: <windows.h> must not define min/max macros over std::min/std::max.
    target_compile_definitions(prezent_engine PRIVATE PREZENT_ENGINE_EXPORTS UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(MSVC)
        target_compile_options(prezent_engine PRIVATE /W4 /permissive- /utf-8)
        # Windows N / KN editions have no Media Foundation until the Media Feature Pack is installed.
        # Delay-loaded, the engine DLL still loads there; the renderer probes for these DLLs before its
        # first call into them (media_foundation_present in d3d11_renderer.cpp) and runs without video.
        target_link_options(prezent_engine PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll /DELAYLOAD:mf.dll)
        target_link_libraries(prezent_engine PRIVATE delayimp)
    endif()
endif()

if(PREZENT_BUILD_TESTS)
    target_compile_definitions(prezent_engine PRIVATE PREZENT_ENABLE_TEST_HOOKS=1)
    add_executable(prezent_engine_tests tests/test_engine_gpu.cpp)
    target_link_libraries(prezent_engine_tests PRIVATE prezent_engine prezent_core)
    if(MSVC)
        target_compile_options(prezent_engine_tests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(prezent_engine_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME prezent_engine_gpu_tests COMMAND prezent_engine_tests)
endif()
