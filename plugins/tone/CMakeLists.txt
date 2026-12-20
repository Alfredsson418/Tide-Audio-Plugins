# Tide Tone: parametric filter and EQ. Configured from the suite's CMakeLists.txt, which provides
# JUCE, tide_style, TIDE_FORMATS and the TIDE_* options.
project(TideTone VERSION 0.1.0 LANGUAGES C CXX)

juce_add_plugin(TideTone
    PRODUCT_NAME "Tide Tone"
    COMPANY_NAME "Tide"
    BUNDLE_ID "${TIDE_BUNDLE_ID_PREFIX}.tone"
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
    AU_EXPORT_PREFIX TideToneAU

    HARDENED_RUNTIME_ENABLED TRUE
    HARDENED_RUNTIME_OPTIONS com.apple.security.device.audio-input
    APP_SANDBOX_ENABLED TRUE
    APP_SANDBOX_OPTIONS com.apple.security.device.audio-input
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Tide Tone processes audio from your input device in standalone mode."

    COPY_PLUGIN_AFTER_BUILD ${TIDE_COPY_AFTER_BUILD})

set(TIDE_TONE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Parameters.cpp
    Source/Presets.cpp
    Source/ui/EqDisplay.cpp
    Source/ui/BandColumn.cpp
    Source/ui/Controls.cpp)

# Tone's own colour in the Tide suite: coral pink (the shared tide_style reads these).
set(TIDE_TONE_STYLE_DEFINITIONS
    TIDE_ACCENT_COLOUR=0xffff4f7e
    TIDE_ACCENT_SOFT_COLOUR=0xff8c2443)

target_sources(TideTone PRIVATE ${TIDE_TONE_SOURCES})

target_include_directories(TideTone PRIVATE Source)

target_compile_definitions(TideTone PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    ${TIDE_TONE_STYLE_DEFINITIONS})

target_link_libraries(TideTone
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
    juce_add_console_app(TideToneSnapshot)
    target_sources(TideToneSnapshot PRIVATE tools/Snapshot.cpp ${TIDE_TONE_SOURCES})
    target_include_directories(TideToneSnapshot PRIVATE Source)
    target_compile_definitions(TideToneSnapshot PRIVATE
        JucePlugin_Name="Tide Tone"
        JucePlugin_VersionString="${PROJECT_VERSION}"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        ${TIDE_TONE_STYLE_DEFINITIONS})
    target_link_libraries(TideToneSnapshot PRIVATE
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
