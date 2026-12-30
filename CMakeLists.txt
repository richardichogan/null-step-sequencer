cmake_minimum_required(VERSION 3.15)

project(StepSequencer VERSION 1.2.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    message(FATAL_ERROR "JUCE is missing. Run: git submodule update --init")
endif()
add_subdirectory(JUCE)

juce_add_plugin(StepSequencer
    COMPANY_NAME "Null Invocation"
    BUNDLE_ID "com.nullinvocation.stepsequencer"
    PLUGIN_MANUFACTURER_CODE NulI
    PLUGIN_CODE SSeq
    FORMATS AU VST3
    PRODUCT_NAME "Step Sequencer"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES "Instrument" "Fx"
)

juce_add_binary_data(NullFonts
    HEADER_NAME NullFonts.h
    NAMESPACE NullFonts
    SOURCES
        Source/look/fonts/HankenLight.ttf
        Source/look/fonts/HankenRegular.ttf
        Source/look/fonts/HankenMedium.ttf
)

target_sources(StepSequencer
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
)

target_compile_definitions(StepSequencer
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(StepSequencer
    PRIVATE
        juce::juce_audio_utils
        NullFonts
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# Plays the sequencer against a pretend host: build this, then run it
add_executable(SequencerTest EXCLUDE_FROM_ALL tests/SequencerTest.cpp)
target_compile_definitions(SequencerTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SequencerTest PRIVATE StepSequencer NullFonts juce::juce_audio_utils)
