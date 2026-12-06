cmake_minimum_required(VERSION 3.22)

# Universal binary (Intel + Apple Silicon). Must be set before project().
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING "Build architectures for macOS" FORCE)
endif()
set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Target macOS deployment version" FORCE)

project(Scattered VERSION 0.1.1 LANGUAGES C CXX OBJC OBJCXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
)
set(JUCE_BUILD_EXAMPLES OFF CACHE INTERNAL "")
set(JUCE_BUILD_EXTRAS OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(Scattered
    VERSION "0.1.1"
    COMPANY_NAME "Gary A. Newsome"
    COMPANY_COPYRIGHT "Gary A. Newsome"
    BUNDLE_ID "com.garyanewsome.Scattered"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE "Gary"
    PLUGIN_CODE "Scrd"
    FORMATS VST3 AU Standalone
    PRODUCT_NAME "Scattered"
)

target_sources(Scattered PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginProcessor.h
    Source/PluginEditor.cpp
    Source/PluginEditor.h
    Source/FastRandom.h
    Source/Biquad.h
    Source/DrumLibrary.h
    Source/PatternGenerator.h
    Source/ScatteredEngine.h
    Source/Destroy.h
    Source/MidiSource.h
    Source/MidiExport.h
    Source/ScatteredLookAndFeel.h
    Source/Presets.h
)

target_compile_definitions(Scattered PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)
target_include_directories(Scattered PRIVATE Source)

target_link_libraries(Scattered PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_dsp
    juce::juce_gui_extra
    juce::juce_gui_basics
    juce::juce_graphics
    juce::juce_events
    juce::juce_core
)

# Headless engine tests (not part of the default build):
#   cmake --build <dir> --target ScatteredTests && <dir>/ScatteredTests_artefacts/Release/ScatteredTests
juce_add_console_app(ScatteredTests PRODUCT_NAME "ScatteredTests")
set_target_properties(ScatteredTests PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(ScatteredTests PRIVATE
    Tests/ScatteredTests.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
)
target_include_directories(ScatteredTests PRIVATE Source)
# Modal loops: the tests pump the message queue to answer the save dialogs.
target_compile_definitions(ScatteredTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(ScatteredTests PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_dsp
    juce::juce_gui_extra
    juce::juce_gui_basics
    juce::juce_graphics
    juce::juce_events
    juce::juce_core
    juce::juce_recommended_config_flags
)
