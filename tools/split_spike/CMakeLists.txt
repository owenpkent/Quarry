cmake_minimum_required(VERSION 3.22)

# Standalone on purpose, like tools/screen_spike: no JUCE, no Quarry, Windows SDK only. It
# configures and builds in seconds and can be thrown away without touching the app's build.
project(split_spike LANGUAGES CXX)

if (NOT WIN32)
    message(FATAL_ERROR "Media Foundation is a Windows API. This tool is Windows-only.")
endif()

add_executable(split_spike split_spike.cpp)

target_compile_features(split_spike PRIVATE cxx_std_17)

target_compile_definitions(split_spike PRIVATE
    UNICODE
    _UNICODE
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00)

target_link_libraries(split_spike PRIVATE
    d3d11
    mf mfplat mfreadwrite mfuuid
    ole32 propsys)

if (MSVC)
    target_compile_options(split_spike PRIVATE /W4 /permissive-)
endif()
