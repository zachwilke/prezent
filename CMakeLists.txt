cmake_minimum_required(VERSION 3.24)
if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Minimum macOS deployment version")
endif()
project(prezent VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(PREZENT_BUILD_TESTS "Build prezent-core unit tests" ON)
option(PREZENT_BUILD_ENGINE "Build platform-native GPU render engine" ON)

if(APPLE)
    enable_language(OBJCXX)
endif()

if(WIN32)
    add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

# Locate SQLite3 (system/Homebrew on macOS, vcpkg on Windows)
find_package(SQLite3 QUIET)
if(TARGET SQLite3::SQLite3)
    set(PREZENT_SQLITE_TARGET SQLite3::SQLite3)
elseif(TARGET SQLite::SQLite3)
    set(PREZENT_SQLITE_TARGET SQLite::SQLite3)
else()
    find_path(SQLITE3_INCLUDE_DIR sqlite3.h
        PATHS /opt/homebrew/opt/sqlite/include /usr/local/opt/sqlite/include /usr/include)
    find_library(SQLITE3_LIBRARY NAMES sqlite3
        PATHS /opt/homebrew/opt/sqlite/lib /usr/local/opt/sqlite/lib /usr/lib)
    if(SQLITE3_INCLUDE_DIR AND SQLITE3_LIBRARY)
        add_library(prezent_sqlite3 UNKNOWN IMPORTED)
        set_target_properties(prezent_sqlite3 PROPERTIES
            IMPORTED_LOCATION "${SQLITE3_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${SQLITE3_INCLUDE_DIR}"
        )
        set(PREZENT_SQLITE_TARGET prezent_sqlite3)
    else()
        message(FATAL_ERROR "SQLite3 not found. Install sqlite3 (macOS: brew install sqlite; Windows: vcpkg install \"sqlite3[fts5]:x64-windows\").")
    endif()
endif()

# Locate HarfBuzz + FreeType for deterministic cross-platform slide text rendering
find_package(PkgConfig QUIET)
set(PREZENT_HAS_HARFBUZZ OFF)
if(PkgConfig_FOUND)
    pkg_check_modules(HARFBUZZ QUIET IMPORTED_TARGET harfbuzz)
    pkg_check_modules(FREETYPE QUIET IMPORTED_TARGET freetype2)
    if(HARFBUZZ_FOUND AND FREETYPE_FOUND)
        set(PREZENT_HAS_HARFBUZZ ON)
        set(PREZENT_TEXT_LIBS PkgConfig::HARFBUZZ PkgConfig::FREETYPE)
    endif()
endif()
if(NOT PREZENT_HAS_HARFBUZZ)
    find_package(harfbuzz CONFIG QUIET)
    find_package(Freetype QUIET)
    if(harfbuzz_FOUND AND Freetype_FOUND)
        set(PREZENT_HAS_HARFBUZZ ON)
        set(PREZENT_TEXT_LIBS harfbuzz::harfbuzz Freetype::Freetype)
    endif()
endif()

if(PREZENT_HAS_HARFBUZZ)
    message(STATUS "Prezent deterministic text engine: HarfBuzz + FreeType ENABLED")
else()
    message(STATUS "Prezent deterministic text engine: HarfBuzz/FreeType not found (using platform fallback)")
endif()

if(PREZENT_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(core)
add_subdirectory(examples/sample_plugin)

if(PREZENT_BUILD_ENGINE)
    add_subdirectory(engine)
endif()

if(PREZENT_BUILD_TESTS)
    add_subdirectory(core/tests)
endif()
