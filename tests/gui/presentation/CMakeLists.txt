# Configure separately. Never change the default player or the registered GUI suite.
cmake_minimum_required(VERSION 3.21)
project(ZopanaPresentation LANGUAGES CXX)

option(ZOPANA_TEST_D3D11 "Present the offscreen OpenGL frame with QRhiWidget and D3D11" OFF)
set(BUILD_TESTING OFF CACHE BOOL "Skip the default CTest targets" FORCE)
find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGL OpenGLWidgets Svg Concurrent LinguistTools Test)
if(ZOPANA_TEST_D3D11)
    find_package(Qt6 6.11.3 EXACT REQUIRED COMPONENTS GuiPrivate)
endif()
add_subdirectory(../../.. player EXCLUDE_FROM_ALL)

if(ZOPANA_TEST_D3D11)
    target_sources(zopana_core PRIVATE d3d11widget.cpp d3d11widget.h)
    target_include_directories(zopana_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(zopana_core PUBLIC ZOPANA_TEST_D3D11)
    target_link_libraries(zopana_core PRIVATE Qt6::GuiPrivate D3d11 Dxgi Opengl32)
endif()

add_executable(zopana_playback_release ../playback/integration.cpp
    presentation.cpp presentation.h measurements.cpp measurements.h)
target_link_libraries(zopana_playback_release PRIVATE zopana_core Qt6::Test Dxgi Psapi)
target_include_directories(zopana_playback_release PRIVATE ../../support "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(zopana_playback_release PRIVATE /utf-8)
target_compile_definitions(zopana_playback_release PRIVATE ZOPANA_TEST_PRESENTATION NOMINMAX WIN32_LEAN_AND_MEAN)
add_custom_command(TARGET zopana_playback_release POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:mpv::mpv>" "$<TARGET_FILE_DIR:zopana_playback_release>"
    VERBATIM
)
