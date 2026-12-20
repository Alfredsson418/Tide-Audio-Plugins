# Tide Digital: the sound of a lossy codec. Configured from the suite's CMakeLists.txt, which
# provides JUCE, tide_style, TIDE_FORMATS and the TIDE_* options.
project(TideDigital VERSION 0.1.0 LANGUAGES C CXX)

juce_add_plugin(TideDigital
    PRODUCT_NAME "Tide Digital"
    COMPANY_NAME "Tide"
    BUNDLE_ID "${TIDE_BUNDLE_ID_PREFIX}.digital"
    DESCRIPTION "The sound of a lossy codec: low bitrates, swirl and packet loss"
    VERSION "${PROJECT_VERSION}"
    FORMATS ${TIDE_FORMATS}

    # Four-character codes identify the plug-in to Logic and are stored in sessions: never change them.
    # Manufacturer codes need at least one capital letter (all-lowercase codes are reserved by Apple).
    PLUGIN_MANUFACTURER_CODE Tide
    PLUGIN_CODE TdEr

    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE

    AU_MAIN_TYPE kAudioUnitType_Effect
    AU_SANDBOX_SAFE TRUE
    AU_EXPORT_PREFIX TideDigitalAU

    HARDENED_RUNTIME_ENABLED TRUE
    HARDENED_RUNTIME_OPTIONS com.apple.security.device.audio-input
    APP_SANDBOX_ENABLED TRUE
    APP_SANDBOX_OPTIONS com.apple.security.device.audio-input
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Tide Digital processes audio from your input device in standalone mode."

    COPY_PLUGIN_AFTER_BUILD ${TIDE_COPY_AFTER_BUILD})

set(TIDE_DIGITAL_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Parameters.cpp
    Source/Presets.cpp
    Source/ui/DigitalView.cpp)

# Digital's own colour in the Tide suite: rust (the shared tide_style reads these).
set(TIDE_DIGITAL_STYLE_DEFINITIONS
    TIDE_ACCENT_COLOUR=0xffc4622d
    TIDE_ACCENT_SOFT_COLOUR=0xff5e2a14)

target_sources(TideDigital PRIVATE ${TIDE_DIGITAL_SOURCES})

target_include_directories(TideDigital PRIVATE Source)

target_compile_definitions(TideDigital PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    ${TIDE_DIGITAL_STYLE_DEFINITIONS})

target_link_libraries(TideDigital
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
    juce_add_console_app(TideDigitalSnapshot)
    target_sources(TideDigitalSnapshot PRIVATE tools/Snapshot.cpp ${TIDE_DIGITAL_SOURCES})
    target_include_directories(TideDigitalSnapshot PRIVATE Source)
    target_compile_definitions(TideDigitalSnapshot PRIVATE
        JucePlugin_Name="Tide Digital"
        JucePlugin_VersionString="${PROJECT_VERSION}"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        ${TIDE_DIGITAL_STYLE_DEFINITIONS})
    target_link_libraries(TideDigitalSnapshot PRIVATE
        tide_style
        tide_dsp
        juce::juce_audio_utils
        juce::juce_recommended_config_flags)
endif()

# ------------------------------------------------------------------------------
# DSP tests (no JUCE needed): ctest, or run tide_erode_dsp_tests directly.
if(TIDE_BUILD_TESTS)
    add_executable(tide_erode_dsp_tests tests/DspTests.cpp)
    target_include_directories(tide_erode_dsp_tests PRIVATE Source)
    target_link_libraries(tide_erode_dsp_tests PRIVATE tide_dsp)
    add_test(NAME erode_dsp COMMAND tide_erode_dsp_tests)
endif()
