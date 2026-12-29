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

function(presentation_target name source)
    add_executable(${name} ${source} presentation.cpp presentation.h dividertiming.h measurements.cpp measurements.h)
    target_link_libraries(${name} PRIVATE zopana_core Qt6::Test Dxgi Psapi)
    target_include_directories(${name} PRIVATE ../../support "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(${name} PRIVATE /utf-8)
    target_compile_definitions(${name} PRIVATE ZOPANA_TEST_PRESENTATION NOMINMAX WIN32_LEAN_AND_MEAN)
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:mpv::mpv>" "$<TARGET_FILE_DIR:${name}>"
        VERBATIM
    )
endfunction()

presentation_target(zopana_playback_release ../playback/integration.cpp)
presentation_target(zopana_rendering ../playback/rendering.cpp)
