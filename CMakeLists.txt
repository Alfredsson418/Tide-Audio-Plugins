cmake_minimum_required(VERSION 3.22)

# Universal binary for Apple silicon and Intel. Must be set before project().
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Architectures to build")
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")

# The Tide suite: one JUCE, one shared style, every plug-in under plugins/.
project(Tide LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ------------------------------------------------------------------------------
# Options
set(TIDE_JUCE_DIR "" CACHE PATH "Use a local JUCE checkout instead of downloading one")
set(TIDE_JUCE_TAG "9.0.7" CACHE STRING "JUCE release to download when TIDE_JUCE_DIR is empty")
set(TIDE_BUNDLE_ID_PREFIX "com.tide" CACHE STRING "Reverse-DNS prefix for bundle IDs; use one you own")
set(TIDE_PLUGINS "" CACHE STRING "Plug-ins to configure, e.g. \"press;shape\" (empty: every folder in plugins/)")
option(TIDE_COPY_AFTER_BUILD "Install the AU into ~/Library/Audio/Plug-Ins after each build" OFF)
option(TIDE_BUILD_TESTS "Build the JUCE-free DSP tests" ON)
option(TIDE_BUILD_SNAPSHOT "Build the tools that render each editor to a PNG (scripts/snapshot.sh)" OFF)
option(TIDE_LITE "Lite build: same plug-ins and sound, without glass, reactive lights, character touches or 60 fps displays" OFF)
if(TIDE_LITE)
    add_compile_definitions(TIDE_LITE=1)
endif()

# ------------------------------------------------------------------------------
# JUCE
if(TIDE_JUCE_DIR)
    add_subdirectory("${TIDE_JUCE_DIR}" JUCE EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG "${TIDE_JUCE_TAG}"
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# The shared Tide look-and-feel. Its sources compile inside each plug-in's target, so each one
# gets its own TIDE_ACCENT_COLOUR.
juce_add_module("${CMAKE_CURRENT_SOURCE_DIR}/shared/tide_style")

# The sample FIFO and spectrum analyser, for the plug-ins that draw a spectrum.
juce_add_module("${CMAKE_CURRENT_SOURCE_DIR}/shared/tide_analysis")

# JUCE builds AUv3 app extensions with the Xcode generator only. The extension lives inside the
# Standalone app, which is what registers it with the system.
set(TIDE_FORMATS AU Standalone)
if(CMAKE_GENERATOR STREQUAL "Xcode")
    list(APPEND TIDE_FORMATS AUv3)
else()
    message(STATUS "Tide: AUv3 is skipped; configure with -G Xcode to build it.")
endif()

if(TIDE_BUILD_TESTS)
    enable_testing()
endif()

# Shared DSP: header-only, JUCE-free engine code used by more than one plug-in.
# Link it to get shared/ on the include path: #include "tide_dsp/Filters.h".
add_library(tide_dsp INTERFACE)
target_include_directories(tide_dsp INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/shared")
if(TIDE_BUILD_TESTS)
    add_executable(tide_dsp_tests shared/tide_dsp/tests/DspTests.cpp)
    target_link_libraries(tide_dsp_tests PRIVATE tide_dsp)
    add_test(NAME tide_dsp COMMAND tide_dsp_tests)
endif()

# ------------------------------------------------------------------------------
# Plug-ins
if(TIDE_PLUGINS)
    set(tide_plugin_dirs ${TIDE_PLUGINS})
else()
    file(GLOB tide_plugin_dirs RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/plugins"
        CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/plugins/*/CMakeLists.txt")
    list(TRANSFORM tide_plugin_dirs REPLACE "/CMakeLists.txt$" "")
    list(SORT tide_plugin_dirs)
endif()

foreach(plugin IN LISTS tide_plugin_dirs)
    add_subdirectory("plugins/${plugin}")
endforeach()
