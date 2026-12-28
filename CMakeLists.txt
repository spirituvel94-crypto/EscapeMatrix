cmake_minimum_required(VERSION 3.22)
project(EscapeMatrix VERSION 1.0.0)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(EscapeMatrix PRODUCT_NAME "Escape Matrix" FORMATS VST3 Standalone
  IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE NEEDS_WEBVIEW2 TRUE
  PLUGIN_MANUFACTURER_CODE Escm PLUGIN_CODE Emx1 VST3_CATEGORIES Instrument Synth)
juce_add_binary_data(UI SOURCES Source/ui.html)
target_sources(EscapeMatrix PRIVATE Source/Plugin.cpp)
target_compile_definitions(EscapeMatrix PUBLIC JUCE_WEB_BROWSER=1 JUCE_USE_CURL=0
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(EscapeMatrix PRIVATE UI juce::juce_audio_utils juce::juce_gui_extra
  PUBLIC juce::juce_recommended_config_flags)
