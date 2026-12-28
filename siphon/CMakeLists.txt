cmake_minimum_required(VERSION 3.22)
project(SIPHON VERSION 1.0.1)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Windows: static C++ runtime so Siphon.exe runs without installing the VC++ redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Siphon: records any audio your Mac plays (system audio via ScreenCaptureKit) and lets you drag it into your DAW.
# Needs macOS 13+ (configure with -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0).
set(SIPHON_JUCE_PATH "" CACHE PATH "Optional local JUCE checkout")
if (SIPHON_JUCE_PATH)
    add_subdirectory(${SIPHON_JUCE_PATH} juce)
elseif (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE/CMakeLists.txt")
    add_subdirectory(../JUCE juce)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.4
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_gui_app(Siphon
    PRODUCT_NAME "Siphon"
    COMPANY_NAME "TokenWise"
    BUNDLE_ID com.tokenwise.siphon
    VERSION 1.0.1
    PLIST_TO_MERGE "<plist><dict><key>NSScreenCaptureUsageDescription</key><string>Siphon records the audio your Mac is playing so you can drag it into your DAW.</string><key>LSMinimumSystemVersion</key><string>13.0</string></dict></plist>")

juce_add_binary_data(SiphonData SOURCES
    ../Resources/SpaceMono-Regular.ttf
    ../Resources/SpaceMono-Bold.ttf)

target_sources(Siphon PRIVATE
    Source/Main.cpp
    Source/MainComponent.cpp)

if (APPLE)
    target_sources(Siphon PRIVATE Source/SystemAudioCapture_mac.mm)
    set_source_files_properties(Source/SystemAudioCapture_mac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(Siphon PRIVATE "-framework ScreenCaptureKit" "-framework CoreMedia" "-framework AVFoundation")
elseif (WIN32)
    target_sources(Siphon PRIVATE Source/SystemAudioCapture_win.cpp)
    target_link_libraries(Siphon PRIVATE ole32)
else()
    target_sources(Siphon PRIVATE Source/SystemAudioCapture_stub.cpp)
endif()

target_compile_definitions(Siphon PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:Siphon,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:Siphon,JUCE_VERSION>"
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Siphon
    PRIVATE
        SiphonData
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# BPM/key labelling test (console only, runs on any OS)
juce_add_console_app(SiphonAnalysisTest PRODUCT_NAME "SiphonAnalysisTest")
target_sources(SiphonAnalysisTest PRIVATE Tests/AnalysisTest.cpp)
target_compile_definitions(SiphonAnalysisTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SiphonAnalysisTest PRIVATE juce::juce_dsp PUBLIC juce::juce_recommended_config_flags)
