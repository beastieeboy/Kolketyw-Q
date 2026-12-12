cmake_minimum_required(VERSION 3.22)
project(KolektywQ VERSION 0.4.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")

option(KQ_BUILD_TESTS "Build offline test console app" OFF)

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt)
    add_subdirectory(JUCE)
elseif(DEFINED ENV{JUCE_DIR} AND EXISTS $ENV{JUCE_DIR}/CMakeLists.txt)
    add_subdirectory($ENV{JUCE_DIR} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.4
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(KQ_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND KQ_FORMATS AU)
endif()

juce_add_plugin(KolektywQ
    COMPANY_NAME "Kolektyw"
    PRODUCT_NAME "Kolektyw Q"
    BUNDLE_ID "pl.kolektyw.kolektywq"
    PLUGIN_MANUFACTURER_CODE Kolk
    PLUGIN_CODE KlQ1
    FORMATS ${KQ_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx EQ
    AU_MAIN_TYPE kAudioUnitType_Effect)

set(KQ_SOURCES
    Source/PluginProcessor.cpp
    Source/dsp/Design.cpp
    Source/gui/PluginEditor.cpp
    Source/gui/EqGraph.cpp
    Source/gui/BandPanel.cpp
    Source/gui/Logo.cpp)

target_sources(KolektywQ PRIVATE ${KQ_SOURCES})

target_compile_definitions(KolektywQ PUBLIC KQ_VERSION="${PROJECT_VERSION}"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(KolektywQ
    PRIVATE juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

if(KQ_BUILD_TESTS)
    juce_add_console_app(KQTests PRODUCT_NAME "KQTests")
    target_sources(KQTests PRIVATE tests/Tests.cpp ${KQ_SOURCES})
    target_include_directories(KQTests PRIVATE Source)
    target_compile_definitions(KQTests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 KQ_TESTS=1 KQ_VERSION="${PROJECT_VERSION}" JucePlugin_Name="Kolektyw Q"
        JucePlugin_IsSynth=0 JucePlugin_WantsMidiInput=0 JucePlugin_ProducesMidiOutput=0
        JucePlugin_IsMidiEffect=0 JucePlugin_EditorRequiresKeyboardFocus=1)
    target_link_libraries(KQTests PRIVATE
        juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
endif()
