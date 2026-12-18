# Tide Pulse: tremolo, auto-pan and harmonic tremolo. Configured from the suite's CMakeLists.txt, which
# provides JUCE, tide_style, TIDE_FORMATS and the TIDE_* options.
project(TidePulse VERSION 0.1.0 LANGUAGES C CXX)

juce_add_plugin(TidePulse
    PRODUCT_NAME "Tide Pulse"
    COMPANY_NAME "Tide"
    BUNDLE_ID "${TIDE_BUNDLE_ID_PREFIX}.pulse"
    DESCRIPTION "Tremolo, auto-pan and harmonic tremolo"
    VERSION "${PROJECT_VERSION}"
    FORMATS ${TIDE_FORMATS}

    # Four-character codes identify the plug-in to Logic and are stored in sessions: never change them.
    # Manufacturer codes need at least one capital letter (all-lowercase codes are reserved by Apple).
    PLUGIN_MANUFACTURER_CODE Tide
    PLUGIN_CODE TdPu

    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE

    AU_MAIN_TYPE kAudioUnitType_Effect
    AU_SANDBOX_SAFE TRUE
    AU_EXPORT_PREFIX TidePulseAU

    HARDENED_RUNTIME_ENABLED TRUE
    HARDENED_RUNTIME_OPTIONS com.apple.security.device.audio-input
    APP_SANDBOX_ENABLED TRUE
    APP_SANDBOX_OPTIONS com.apple.security.device.audio-input
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Tide Pulse processes audio from your input device in standalone mode."

    COPY_PLUGIN_AFTER_BUILD ${TIDE_COPY_AFTER_BUILD})

set(TIDE_PULSE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Parameters.cpp
    Source/Presets.cpp
    Source/ui/PulseView.cpp
    Source/ui/BandDisplay.cpp)

# Pulse's own colour in the Tide suite: lime yellow (the shared tide_style reads these).
set(TIDE_PULSE_STYLE_DEFINITIONS
    TIDE_ACCENT_COLOUR=0xffd6f25c
    TIDE_ACCENT_SOFT_COLOUR=0xff6a7d22)

target_sources(TidePulse PRIVATE ${TIDE_PULSE_SOURCES})

target_include_directories(TidePulse PRIVATE Source)

target_compile_definitions(TidePulse PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    ${TIDE_PULSE_STYLE_DEFINITIONS})

target_link_libraries(TidePulse
    PRIVATE
        tide_style
        tide_dsp
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ------------------------------------------------------------------------------
# Snapshot tool: the same processor and editor in a console app, rendered offscreen.
if(TIDE_BUILD_SNAPSHOT)
    juce_add_console_app(TidePulseSnapshot)
    target_sources(TidePulseSnapshot PRIVATE tools/Snapshot.cpp ${TIDE_PULSE_SOURCES})
    target_include_directories(TidePulseSnapshot PRIVATE Source)
    target_compile_definitions(TidePulseSnapshot PRIVATE
        JucePlugin_Name="Tide Pulse"
        JucePlugin_VersionString="${PROJECT_VERSION}"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        ${TIDE_PULSE_STYLE_DEFINITIONS})
    target_link_libraries(TidePulseSnapshot PRIVATE
        tide_style
        tide_dsp
        juce::juce_audio_utils
        juce::juce_recommended_config_flags)
endif()

# ------------------------------------------------------------------------------
# DSP tests (no JUCE needed): ctest, or run tide_pulse_dsp_tests directly.
if(TIDE_BUILD_TESTS)
    add_executable(tide_pulse_dsp_tests tests/DspTests.cpp)
    target_include_directories(tide_pulse_dsp_tests PRIVATE Source)
    target_link_libraries(tide_pulse_dsp_tests PRIVATE tide_dsp)
    add_test(NAME pulse_dsp COMMAND tide_pulse_dsp_tests)
endif()
