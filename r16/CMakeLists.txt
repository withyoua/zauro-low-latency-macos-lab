cmake_minimum_required(VERSION 3.22)
project(WideLab VERSION 0.1.0 LANGUAGES C CXX OBJCXX)
set(CMAKE_CXX_STANDARD 20)
set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE" CACHE PATH "JUCE source")
add_subdirectory("${JUCE_DIR}" juce EXCLUDE_FROM_ALL)
juce_add_plugin(NativeAll COMPANY_NAME "Orbit Audio" BUNDLE_ID "audio.orbit.zauro.lowlatency"
    PLUGIN_MANUFACTURER_CODE Orbt PLUGIN_CODE AzV1 VERSION 0.4.1 FORMATS VST3 VST3_AUTO_MANIFEST FALSE
    VST3_CATEGORIES Fx Spatial PRODUCT_NAME "zAuro Pro 2D-3D Upmixer 0.4.1 Low Latency")
target_sources(NativeAll PRIVATE native_wrapper.cpp)
target_compile_definitions(NativeAll PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(NativeAll PRIVATE juce::juce_audio_utils juce::juce_dsp)

target_sources(NativeAll PRIVATE pffft/pffft.c pffft/pffft_common.c)
set_source_files_properties(pffft/pffft.c pffft/pffft_common.c PROPERTIES COMPILE_DEFINITIONS PFFFT_STATIC_DEFINE)

# Apply only within the isolated plugin target directory, leaving the shared JUCE installation intact.
set_source_files_properties("${JUCE_DIR}/modules/juce_dsp/juce_dsp.cpp" PROPERTIES HEADER_FILE_ONLY TRUE)
set_source_files_properties("${JUCE_DIR}/modules/juce_dsp/juce_dsp.mm" PROPERTIES HEADER_FILE_ONLY TRUE)
set_source_files_properties(fft_backend.cpp PROPERTIES LANGUAGE OBJCXX)
target_sources(NativeAll PRIVATE fft_backend.cpp)
juce_add_console_app(WideRack PRODUCT_NAME WideRack)
target_sources(WideRack PRIVATE ../wide/rack.cpp)
target_compile_definitions(WideRack PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(WideRack PRIVATE juce::juce_audio_utils)

if(APPLE)
    target_sources(WideRack PRIVATE editor_probe.mm)
    target_include_directories(WideRack PRIVATE "${JUCE_DIR}/modules/juce_audio_processors/format_types/VST3_SDK")
endif()
