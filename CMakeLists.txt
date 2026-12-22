cmake_minimum_required(VERSION 3.25.0)

set(SMTG_VST3_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/extern/vst3sdk"
    CACHE PATH "Path to the official Steinberg VST3 SDK checkout (MIT license, v3.8.1_build_84)"
)

if(NOT EXISTS "${SMTG_VST3_SDK_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "Steinberg VST3 SDK was not found at '${SMTG_VST3_SDK_DIR}'. "
        "Clone https://github.com/steinbergmedia/vst3sdk at commit "
        "3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96 (tag v3.8.1_build_84) with "
        "submodules 'base', 'cmake', 'pluginterfaces', and 'public.sdk', "
        "or pass -DSMTG_VST3_SDK_DIR=<path>."
    )
endif()

# Enforce a reproducible, minimal, MIT-only VST3 SDK build (no VSTGUI, no GPL deps, no examples).
set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "Disable SDK plug-in examples" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES OFF CACHE BOOL "Disable SDK hosting examples" FORCE)
set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "Disable VSTGUI for Milestone 1" FORCE)
set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "Do not symlink into system VST3 folder" FORCE)
set(SMTG_CREATE_BUNDLE_FOR_WINDOWS ON CACHE BOOL "Create standard VST3 bundle layout on Windows" FORCE)
set(SMTG_CREATE_MODULE_INFO ON CACHE BOOL "Generate Contents/Resources/moduleinfo.json" FORCE)
set(SMTG_RUN_VST_VALIDATOR ON CACHE BOOL "Run Steinberg validator post-build" FORCE)
set(SMTG_ADD_VST3_UTILITIES ON CACHE BOOL "Build moduleinfotool utility" FORCE)

if(WIN32)
    # Link MSVC runtime statically (/MT) so users do not need a specific VC++ Redistributable.
    set(SMTG_USE_STATIC_CRT ON CACHE BOOL "Use static C runtime on Windows" FORCE)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(SDK_ROOT "${SMTG_VST3_SDK_DIR}")
set(public_sdk_SOURCE_DIR "${SDK_ROOT}/public.sdk")
set(pluginterfaces_SOURCE_DIR "${SDK_ROOT}/pluginterfaces")

list(APPEND CMAKE_MODULE_PATH "${SDK_ROOT}/cmake/modules")
include(SMTG_VST3_SDK)

project(GoldenOrchid
    VERSION 0.5.0.0
    DESCRIPTION "Golden Orchid - Harmonic Chord Synth, Looper, Drums & Custom Tape Echo VST3"
    HOMEPAGE_URL "https://github.com/glasstreesnoise-art/golden-orchid"
    LANGUAGES C CXX
)

smtg_setup_platform_toolset()
smtg_setup_symbol_visibility()

include_directories("${SDK_ROOT}")

# Build core MIT-licensed VST3 SDK static libraries.
smtg_create_lib_base_target()
smtg_create_pluginterfaces_target()
smtg_create_public_sdk_common_target()
smtg_create_public_sdk_target()
smtg_create_public_sdk_hosting_target()

set(VST_SDK TRUE)

# Build official validator and moduleinfotool (required for bundle validation & moduleinfo.json).
add_subdirectory("${SDK_ROOT}/public.sdk/samples/vst-hosting" "${CMAKE_BINARY_DIR}/vst-hosting")
add_subdirectory("${SDK_ROOT}/public.sdk/samples/vst-utilities" "${CMAKE_BINARY_DIR}/vst-utilities")

# Register the Golden Orchid VST3 instrument plugin bundle.
smtg_add_vst3plugin(golden_orchid
    PACKAGE_NAME "Golden Orchid"
    SOURCES_LIST
        source/goldenorchidentry.cpp
)

target_sources(golden_orchid
    PRIVATE
        source/goldenorchidcids.h
        source/goldenorchidcontroller.cpp
        source/goldenorchidcontroller.h
        source/goldenorchidparamids.h
        source/goldenorchidprocessor.cpp
        source/goldenorchidprocessor.h
        source/version.h

        # Harmonic & musical engine
        source/music/music_types.h
        source/music/harmony_engine.h
        source/music/harmony_engine.cpp
        source/music/performance_engine.h
        source/music/performance_engine.cpp
        source/music/bass_engine.h
        source/music/bass_engine.cpp
        source/music/chord_looper.h
        source/music/chord_looper.cpp
        source/music/drum_sequencer.h
        source/music/drum_sequencer.cpp

        # Sound & FX DSP engines
        source/dsp/dsp_utils.h
        source/dsp/synth_voice.h
        source/dsp/synth_voice.cpp
        source/dsp/bass_synth.h
        source/dsp/bass_synth.cpp
        source/dsp/drum_synth.h
        source/dsp/drum_synth.cpp
        source/dsp/tape_echo.h
        source/dsp/tape_echo.cpp
        source/dsp/plate_reverb.h
        source/dsp/plate_reverb.cpp
        source/dsp/presets.h
        source/dsp/presets.cpp
        source/dsp/instrument_engine.h
        source/dsp/instrument_engine.cpp
)

target_include_directories(golden_orchid
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/source"
)

target_compile_features(golden_orchid
    PUBLIC
        cxx_std_17
)

target_link_libraries(golden_orchid
    PRIVATE
        sdk
)

if(SMTG_WIN)
    target_sources(golden_orchid
        PRIVATE
            source/gui/goldenorchidview.h
            source/gui/goldenorchidview.cpp
            resource/goldenorchid.rc
    )
    target_link_libraries(golden_orchid
        PRIVATE
            d2d1
            dwrite
            user32
            gdi32
    )
    target_compile_definitions(golden_orchid PRIVATE NOMINMAX)
    if(MSVC)
        target_compile_options(golden_orchid PRIVATE /W4 /utf-8 /permissive-)
    endif()
endif()

option(GOLDEN_ORCHID_BUILD_TESTS "Build standalone DSP/music regression test suite" OFF)
if(GOLDEN_ORCHID_BUILD_TESTS)
    enable_testing()
    find_package(Threads REQUIRED)
    add_executable(golden_orchid_tests
        tests/test_golden_orchid.cpp
        source/music/harmony_engine.cpp
        source/music/performance_engine.cpp
        source/music/bass_engine.cpp
        source/music/chord_looper.cpp
        source/music/drum_sequencer.cpp
        source/dsp/synth_voice.cpp
        source/dsp/bass_synth.cpp
        source/dsp/drum_synth.cpp
        source/dsp/tape_echo.cpp
        source/dsp/plate_reverb.cpp
        source/dsp/presets.cpp
        source/dsp/instrument_engine.cpp
    )
    target_include_directories(golden_orchid_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/source")
    target_compile_definitions(golden_orchid_tests PRIVATE GOLDEN_ORCHID_NO_VST3)
    target_compile_features(golden_orchid_tests PRIVATE cxx_std_17)
    target_link_libraries(golden_orchid_tests PRIVATE Threads::Threads)
    if(MSVC)
        target_compile_options(golden_orchid_tests PRIVATE /W4 /utf-8 /permissive-)
    endif()
    add_test(NAME golden_orchid_regression COMMAND golden_orchid_tests)
endif()
