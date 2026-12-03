cmake_minimum_required(VERSION 3.22)

project(GS2XLL VERSION 1.3.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Portable standalone Windows 11 executable (no external vcruntime140.dll needed)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Fetch Steinberg ASIO SDK 2.3.4 headers on Windows (dual-licensed GPLv3) for full ASIO driver support
if(WIN32)
    include(FetchContent)
    FetchContent_Declare(
        asiosdk
        GIT_REPOSITORY https://github.com/audiosdk/asio.git
        GIT_TAG        496a0765b8bb9c26f764f22f9a9712a937177db2
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(asiosdk)
endif()

# Fetch JUCE 8.0.8 automatically (or allow user to pass -DJUCE_DIR=...)
if(DEFINED JUCE_DIR AND EXISTS "${JUCE_DIR}/CMakeLists.txt")
    add_subdirectory("${JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE")
else()
    include(FetchContent)
    FetchContent_Declare(
        JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.8
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(GS2XLL
    COMPANY_NAME                "VoyagerSquare"
    PLUGIN_MANUFACTURER_CODE    Voys
    PLUGIN_CODE                 Gs2x
    FORMATS                     VST3 Standalone
    PRODUCT_NAME                "GS-2XLL"
    IS_SYNTH                    TRUE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           TRUE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    VST3_CATEGORIES             Instrument Sampler Drum
)

juce_add_binary_data(GS2XLLAssets
    HEADER_NAME "GS2XLLAssets.h"
    NAMESPACE   GS2XLLAssets
    SOURCES
        assets/ui/chassis_base.png
        assets/ui/knob_main_vol.png
        assets/ui/knob_rec_gain.png
        assets/ui/data_wheel.png
        assets/ui/fader_cap.png
        assets/ui/pad_idle.png
        assets/ui/pad_pressed.png
        assets/ui/btn_pill_idle.png
        assets/ui/btn_pill_down.png
        assets/ui/btn_sq_white_idle.png
        assets/ui/btn_sq_white_down.png
        assets/ui/btn_sq_red_idle.png
        assets/ui/btn_sq_red_down.png
        assets/ui/cursor_cluster.png
)

target_sources(GS2XLL
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginProcessor.h
        Source/PluginEditor.cpp
        Source/PluginEditor.h
        Source/Engine/MpcTypes.h
        Source/Engine/SampleMemory.cpp
        Source/Engine/SampleMemory.h
        Source/Engine/ProgramModel.h
        Source/Engine/VoiceEngine.cpp
        Source/Engine/VoiceEngine.h
        Source/Engine/EffectsEngine.cpp
        Source/Engine/EffectsEngine.h
        Source/Engine/SequencerEngine.cpp
        Source/Engine/SequencerEngine.h
        Source/Engine/MpcFileFormat.cpp
        Source/Engine/MpcFileFormat.h
        Source/Engine/WasapiLoopbackCapture.cpp
        Source/Engine/WasapiLoopbackCapture.h
        Source/Engine/MpcOsController.cpp
        Source/Engine/MpcOsController.h
        Source/UI/LayoutMetrics.h
        Source/UI/LcdDisplayComponent.cpp
        Source/UI/LcdDisplayComponent.h
        Source/UI/HardwareControls.cpp
        Source/UI/HardwareControls.h
)

target_include_directories(GS2XLL
    PRIVATE
        Source
        Source/Engine
        Source/UI
    PUBLIC
        $<$<BOOL:${WIN32}>:${asiosdk_SOURCE_DIR}/common>
)

target_compile_definitions(GS2XLL
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        $<$<BOOL:${WIN32}>:JUCE_ASIO=1>
        $<$<BOOL:${WIN32}>:JUCE_WASAPI=1>
        $<$<BOOL:${WIN32}>:JUCE_WASAPI_EXCLUSIVE=1>
        $<$<BOOL:${WIN32}>:JUCE_DIRECTSOUND=1>
)

target_link_libraries(GS2XLL
    PRIVATE
        GS2XLLAssets
        juce::juce_audio_utils
        juce::juce_dsp
        $<$<BOOL:${WIN32}>:ole32>
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# Standalone C++ DSP & Hardware OS Verification Test
juce_add_console_app(gs2xll_engine_test
    PRODUCT_NAME "gs2xll_engine_test"
)
target_sources(gs2xll_engine_test
    PRIVATE
        tests/engine_smoke_test.cpp
        Source/Engine/SampleMemory.cpp
        Source/Engine/VoiceEngine.cpp
        Source/Engine/EffectsEngine.cpp
        Source/Engine/SequencerEngine.cpp
        Source/Engine/MpcFileFormat.cpp
        Source/Engine/WasapiLoopbackCapture.cpp
        Source/Engine/MpcOsController.cpp
)
target_include_directories(gs2xll_engine_test PRIVATE Source Source/Engine)
target_compile_definitions(gs2xll_engine_test PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(gs2xll_engine_test
    PRIVATE
        juce::juce_audio_formats
        juce::juce_audio_basics
        juce::juce_core
        $<$<BOOL:${WIN32}>:ole32>
)
