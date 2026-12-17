cmake_minimum_required(VERSION 3.22)

project(Mbaawka
    VERSION 1.1.2
    DESCRIPTION "MBAAWKA — suite de mastering. Made By Diagnostic Music (Khus)"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    # static runtime: works on PCs without the Visual C++ redistributable (Cubase 5 era PCs)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(MBAAWKA_BUILD_TESTS "Build the DSP and assistant tests" ON)
option(MBAAWKA_BUILD_HOSTTEST "Build the VST3 host test (loads the plugin like a DAW)" ON)
option(MBAAWKA_LTO "Link-time optimisation for release builds" ON)
set(MBAAWKA_JUCE_DIR "" CACHE PATH "Optional path to a local JUCE checkout")

include(cmake/ArchitectureConfig.cmake)
include(cmake/Dependencies.cmake)

add_library(mbaawka_options INTERFACE)
if(MSVC)
    target_compile_options(mbaawka_options INTERFACE /W4 /permissive- /Zc:__cplusplus /MP /utf-8
        $<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/Oi> $<$<CONFIG:Release>:/fp:fast>)
    if(MBAAWKA_ARCH_X86)
        target_compile_options(mbaawka_options INTERFACE /arch:SSE2)
    endif()
    target_compile_definitions(mbaawka_options INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(mbaawka_options INTERFACE -Wall -Wextra -Wno-float-equal)
endif()

# DSP + assistant: plain C++ (no JUCE), shared by the plugin and the tests
add_library(MbaawkaCore STATIC
    src/dsp/MasterEngine.cpp
    src/assistant/MasterDoctor.cpp)
target_include_directories(MbaawkaCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(MbaawkaCore PUBLIC mbaawka_options)

juce_add_plugin(Mbaawka
    COMPANY_NAME "Diagnostic Music"
    COMPANY_WEBSITE "https://github.com/abdoulhamadywone-dot"
    BUNDLE_ID "com.diagnosticmusic.mbaawka"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE DgMu
    PLUGIN_CODE Mbwk
    FORMATS VST3 Standalone
    PRODUCT_NAME "MBAAWKA"
    VST3_CATEGORIES Fx Mastering Dynamics)

target_sources(Mbaawka PRIVATE
    src/plugin/PluginProcessor.cpp
    src/plugin/PluginEditor.cpp
    src/core/Lang.cpp
    src/core/Updater.cpp
    src/core/Journal.cpp
    src/ui/Style.cpp
    src/ui/Displays.cpp
    src/ui/Panels.cpp)

target_compile_definitions(Mbaawka PUBLIC
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:Mbaawka,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:Mbaawka,JUCE_VERSION>")

# a linker map next to the Windows plugin: turns the addresses of a crash journal into function names
if(MSVC)
    target_link_options(Mbaawka_VST3 PRIVATE /MAP)
endif()

target_link_libraries(Mbaawka PRIVATE
    MbaawkaCore
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_cryptography
    juce::juce_audio_formats
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
if(MBAAWKA_LTO)
    target_link_libraries(Mbaawka PRIVATE juce::juce_recommended_lto_flags)
endif()
if(NOT MSVC)
    target_compile_options(Mbaawka PRIVATE -Wno-float-equal)
endif()

# Single-file VST3 next to the bundle: the original VST3 layout, the only one old hosts such as
# Cubase 5 (2009) recognise. The installer puts this file in Common Files\VST3.
if(WIN32)
    add_custom_command(TARGET Mbaawka_VST3 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/dist/plugins/${MBAAWKA_ARCH_NAME}"
        COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:Mbaawka_VST3>"
                "${CMAKE_SOURCE_DIR}/dist/plugins/${MBAAWKA_ARCH_NAME}/MBAAWKA.vst3"
        COMMENT "Single-file VST3 for Cubase 5: dist/plugins/${MBAAWKA_ARCH_NAME}/MBAAWKA.vst3")
endif()

if(MBAAWKA_BUILD_TESTS)
    enable_testing()
    add_executable(MbaawkaTests tests/TestMbaawka.cpp)
    target_link_libraries(MbaawkaTests PRIVATE MbaawkaCore)
    add_test(NAME MbaawkaDspAndAssistant COMMAND MbaawkaTests)
endif()

if(MBAAWKA_BUILD_HOSTTEST)
    juce_add_console_app(MbaawkaHostTest PRODUCT_NAME "MBAAWKA Host Test")
    target_sources(MbaawkaHostTest PRIVATE tests/HostSmokeTest.cpp)
    target_compile_definitions(MbaawkaHostTest PRIVATE
        JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(MbaawkaHostTest PRIVATE
        juce::juce_audio_processors juce::juce_gui_basics juce::juce_recommended_config_flags ${CMAKE_DL_LIBS})
endif()

# the plugin's own code, driven directly (assistant end to end, presets, A/B, state)
if(MBAAWKA_BUILD_TESTS)
    juce_add_console_app(MbaawkaProcessorTest PRODUCT_NAME "MBAAWKA Processor Test")
    target_sources(MbaawkaProcessorTest PRIVATE
        tests/ProcessorTest.cpp src/plugin/PluginProcessor.cpp src/plugin/PluginEditor.cpp src/core/Lang.cpp src/core/Updater.cpp src/core/Journal.cpp
        src/ui/Style.cpp src/ui/Displays.cpp src/ui/Panels.cpp)
    target_compile_definitions(MbaawkaProcessorTest PRIVATE
        JucePlugin_VersionString="${PROJECT_VERSION}" JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_USE_MP3AUDIOFORMAT=1 MBAAWKA_UPDATE_NO_AUTOCHECK=1 MBAAWKA_UPDATE_NO_LAUNCH=1)
    target_link_libraries(MbaawkaProcessorTest PRIVATE MbaawkaCore juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography juce::juce_recommended_config_flags)
    add_test(NAME MbaawkaProcessor COMMAND MbaawkaProcessorTest)
    # the plugin's life in a host: window before audio, odd blocks, every rate, mono, damaged projects, many copies
    juce_add_console_app(MbaawkaLifecycleTest PRODUCT_NAME "MBAAWKA Lifecycle Test")
    target_sources(MbaawkaLifecycleTest PRIVATE
        tests/LifecycleTest.cpp src/plugin/PluginProcessor.cpp src/plugin/PluginEditor.cpp src/core/Lang.cpp src/core/Updater.cpp src/core/Journal.cpp
        src/ui/Style.cpp src/ui/Displays.cpp src/ui/Panels.cpp)
    target_compile_definitions(MbaawkaLifecycleTest PRIVATE
        JucePlugin_VersionString="${PROJECT_VERSION}" JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_USE_MP3AUDIOFORMAT=1 MBAAWKA_UPDATE_NO_AUTOCHECK=1 MBAAWKA_UPDATE_NO_LAUNCH=1)
    target_link_libraries(MbaawkaLifecycleTest PRIVATE MbaawkaCore juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography juce::juce_recommended_config_flags)
    add_test(NAME MbaawkaLifecycle COMMAND MbaawkaLifecycleTest)
    # screenshots of the interface (not a test: run by hand with MBAAWKA_SHOTS=<folder>)
    juce_add_console_app(MbaawkaShots PRODUCT_NAME "MBAAWKA Shots")
    target_sources(MbaawkaShots PRIVATE
        tests/Screenshots.cpp src/plugin/PluginProcessor.cpp src/plugin/PluginEditor.cpp src/core/Lang.cpp src/core/Updater.cpp src/core/Journal.cpp
        src/ui/Style.cpp src/ui/Displays.cpp src/ui/Panels.cpp)
    target_compile_definitions(MbaawkaShots PRIVATE
        JucePlugin_VersionString="${PROJECT_VERSION}" JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_USE_MP3AUDIOFORMAT=1 MBAAWKA_UPDATE_NO_AUTOCHECK=1 MBAAWKA_UPDATE_NO_LAUNCH=1)
    target_link_libraries(MbaawkaShots PRIVATE MbaawkaCore juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography juce::juce_recommended_config_flags)
endif()
