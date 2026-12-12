cmake_minimum_required(VERSION 3.22)
project(MixAuraVocalMixPremium VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

set(MIXAURA_DISTRIBUTION "COMMERCIAL" CACHE STRING "COMMERCIAL or TRIAL")
set_property(CACHE MIXAURA_DISTRIBUTION PROPERTY STRINGS COMMERCIAL TRIAL)
if(MIXAURA_DISTRIBUTION STREQUAL "TRIAL")
    set(MIXAURA_PRODUCT_NAME "MixAura Vocal Premium - VERSAO TESTE 7 DIAS")
    set(MIXAURA_PLUGIN_CODE MxTr)
    set(MIXAURA_BUNDLE_ID com.mixaura.vocalmixpremium.trial)
elseif(MIXAURA_DISTRIBUTION STREQUAL "COMMERCIAL")
    set(MIXAURA_PRODUCT_NAME "MixAura Vocal Premium - VERSAO PARA USO COMERCIAL")
    set(MIXAURA_PLUGIN_CODE MxVp)
    set(MIXAURA_BUNDLE_ID com.mixaura.vocalmixpremium)
else()
    message(FATAL_ERROR "MIXAURA_DISTRIBUTION must be COMMERCIAL or TRIAL")
endif()

set(JUCE_PATH "" CACHE PATH "Path to a local JUCE checkout (optional)")
set(MIXAURA_VST3_MANIFEST OFF CACHE BOOL "Generate VST3 moduleinfo.json" FORCE)

if(JUCE_PATH)
    add_subdirectory(${JUCE_PATH} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 7.0.12
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(MixAura
    COMPANY_NAME "MixAura"
    COMPANY_WEBSITE "https://mixaura.app"
    PLUGIN_MANUFACTURER_CODE Mxau
    PLUGIN_CODE ${MIXAURA_PLUGIN_CODE}
    PRODUCT_NAME "${MIXAURA_PRODUCT_NAME}"
    BUNDLE_ID ${MIXAURA_BUNDLE_ID}
    FORMATS VST3
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx Dynamics EQ
    VST3_AUTO_MANIFEST OFF
    COPY_PLUGIN_AFTER_BUILD FALSE)

juce_generate_juce_header(MixAura)
juce_add_binary_data(MixAuraAssets SOURCES Resources/dragon.jpg Resources/roars/roar_a.wav Resources/roars/roar_b.wav)

target_sources(MixAura PRIVATE Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_include_directories(MixAura PRIVATE Source)
target_compile_definitions(MixAura PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)
if(MIXAURA_DISTRIBUTION STREQUAL "TRIAL")
    target_compile_definitions(MixAura PRIVATE MIXAURA_TRIAL_BUILD=1)
endif()

target_link_libraries(MixAura
    PRIVATE juce::juce_audio_utils juce::juce_dsp MixAuraAssets
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)
if(WIN32)
    target_link_libraries(MixAura PRIVATE Crypt32)
endif()

if(MSVC)
    target_compile_options(MixAura PRIVATE /utf-8)
endif()
if(MINGW)
    target_compile_options(MixAura PUBLIC $<$<COMPILE_LANGUAGE:CXX>:-include$<SEMICOLON>cstring>)
    target_link_options(MixAura PUBLIC -static -static-libgcc -static-libstdc++)
endif()

option(MIXAURA_BUILD_TESTS "Build the MixAura DSP test executable" OFF)
if(MIXAURA_BUILD_TESTS)
    juce_add_console_app(MixAuraTests PRODUCT_NAME "MixAuraTests")
    juce_add_binary_data(MixAuraTestAssets SOURCES Resources/dragon.jpg Resources/roars/roar_a.wav Resources/roars/roar_b.wav)
    juce_generate_juce_header(MixAuraTests)
    target_sources(MixAuraTests PRIVATE Tests/ProcessorTests.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_include_directories(MixAuraTests PRIVATE Source)
    target_compile_definitions(MixAuraTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
    target_link_libraries(MixAuraTests PRIVATE juce::juce_audio_utils juce::juce_dsp MixAuraTestAssets juce::juce_recommended_config_flags)
    if(WIN32)
        target_link_libraries(MixAuraTests PRIVATE Crypt32)
    endif()
endif()
