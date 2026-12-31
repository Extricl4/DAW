# Obsidian DAW - a light personal DAW built on JUCE + Tracktion Engine.
#
# Windows:  cmake -B build -G "Visual Studio 17 2022" -A x64
#           cmake --build build --config Release
#
# The engine (Tracktion Engine 3.2.0) and JUCE 8 are downloaded automatically the first time.
# To use copies you already have, pass -DTRACKTION_DIR=<path to tracktion_engine> (with modules/juce inside).
# ASIO is set up by itself: the SDK is downloaded from steinberg.net during the first cmake command.
# (A copy you unzipped yourself into third_party/asiosdk is used instead, if it's there.)

cmake_minimum_required(VERSION 3.22)

set(APP_DISPLAY "Obsidian DAW")      # the name you see: window title, exe, settings and projects folders
# the GitHub build number (CI passes it; Settings > Updates compares it with the newest release)
set(APP_BUILD_NUMBER "$ENV{BUILD_NUMBER}" CACHE STRING "")
set(APP_TARGET ObsidianDAW)           # the build's own name for it (no spaces)
project(${APP_TARGET} VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/MP)      # use every core when compiling
endif()

# ---------------------------------------------------------------- engine + JUCE
set(TRACKTION_DIR "" CACHE PATH "Optional: local tracktion_engine checkout (with modules/juce)")
include(FetchContent)

if (TRACKTION_DIR STREQUAL "")
    # The engine's own submodule link uses SSH, so JUCE is fetched separately over HTTPS,
    # pinned to the exact commit that Tracktion Engine 3.2.0 was built against.
    FetchContent_Declare(tracktion
        GIT_REPOSITORY https://github.com/Tracktion/tracktion_engine.git
        GIT_TAG        v3.2.0
        GIT_SHALLOW    TRUE
        GIT_SUBMODULES ""
        GIT_PROGRESS   TRUE)
    FetchContent_Declare(juce
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        19edd538429c93d277bf95b55aaa7e3eb545f951
        GIT_PROGRESS   TRUE)
    FetchContent_GetProperties(tracktion)
    if (NOT tracktion_POPULATED)
        FetchContent_Populate(tracktion)
    endif()
    FetchContent_GetProperties(juce)
    if (NOT juce_POPULATED)
        FetchContent_Populate(juce)
    endif()
    set(TE_DIR  ${tracktion_SOURCE_DIR})
    set(JUCE_DIR ${juce_SOURCE_DIR})
else()
    set(TE_DIR  ${TRACKTION_DIR})
    set(JUCE_DIR ${TRACKTION_DIR}/modules/juce)
endif()

include(cmake/JucePatches.cmake)
add_subdirectory(${JUCE_DIR} juce_build)
add_subdirectory(${TE_DIR}/modules tracktion_build)

# ---------------------------------------------------------------- a test plugin (build machine only)
# A tiny VST3 effect, so the build machine can check that plugin scanning finds plugins (--scantest).
option(OBSIDIAN_TEST_PLUGIN "Also build a tiny VST3 effect to test plugin scanning with" OFF)
if (OBSIDIAN_TEST_PLUGIN)
    juce_add_plugin(ObsidianTestGain
        COMPANY_NAME "Obsidian Test" PLUGIN_MANUFACTURER_CODE Obst PLUGIN_CODE Otg1
        FORMATS VST3 PRODUCT_NAME "Obsidian Test Gain"
        IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE NEEDS_MIDI_OUTPUT FALSE
        VST3_CATEGORIES Fx Dynamics)
    juce_generate_juce_header(ObsidianTestGain)
    target_sources(ObsidianTestGain PRIVATE Tests/TestGain.cpp)
    target_compile_definitions(ObsidianTestGain PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
                                                       JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_REPORT_APP_USAGE=0)
    target_link_libraries(ObsidianTestGain PRIVATE juce::juce_audio_utils)
endif()

# ---------------------------------------------------------------- the app
juce_add_gui_app(${APP_TARGET}
    PRODUCT_NAME "${APP_DISPLAY}"
    COMPANY_NAME "Personal"
    BUNDLE_ID "com.personal.obsidiandaw"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/obsidian-icon.png"
    MICROPHONE_PERMISSION_ENABLED TRUE)
juce_generate_juce_header(${APP_TARGET})

# the design's fonts (Inter and Roboto Mono, both SIL Open Font License), the Obsidian gem and the metronome
# (its sounds are made by Resources/make-metronome-sounds.py)
juce_add_binary_data(AppAssets SOURCES
    Resources/inter-400.ttf Resources/inter-500.ttf Resources/inter-600.ttf Resources/inter-700.ttf
    Resources/roboto-mono-400.ttf Resources/roboto-mono-500.ttf Resources/roboto-mono-600.ttf
    Resources/obsidian-icon.png
    Resources/metronome-click.wav Resources/metronome-accent.wav)

target_sources(${APP_TARGET} PRIVATE
    Source/Main.cpp
    Source/Core/Session.cpp
    Source/Core/AudioSetup.cpp
    Source/Core/Updater.cpp
    Source/Core/HitFinder.cpp
    Source/Core/WavePeaks.cpp
    Source/Core/CrashReport.cpp
    Source/UI/Waveform.cpp
    Source/UI/UITest.cpp
    Source/UI/ForeignWindow.cpp
    Source/Core/SelfTest.cpp
    Source/UI/Theme.cpp
    Source/UI/Widgets.cpp
    Source/UI/Arrangement.cpp
    Source/UI/TrackHeaders.cpp
    Source/UI/PianoRoll.cpp
    Source/UI/HumPanel.cpp
    Source/UI/AudioEditor.cpp
    Source/UI/Dialogs.cpp
    Source/UI/Mixer.cpp
    Source/UI/Browser.cpp
    Source/UI/Bars.cpp
    Source/UI/PluginWindows.cpp
    Source/UI/StartWindow.cpp
    Source/UI/MainComponent.cpp
    Source/UI/StressTest.cpp
    Source/UI/Bench.cpp
    Source/UI/MixMap.cpp
    # Obsidian's own stock plugins (their sound in Source/Stock/dsp, plain C++)
    Source/Stock/StockBase.cpp
    Source/Stock/StockUI.cpp
    Source/Stock/StockPlugins.cpp
    Source/Stock/Plugins/Dynamics.cpp
    Source/Stock/Plugins/Space.cpp
    Source/Stock/Plugins/Modulation.cpp
    Source/Stock/Plugins/Tone.cpp
    Source/Stock/Plugins/Tools.cpp)
target_include_directories(${APP_TARGET} PRIVATE Source)

target_compile_definitions(${APP_TARGET} PRIVATE
    APP_NAME="${APP_DISPLAY}"
    APP_BUILD="${APP_BUILD_NUMBER}"
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=0
    JUCE_PLUGINHOST_LADSPA=0
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_CATCH_UNHANDLED_EXCEPTIONS=1
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
    JUCE_WASAPI=1
    JUCE_DIRECTSOUND=0
    TRACKTION_ENABLE_TIMESTRETCH_SOUNDTOUCH=1)

# ASIO (Windows): the SDK is downloaded from Steinberg the first time, then ASIO is switched on.
# If the download can't happen (offline), the app is built with WASAPI and still works.
set(ASIO_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/asiosdk" CACHE PATH "Optional: your own copy of the ASIO SDK")
include(cmake/AsioSDK.cmake)
if (WIN32)
    mydaw_get_asio_sdk(ASIO_COMMON)
    if (ASIO_COMMON)
        message(STATUS "ASIO: on (${ASIO_COMMON})")
        target_compile_definitions(${APP_TARGET} PRIVATE JUCE_ASIO=1 MYDAW_HAS_ASIO=1)
        target_include_directories(${APP_TARGET} PRIVATE "${ASIO_COMMON}")
    else()
        message(WARNING "ASIO: off - the SDK couldn't be downloaded, so only Windows audio (WASAPI) is built in. "
                        "Connect to the internet and run the first cmake command again to get ASIO.")
    endif()
endif()

target_link_libraries(${APP_TARGET} PRIVATE
    AppAssets
    tracktion::tracktion_core
    tracktion::tracktion_engine
    tracktion::tracktion_graph
    juce::juce_audio_devices
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_recommended_config_flags)

# Windows: keep debug symbols (a .pdb next to the .exe) so a crash report names the functions involved.
# It doesn't make the program any slower.
if (MSVC)
    target_compile_options(${APP_TARGET} PRIVATE /Z7 /bigobj /utf-8)
    target_link_options(${APP_TARGET} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

# Optional: -DMYDAW_ASAN=ON builds with AddressSanitizer (finds memory errors while testing; slower).
option(MYDAW_ASAN "Build with AddressSanitizer" OFF)
if (MYDAW_ASAN AND NOT MSVC)
    target_compile_options(${APP_TARGET} PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    target_link_options(${APP_TARGET} PRIVATE -fsanitize=address)
endif()

if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(${APP_TARGET} PRIVATE "-latomic")
endif()
if (CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    target_compile_options(${APP_TARGET} PRIVATE -Wno-unknown-pragmas)
endif()
