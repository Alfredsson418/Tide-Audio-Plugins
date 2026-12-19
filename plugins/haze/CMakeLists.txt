# Tide Haze: tape and cassette wear, aged with one Memory knob. Configured from the suite's
# CMakeLists.txt, which provides JUCE, tide_style, TIDE_FORMATS and the TIDE_* options.
project(TideHaze VERSION 0.1.0 LANGUAGES C CXX)

juce_add_plugin(TideHaze
    PRODUCT_NAME "Tide Haze"
    COMPANY_NAME "Tide"
    BUNDLE_ID "${TIDE_BUNDLE_ID_PREFIX}.haze"
    DESCRIPTION "Tape and cassette wear: wow, flutter, saturation, hiss and dropouts"
    VERSION "${PROJECT_VERSION}"
    FORMATS ${TIDE_FORMATS}

    # Four-character codes identify the plug-in to Logic and are stored in sessions: never change them.
    # Manufacturer codes need at least one capital letter (all-lowercase codes are reserved by Apple).
    PLUGIN_MANUFACTURER_CODE Tide
    PLUGIN_CODE TdHz

    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE

    # A music effect: an effect that takes MIDI, for the notes that fire artefacts. Stored in
    # sessions with the codes: never change it once released.
    AU_MAIN_TYPE kAudioUnitType_MusicEffect
    AU_SANDBOX_SAFE TRUE
    AU_EXPORT_PREFIX TideHazeAU

    HARDENED_RUNTIME_ENABLED TRUE
    HARDENED_RUNTIME_OPTIONS com.apple.security.device.audio-input
    APP_SANDBOX_ENABLED TRUE
    APP_SANDBOX_OPTIONS com.apple.security.device.audio-input
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Tide Haze processes audio from your input device in standalone mode."

    COPY_PLUGIN_AFTER_BUILD ${TIDE_COPY_AFTER_BUILD})

set(TIDE_HAZE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Parameters.cpp
    Source/Presets.cpp
    Source/ui/HazeView.cpp)

# Haze's own colour in the Tide suite: champagne (the shared tide_style reads these).
set(TIDE_HAZE_STYLE_DEFINITIONS
    TIDE_ACCENT_COLOUR=0xffe3cfa0
    TIDE_ACCENT_SOFT_COLOUR=0xff5c5340)

target_sources(TideHaze PRIVATE ${TIDE_HAZE_SOURCES})

target_include_directories(TideHaze PRIVATE Source)

target_compile_definitions(TideHaze PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    ${TIDE_HAZE_STYLE_DEFINITIONS})

target_link_libraries(TideHaze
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
    juce_add_console_app(TideHazeSnapshot)
    target_sources(TideHazeSnapshot PRIVATE tools/Snapshot.cpp ${TIDE_HAZE_SOURCES})
    target_include_directories(TideHazeSnapshot PRIVATE Source)
    target_compile_definitions(TideHazeSnapshot PRIVATE
        JucePlugin_Name="Tide Haze"
        JucePlugin_VersionString="${PROJECT_VERSION}"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        ${TIDE_HAZE_STYLE_DEFINITIONS})
    target_link_libraries(TideHazeSnapshot PRIVATE
        tide_style
        tide_dsp
        juce::juce_audio_utils
        juce::juce_recommended_config_flags)
endif()

# ------------------------------------------------------------------------------
# DSP tests (no JUCE needed): ctest, or run tide_haze_dsp_tests directly.
if(TIDE_BUILD_TESTS)
    add_executable(tide_haze_dsp_tests tests/DspTests.cpp)
    target_include_directories(tide_haze_dsp_tests PRIVATE Source)
    target_link_libraries(tide_haze_dsp_tests PRIVATE tide_dsp)
    add_test(NAME haze_dsp COMMAND tide_haze_dsp_tests)
endif()
