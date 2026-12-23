cmake_minimum_required(VERSION 3.22)

project(JasonPark_Pitch01 VERSION 1.0.0 LANGUAGES C CXX)

# ---------------------------------------------------------------------------
# Build settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# JUCE 8 (official repository, stable tag 8.0.4)
# ---------------------------------------------------------------------------
include(FetchContent)

FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE
    GIT_PROGRESS   TRUE
)

FetchContent_MakeAvailable(JUCE)

# ---------------------------------------------------------------------------
# Embedded resources (Feelghood Edition antique-gold faceplate):
#   - panel_bg.png       : 2048 x 960 brushed antique-gold Pitch-01 faceplate
#                          (gold family look: brand, printed scales, photo knobs,
#                           hex-socket screws, OLED bezel and selector plates baked in)
#   - toggle_lever.png   : metal toggle lever sprite (152 x 152, pivot centred)
#   - signature_dark.png : JasonPark autograph sprite (512 x 301, transparent ink)
# ---------------------------------------------------------------------------
juce_add_binary_data(JasonParkPitchData
    SOURCES
        Resources/panel_bg.png
        Resources/toggle_lever.png
        Resources/signature_dark.png
)

# ---------------------------------------------------------------------------
# Plugin target: JasonPark Pitch-01  (build target: JasonPark_Pitch-01_VST3)
# ---------------------------------------------------------------------------
juce_add_plugin(JasonPark_Pitch-01
    COMPANY_NAME             "JasonPark Audio"
    PRODUCT_NAME             "JasonPark Pitch-01"
    VERSION                  1.0.0
    BUNDLE_ID                com.jasonparkaudio.jasonparkpitch01
    PLUGIN_MANUFACTURER_CODE Jprk
    PLUGIN_CODE              Jpt1
    DESCRIPTION              "Ultra-low-latency real-time vocal pitch corrector (YIN/CMND + TD-PSOLA)"
    IS_SYNTH                 FALSE
    NEEDS_MIDI_INPUT         FALSE
    NEEDS_MIDI_OUTPUT        FALSE
    IS_MIDI_EFFECT           FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD  FALSE
    FORMATS                  VST3 Standalone
    VST3_CATEGORIES          Fx
)

target_sources(JasonPark_Pitch-01
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/PluginProcessor.h
        Source/PluginEditor.h
        Source/PitchDsp.h
)

target_compile_features(JasonPark_Pitch-01 PUBLIC cxx_std_20)

if(MSVC)
    # Source files are UTF-8 (Korean comments / centre-dot captions); tell MSVC so.
    target_compile_options(JasonPark_Pitch-01 PRIVATE /utf-8)
endif()

target_compile_definitions(JasonPark_Pitch-01
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_STRICT_REFCOUNTEDPOINTER=1
)

target_link_libraries(JasonPark_Pitch-01
    PRIVATE
        JasonParkPitchData
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# ---------------------------------------------------------------------------
# Optional: numeric DSP verification (pure C++, no JUCE needed)
#   cmake -B build -DJASONPARK_BUILD_TESTS=ON && cmake --build build --target Pitch01DspTest
#   ctest --test-dir build -R Pitch01DspTest --output-on-failure
# ---------------------------------------------------------------------------
option(JASONPARK_BUILD_TESTS "Build the Pitch-01 DSP numeric verification test" OFF)
if(JASONPARK_BUILD_TESTS)
    enable_testing()
    add_executable(Pitch01DspTest tests/dsp_test.cpp)
    target_include_directories(Pitch01DspTest PRIVATE Source)
    target_compile_features(Pitch01DspTest PRIVATE cxx_std_20)
    add_test(NAME Pitch01DspTest COMMAND Pitch01DspTest)
endif()
