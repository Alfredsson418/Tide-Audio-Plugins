# Tide Shape: parametric filter and EQ. Configured from the suite's CMakeLists.txt, which provides
# JUCE, tide_style, TIDE_FORMATS and the TIDE_* options.
project(TideShape VERSION 0.1.0 LANGUAGES C CXX)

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
        tide_analysis
        tide_dsp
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
        tide_analysis
        tide_dsp
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()

# ------------------------------------------------------------------------------
# DSP tests (no JUCE needed): ctest, or run tide_shape_dsp_tests directly.
if(TIDE_BUILD_TESTS)
    add_executable(tide_shape_dsp_tests tests/DspTests.cpp)
    target_include_directories(tide_shape_dsp_tests PRIVATE Source)
    target_link_libraries(tide_shape_dsp_tests PRIVATE tide_dsp)
    add_test(NAME shape_dsp COMMAND tide_shape_dsp_tests)
endif()
