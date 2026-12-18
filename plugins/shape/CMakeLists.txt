cmake_minimum_required(VERSION 3.22)

# Universal binary for Apple silicon and Intel. Must be set before project().
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Architectures to build")
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")

project(TideShape VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ------------------------------------------------------------------------------
# Options
set(TIDE_JUCE_DIR "" CACHE PATH "Use a local JUCE checkout instead of downloading one")
set(TIDE_JUCE_TAG "9.0.7" CACHE STRING "JUCE release to download when TIDE_JUCE_DIR is empty")
set(TIDE_BUNDLE_ID_PREFIX "com.tide" CACHE STRING "Reverse-DNS prefix for bundle IDs; use one you own")
option(TIDE_COPY_AFTER_BUILD "Install the AU into ~/Library/Audio/Plug-Ins after each build" OFF)
option(TIDE_BUILD_TESTS "Build the JUCE-free DSP tests" ON)
option(TIDE_BUILD_SNAPSHOT "Build the tool that renders the editor to a PNG (scripts/snapshot.sh)" OFF)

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

# The shared Tide look-and-feel: a verbatim copy of Tide Press's module (scripts/sync-style.sh).
juce_add_module("${CMAKE_CURRENT_SOURCE_DIR}/shared/tide_style")

# ------------------------------------------------------------------------------
# Plug-in
set(TIDE_FORMATS AU Standalone)
if(CMAKE_GENERATOR STREQUAL "Xcode")
    # JUCE builds AUv3 app extensions with the Xcode generator only. The extension lives
    # inside the Standalone app, which is what registers it with the system.
    list(APPEND TIDE_FORMATS AUv3)
else()
    message(STATUS "Tide Shape: AUv3 is skipped; configure with -G Xcode to build it.")
endif()

juce_add_plugin(TideShape
    PRODUCT_NAME "Tide Shape"
    COMPANY_NAME "Tide"
    BUNDLE_ID "${TIDE_BUNDLE_ID_PREFIX}.shape"
    DESCRIPTION "Parametric filter and EQ"
    VERSION "${PROJECT_VERSION}"
    FORMATS ${TIDE_FORMATS}

    # Four-character codes identify the plug-in to Logic and are stored in sessions: never change them.
    # Manufacturer codes need at least one capital letter (all-lowercase codes are reserved by Apple).
    PLUGIN_MANUFACTURER_CODE Tide
    PLUGIN_CODE TdSh

    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE

    AU_MAIN_TYPE kAudioUnitType_Effect
    AU_SANDBOX_SAFE TRUE
    AU_EXPORT_PREFIX TideShapeAU

    HARDENED_RUNTIME_ENABLED TRUE
    HARDENED_RUNTIME_OPTIONS com.apple.security.device.audio-input
    APP_SANDBOX_ENABLED TRUE
    APP_SANDBOX_OPTIONS com.apple.security.device.audio-input
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Tide Shape processes audio from your input device in standalone mode."

    COPY_PLUGIN_AFTER_BUILD ${TIDE_COPY_AFTER_BUILD})

set(TIDE_SHAPE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Parameters.cpp
    Source/Presets.cpp
    Source/ui/SpectrumAnalyser.cpp
    Source/ui/EqDisplay.cpp
    Source/ui/BandColumn.cpp
    Source/ui/Controls.cpp)

# Shape's own colour in the Tide suite: coral pink (the shared tide_style reads these).
set(TIDE_SHAPE_STYLE_DEFINITIONS
    TIDE_ACCENT_COLOUR=0xffff4f7e
    TIDE_ACCENT_SOFT_COLOUR=0xff8c2443)

target_sources(TideShape PRIVATE ${TIDE_SHAPE_SOURCES})

target_include_directories(TideShape PRIVATE Source)

target_compile_definitions(TideShape PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    ${TIDE_SHAPE_STYLE_DEFINITIONS})

target_link_libraries(TideShape
    PRIVATE
        tide_style
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ------------------------------------------------------------------------------
# Snapshot tool: the same processor and editor in a console app, rendered offscreen.
if(TIDE_BUILD_SNAPSHOT)
    juce_add_console_app(TideShapeSnapshot)
    target_sources(TideShapeSnapshot PRIVATE tools/Snapshot.cpp ${TIDE_SHAPE_SOURCES})
    target_include_directories(TideShapeSnapshot PRIVATE Source)
    target_compile_definitions(TideShapeSnapshot PRIVATE
        JucePlugin_Name="Tide Shape"
        JucePlugin_VersionString="${PROJECT_VERSION}"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        ${TIDE_SHAPE_STYLE_DEFINITIONS})
    target_link_libraries(TideShapeSnapshot PRIVATE
        tide_style
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()

# ------------------------------------------------------------------------------
# DSP tests (no JUCE needed): ctest, or run tide_shape_dsp_tests directly.
if(TIDE_BUILD_TESTS)
    enable_testing()
    add_executable(tide_shape_dsp_tests tests/DspTests.cpp)
    target_include_directories(tide_shape_dsp_tests PRIVATE Source)
    add_test(NAME dsp COMMAND tide_shape_dsp_tests)
endif()
