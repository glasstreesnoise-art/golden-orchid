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
    VERSION 0.1.0.0
    DESCRIPTION "Golden Orchid - Minimal Native VST3 Instrument"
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
            resource/goldenorchid.rc
    )
    if(MSVC)
        target_compile_options(golden_orchid PRIVATE /W4 /utf-8)
    endif()
endif()
