cmake_minimum_required(VERSION 3.22)

if(APPLE)
    if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET STREQUAL "")
        set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment version")
    endif()
    if(NOT DEFINED CMAKE_OSX_ARCHITECTURES OR CMAKE_OSX_ARCHITECTURES STREQUAL "")
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS Universal Binary architectures")
    endif()
endif()

project(OpenRefStudio VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(FetchContent)

FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.6
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.8.1
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(JUCE Catch2)

function(openref_apply_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /permissive-)
        target_compile_definitions(${target_name} PRIVATE NOMINMAX _USE_MATH_DEFINES)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# ==============================================================================
# Target 1: OpenRefDSP (Headless static library, zero GUI dependencies)
# ==============================================================================
add_library(OpenRefDSP STATIC
    Source/Profiles/ProfileModels.h
    Source/Profiles/ProfileParser.h
    Source/Profiles/ProfileParser.cpp
    Source/Profiles/TranslationPresets.h
    Source/DSP/MicProfiles.h
    Source/DSP/BiquadCascade.h
    Source/DSP/BiquadCascade.cpp
    Source/DSP/FirSynthesizer.h
    Source/DSP/FirSynthesizer.cpp
    Source/DSP/CrossfeedBS2B.h
    Source/DSP/CrossfeedBS2B.cpp
    Source/DSP/DualStageEngine.h
    Source/DSP/DualStageEngine.cpp
    Source/DSP/RoomMeasurer.h
    Source/DSP/RoomMeasurer.cpp
)

target_include_directories(OpenRefDSP PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_compile_definitions(OpenRefDSP PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_MODAL_LOOPS_PERMITTED=0
)

target_link_libraries(OpenRefDSP PUBLIC
    juce::juce_core
    juce::juce_audio_basics
    juce::juce_audio_formats
    juce::juce_dsp
)

openref_apply_warnings(OpenRefDSP)

# ==============================================================================
# Target 2: OpenRefPlugin (VST3, AU on macOS, Standalone)
# ==============================================================================
if(APPLE)
    set(OPENREF_PLUGIN_FORMATS VST3 AU Standalone)
else()
    set(OPENREF_PLUGIN_FORMATS VST3 Standalone)
endif()

juce_add_plugin(OpenRefPlugin
    COMPANY_NAME "OpenRef Audio"
    PRODUCT_NAME "OpenRef Studio"
    PLUGIN_MANUFACTURER_CODE Oref
    PLUGIN_CODE OrSt
    BUNDLE_ID "com.openrefaudio.openrefstudio"
    FORMATS ${OPENREF_PLUGIN_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "OpenRef Studio requires microphone access for integrated acoustic room measurement."
    VST3_CATEGORIES "Fx" "EQ" "Mastering"
    AU_MAIN_TYPE kAudioUnitType_Effect
    AU_EXPORT_PREFIX OpenRefStudioAU
)

target_sources(OpenRefPlugin PRIVATE
    Source/PluginProcessor.h
    Source/PluginProcessor.cpp
    Source/PluginEditor.h
    Source/PluginEditor.cpp
    Source/Network/RepoManager.h
    Source/Network/RepoManager.cpp
    Source/UI/ResponseGraph.h
    Source/UI/ResponseGraph.cpp
    Source/UI/ProfileBrowser.h
    Source/UI/ProfileBrowser.cpp
    Source/UI/MeasurementWizard.h
    Source/UI/MeasurementWizard.cpp
)

target_include_directories(OpenRefPlugin PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_compile_definitions(OpenRefPlugin PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_MODAL_LOOPS_PERMITTED=0
)

target_link_libraries(OpenRefPlugin PRIVATE
    OpenRefDSP
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
)

openref_apply_warnings(OpenRefPlugin)

# ==============================================================================
# Target 3: OpenRefTests (Catch2 DSP & Parser unit tests)
# ==============================================================================
add_executable(OpenRefTests
    Tests/DSPTests.cpp
)

target_include_directories(OpenRefTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_link_libraries(OpenRefTests PRIVATE
    OpenRefDSP
    Catch2::Catch2WithMain
)

openref_apply_warnings(OpenRefTests)

enable_testing()
add_test(NAME OpenRefTests COMMAND OpenRefTests)
