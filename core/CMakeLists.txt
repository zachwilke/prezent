set(PREZENT_CORE_SOURCES
    src/scripture/reference_parser.cpp
    src/scripture/scripture_search.cpp
    src/scripture/bible_importer.cpp
    src/importers/common/rtf_parser.cpp
    src/importers/common/protobuf_reader.cpp
    src/importers/propresenter/propresenter_importer.cpp
    src/importers/easyworship/easyworship_importer.cpp
    src/importers/formats/ecosystem_importers.cpp
    src/bundle/mini_zip.cpp
    src/bundle/pztpkg.cpp
    src/bundle/backup_and_schedule.cpp
    src/ecosystem/pco_sync.cpp
    src/ecosystem/byok_bible.cpp
    src/ecosystem/ccli_reporter.cpp
    src/ecosystem/song_providers.cpp
    src/ecosystem/public_domain_hymnal.cpp
    src/ecosystem/web_lyric_extractor.cpp
    src/production/edge_blend.cpp
    src/production/captions_i18n.cpp
    src/plugins/plugin_host.cpp
    src/layout/text_layout.cpp
    src/network/stage_server.cpp
    src/network/osc_dmx.cpp
    src/io/midi_engine.cpp
    src/broadcast/ndi_dynamic.cpp
    src/broadcast/decklink_engine.cpp
    src/audio/worship_pad_synth.cpp
    src/music/chord_transposer.cpp
    src/db/database.cpp
    src/show/show_engine.cpp
    src/show/http_api.cpp
    src/prezent_c_api.cpp
)

add_library(prezent_core SHARED ${PREZENT_CORE_SOURCES})
if(WIN32)
    configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/prezent_core.rc.in
        ${CMAKE_CURRENT_BINARY_DIR}/prezent_core.rc
        @ONLY
    )
    target_sources(prezent_core PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/prezent_core.rc)
endif()
add_library(prezent_core_static STATIC ${PREZENT_CORE_SOURCES})

foreach(tgt IN ITEMS prezent_core prezent_core_static)
    target_include_directories(${tgt}
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(${tgt} PRIVATE ${PREZENT_SQLITE_TARGET})
    if(WIN32)
        target_link_libraries(${tgt} PRIVATE ws2_32 winmm ole32 oleaut32)
    elseif(APPLE)
        target_link_libraries(${tgt} PRIVATE "-framework CoreMIDI" "-framework CoreFoundation")
    endif()
    if(PREZENT_HAS_HARFBUZZ)
        target_compile_definitions(${tgt} PRIVATE PREZENT_HAS_HARFBUZZ=1)
        target_link_libraries(${tgt} PRIVATE ${PREZENT_TEXT_LIBS})
    endif()
    if(MSVC)
        target_compile_options(${tgt} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${tgt} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

target_compile_definitions(prezent_core PRIVATE PREZENT_CORE_EXPORTS)
target_compile_definitions(prezent_core_static PUBLIC PREZENT_CORE_STATIC)

set_target_properties(prezent_core PROPERTIES
    OUTPUT_NAME "prezent_core"
    VERSION ${PROJECT_VERSION}
    SOVERSION 0
)
