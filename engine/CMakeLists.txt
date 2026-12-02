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
            "-framework CoreVideo"
            "-framework CoreGraphics"
            "-framework CoreText"
            "-framework ImageIO"
            "-framework IOSurface"
            "-framework Foundation"
    )
    target_compile_options(prezent_engine PRIVATE -fobjc-arc -Wall -Wextra)
elseif(WIN32)
    add_library(prezent_engine SHARED
        common/hap_decoder.cpp
        windows/d3d11_renderer.cpp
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
            mmdevapi
    )
    target_compile_definitions(prezent_engine PRIVATE PREZENT_ENGINE_EXPORTS UNICODE _UNICODE)
    if(MSVC)
        target_compile_options(prezent_engine PRIVATE /W4 /permissive- /utf-8)
    endif()
endif()
