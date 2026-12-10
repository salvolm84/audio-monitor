cmake_minimum_required(VERSION 3.22)

project(AudioMonitor VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS deployment version")

set(JUCE_DIR "$ENV{HOME}/JUCE" CACHE PATH "Path to a local JUCE checkout (fetched automatically if missing)")
set(AM_FORMATS VST3 CACHE STRING "Plugin formats to build (e.g. \"VST3;AU\")")
option(AM_COPY_PLUGINS "Copy built plugins to the user plugin folders" ON)

if(EXISTS "${JUCE_DIR}/CMakeLists.txt")
    add_subdirectory("${JUCE_DIR}" JUCE)
else()
    include(FetchContent)
    message(STATUS "JUCE not found at ${JUCE_DIR}: fetching JUCE 8.0.12")
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.12
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
    set(JUCE_DIR "${juce_SOURCE_DIR}" CACHE PATH "" FORCE)
endif()

# Sources shared by both plugins (the shared-memory bus)
set(AM_SHARED_SOURCES
    Source/Shared/BusLayout.h
    Source/Shared/SharedMemoryRegion.h
    Source/Shared/SharedMemoryRegion.cpp
    Source/Shared/SharedBus.h
    Source/Shared/SharedBus.cpp
    Source/Shared/ReaperHost.h
    Source/Shared/ReaperHost.cpp
    Source/Shared/Theme.h)

function(am_configure_target target)
    # VST3 SDK headers (for REAPER's IReaperHostApplication, see Source/Shared/ReaperHost.cpp)
    target_include_directories(${target} PRIVATE Source
        "${JUCE_DIR}/modules/juce_audio_processors_headless/format_types/VST3_SDK")

    target_compile_definitions(${target}
        PUBLIC
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0)

    target_link_libraries(${target}
        PRIVATE
            juce::juce_audio_utils
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endfunction()

#==============================================================================
# AM Relay: lightweight insert that publishes its audio to the bus
#==============================================================================
juce_add_plugin(AMRelay
    COMPANY_NAME "SLM"
    BUNDLE_ID "com.slm.amrelay"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD ${AM_COPY_PLUGINS}
    PLUGIN_MANUFACTURER_CODE SLMm
    PLUGIN_CODE AmRl
    FORMATS ${AM_FORMATS}
    VST3_CATEGORIES Fx Analyzer
    AU_MAIN_TYPE kAudioUnitType_Effect
    PRODUCT_NAME "AM Relay")

target_sources(AMRelay PRIVATE
    ${AM_SHARED_SOURCES}
    Source/Relay/RelayProcessor.h
    Source/Relay/RelayProcessor.cpp
    Source/Relay/RelayEditor.h
    Source/Relay/RelayEditor.cpp)

am_configure_target(AMRelay)

#==============================================================================
# AM Monitor: global dashboard that analyses every relay
#==============================================================================
juce_add_plugin(AMMonitor
    COMPANY_NAME "SLM"
    BUNDLE_ID "com.slm.ammonitor"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD ${AM_COPY_PLUGINS}
    PLUGIN_MANUFACTURER_CODE SLMm
    PLUGIN_CODE AmMn
    FORMATS ${AM_FORMATS}
    VST3_CATEGORIES Fx Analyzer
    AU_MAIN_TYPE kAudioUnitType_Effect
    PRODUCT_NAME "AM Monitor")

target_sources(AMMonitor PRIVATE
    ${AM_SHARED_SOURCES}
    Source/Monitor/Dsp/LoudnessMeter.h
    Source/Monitor/Dsp/LoudnessMeter.cpp
    Source/Monitor/Dsp/TruePeakDetector.h
    Source/Monitor/Dsp/SpectrumAverager.h
    Source/Monitor/Dsp/PhaseCorrelator.h
    Source/Monitor/Dsp/PhaseCorrelator.cpp
    Source/Monitor/SourceAnalyzer.h
    Source/Monitor/SourceAnalyzer.cpp
    Source/Monitor/VirtualSource.h
    Source/Monitor/VirtualMixer.h
    Source/Monitor/VirtualMixer.cpp
    Source/Monitor/AnalysisEngine.h
    Source/Monitor/AnalysisEngine.cpp
    Source/Monitor/MonitorProcessor.h
    Source/Monitor/MonitorProcessor.cpp
    Source/Monitor/TimeView.h
    Source/Monitor/SourceTile.h
    Source/Monitor/SourceTile.cpp
    Source/Monitor/SourceSidebar.h
    Source/Monitor/SourceSidebar.cpp
    Source/Monitor/VirtualTrackPanel.h
    Source/Monitor/VirtualTrackPanel.cpp
    Source/Monitor/LoudnessReport.h
    Source/Monitor/LoudnessReport.cpp
    Source/Monitor/HelpOverlay.h
    Source/Monitor/HelpOverlay.cpp
    Source/Monitor/MonitorEditor.h
    Source/Monitor/MonitorEditor.cpp)

am_configure_target(AMMonitor)

#==============================================================================
# Headless DSP tests (loudness / true-peak against known signals)
#==============================================================================
option(AM_BUILD_TESTS "Build DSP unit tests" ON)
if(AM_BUILD_TESTS)
    juce_add_console_app(AMTests PRODUCT_NAME "AMTests")
    target_sources(AMTests PRIVATE
        Tests/DspTests.cpp
        Source/Monitor/Dsp/LoudnessMeter.cpp
        Source/Monitor/Dsp/PhaseCorrelator.cpp
        Source/Monitor/SourceAnalyzer.cpp
        Source/Monitor/VirtualMixer.cpp
        Source/Shared/SharedMemoryRegion.cpp
        Source/Shared/SharedBus.cpp)
    target_include_directories(AMTests PRIVATE Source)
    target_compile_definitions(AMTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(AMTests PRIVATE juce::juce_core juce::juce_events juce::juce_audio_basics juce::juce_dsp juce::juce_gui_basics
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

    # Host-side validation of the built VST3s (loads them like a DAW)
    juce_add_console_app(AMHostTest PRODUCT_NAME "AMHostTest")
    target_sources(AMHostTest PRIVATE
        Tests/HostTest.cpp
        Source/Shared/SharedMemoryRegion.cpp
        Source/Shared/SharedBus.cpp)
    target_include_directories(AMHostTest PRIVATE Source)
    target_compile_definitions(AMHostTest PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=0)
    target_link_libraries(AMHostTest PRIVATE juce::juce_audio_utils
        PUBLIC juce::juce_recommended_config_flags)
    add_dependencies(AMHostTest AMRelay_VST3 AMMonitor_VST3)

    # Live check of relays inside a real host (see Tests/reaper/am_live_test.lua)
    juce_add_console_app(AMBusProbe PRODUCT_NAME "AMBusProbe")
    target_sources(AMBusProbe PRIVATE
        Tests/BusProbe.cpp
        Source/Shared/SharedMemoryRegion.cpp
        Source/Shared/SharedBus.cpp)
    target_include_directories(AMBusProbe PRIVATE Source)
    target_compile_definitions(AMBusProbe PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(AMBusProbe PRIVATE juce::juce_core juce::juce_events juce::juce_audio_basics juce::juce_audio_formats
        PUBLIC juce::juce_recommended_config_flags)

    # Analysis cost benchmark
    juce_add_console_app(AMBench PRODUCT_NAME "AMBench")
    target_sources(AMBench PRIVATE
        Tests/Benchmark.cpp
        Source/Monitor/Dsp/LoudnessMeter.cpp
        Source/Monitor/Dsp/PhaseCorrelator.cpp
        Source/Monitor/SourceAnalyzer.cpp
        Source/Monitor/VirtualMixer.cpp
        Source/Shared/SharedMemoryRegion.cpp
        Source/Shared/SharedBus.cpp)
    target_include_directories(AMBench PRIVATE Source)
    target_compile_definitions(AMBench PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(AMBench PRIVATE juce::juce_core juce::juce_events juce::juce_audio_basics juce::juce_dsp juce::juce_gui_basics
        PUBLIC juce::juce_recommended_config_flags)

    # Offscreen UI preview: simulated relays -> real Monitor editor -> PNGs
    juce_add_console_app(AMPreview PRODUCT_NAME "AMPreview")
    target_sources(AMPreview PRIVATE
        Tests/UiPreview.cpp
        ${AM_SHARED_SOURCES}
        Source/Monitor/Dsp/LoudnessMeter.cpp
        Source/Monitor/Dsp/PhaseCorrelator.cpp
        Source/Monitor/SourceAnalyzer.cpp
        Source/Monitor/VirtualMixer.cpp
        Source/Monitor/AnalysisEngine.cpp
        Source/Monitor/MonitorProcessor.cpp
        Source/Monitor/SourceTile.cpp
        Source/Monitor/SourceSidebar.cpp
        Source/Monitor/VirtualTrackPanel.cpp
        Source/Monitor/LoudnessReport.cpp
        Source/Monitor/HelpOverlay.cpp
        Source/Monitor/MonitorEditor.cpp)
    target_include_directories(AMPreview PRIVATE Source)
    target_compile_definitions(AMPreview PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1
        JucePlugin_Name="AM Monitor")
    target_link_libraries(AMPreview PRIVATE juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags)
endif()
