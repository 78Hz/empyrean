cmake_minimum_required (VERSION 3.22)

project (Empyrean VERSION 1.0.0 LANGUAGES C CXX)

option (EMPYREAN_BUILD_PLUGIN "Build the VST3, CLAP, LV2 and standalone targets" ON)
option (EMPYREAN_BUILD_TESTS  "Build the engine tests and the benchmark" ON)
option (EMPYREAN_COPY_PLUGIN  "Install the plug-ins for the current user after building" OFF)

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_CXX_EXTENSIONS OFF)
set (CMAKE_CXX_VISIBILITY_PRESET hidden)
set (CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set (CMAKE_POSITION_INDEPENDENT_CODE ON)
set (CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

# A static runtime on Windows, so that the plug-ins need no redistributable package.
set (CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

get_property (EMPYREAN_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if (NOT EMPYREAN_MULTI_CONFIG AND NOT CMAKE_BUILD_TYPE)
    set (CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Dependencies are pinned to exact revisions. To use local copies, for example when offline, pass
# -DFETCHCONTENT_SOURCE_DIR_JUCE=<path> and likewise for CLAP_JUCE_EXTENSIONS and PFFFT.
include (FetchContent)

set (PFFFT_USE_TYPE_DOUBLE OFF CACHE BOOL "" FORCE)
set (INSTALL_PFFFT OFF CACHE BOOL "" FORCE)
FetchContent_Declare (pffft
    GIT_REPOSITORY https://github.com/marton78/pffft.git
    GIT_TAG        c136dfb36314058c8e2fcbca5cd5a113b083ea26
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable (pffft)

#===============================================================================
# The engine: plain C++, no framework.

add_library (empyrean_engine STATIC
    Source/dsp/AttenuationFilter.cpp
    Source/dsp/Biquad.cpp
    Source/dsp/Convolver.cpp
    Source/dsp/Diffuser.cpp
    Source/dsp/EarlyReflections.cpp
    Source/dsp/LateReverb.cpp
    Source/dsp/ModulatedReader.cpp
    Source/dsp/ReverbEngine.cpp
    Source/ir/ImpulseResponse.cpp)

target_include_directories (empyrean_engine PUBLIC Source)
target_link_libraries (empyrean_engine PUBLIC PFFFT)

if (MSVC)
    target_compile_options (empyrean_engine PRIVATE /W4 $<$<CONFIG:Release>:/O2>)
else()
    target_compile_options (empyrean_engine PRIVATE
        -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion
        -fno-math-errno -fno-trapping-math
        $<$<CONFIG:Release>:-O3>)
endif()

if (EMPYREAN_BUILD_TESTS)
    enable_testing()

    add_executable (empyrean_tests Tests/EngineTests.cpp)
    target_link_libraries (empyrean_tests PRIVATE empyrean_engine)
    add_test (NAME engine COMMAND empyrean_tests)

    add_executable (empyrean_benchmark Tests/Benchmark.cpp)
    target_link_libraries (empyrean_benchmark PRIVATE empyrean_engine)
endif()

#===============================================================================
# The plug-in.

if (NOT EMPYREAN_BUILD_PLUGIN)
    return()
endif()

FetchContent_Declare (juce
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        9.0.7
    GIT_SHALLOW    ON)

FetchContent_Declare (clap_juce_extensions
    GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
    GIT_TAG        b37119e4ddf7da3cc386370ae51831c6b37c0333
    EXCLUDE_FROM_ALL)

FetchContent_MakeAvailable (juce clap_juce_extensions)

juce_add_plugin (Empyrean
    PRODUCT_NAME                "Empyrean"
    DESCRIPTION                 "Algorithmic and convolution reverb"
    COMPANY_NAME                "78Hz"
    BUNDLE_ID                   "io.github.78hz.empyrean"
    PLUGIN_MANUFACTURER_CODE    78Hz
    PLUGIN_CODE                 Empy
    FORMATS                     VST3 LV2 Standalone
    LV2URI                      "https://github.com/78Hz/empyrean"
    VST3_CATEGORIES             Fx Reverb Stereo
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            FALSE
    NEEDS_MIDI_OUTPUT           FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    MICROPHONE_PERMISSION_ENABLED TRUE
    COPY_PLUGIN_AFTER_BUILD     ${EMPYREAN_COPY_PLUGIN})

clap_juce_extensions_plugin (TARGET Empyrean
    CLAP_ID        "io.github.78hz.empyrean"
    CLAP_FEATURES  audio-effect reverb stereo mono)

set (EMPYREAN_PLUGIN_SOURCES
    Source/plugin/ResponseLoader.cpp
    Source/plugin/Parameters.cpp
    Source/plugin/PluginProcessor.cpp
    Source/plugin/PresetManager.cpp
    Source/ui/CurveDisplay.cpp
    Source/ui/EmpyreanLookAndFeel.cpp
    Source/ui/PluginEditor.cpp
    Source/ui/PresetBar.cpp
    Source/ui/ResponsePanel.cpp)
target_sources (Empyrean PRIVATE ${EMPYREAN_PLUGIN_SOURCES})

target_compile_definitions (Empyrean PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    # Lets the tests run the message loop. The plug-in itself never opens a modal loop.
    $<$<BOOL:${EMPYREAN_BUILD_TESTS}>:JUCE_MODAL_LOOPS_PERMITTED=1>)

# The engine compares floats exactly on purpose: smoothed values land on their targets.
if (NOT MSVC)
    set_source_files_properties (${EMPYREAN_PLUGIN_SOURCES} Tests/PluginTests.cpp PROPERTIES COMPILE_OPTIONS -Wno-float-equal)
endif()

target_link_libraries (Empyrean
    PRIVATE
        empyrean_engine
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

#===============================================================================
# Tests of the plug-in as a whole: state, presets, layouts, and the editor.

if (EMPYREAN_BUILD_TESTS)
    juce_add_console_app (empyrean_plugin_tests)
    target_sources (empyrean_plugin_tests PRIVATE Tests/PluginTests.cpp)
    target_compile_definitions (empyrean_plugin_tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries (empyrean_plugin_tests PRIVATE
        Empyrean
        empyrean_engine
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags)
    add_test (NAME plugin COMMAND empyrean_plugin_tests)
endif()
