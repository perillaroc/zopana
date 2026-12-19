cmake_minimum_required(VERSION 3.21)

set(ZOPANA_VERSION "0.0.0" CACHE STRING "Zopana version (major.minor.patch)")
if(NOT ZOPANA_VERSION MATCHES "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)$")
    message(FATAL_ERROR "ZOPANA_VERSION must be major.minor.patch without leading zeros.")
endif()
foreach(component IN ITEMS "${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}" "${CMAKE_MATCH_3}")
    if(component GREATER 65535)
        message(FATAL_ERROR "Each ZOPANA_VERSION component must fit in a Windows version resource (0-65535).")
    endif()
endforeach()
project(zopana VERSION "${ZOPANA_VERSION}" LANGUAGES CXX)

if(NOT MSVC OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "The libmpv SDK requires an MSVC x64 build. Use the VS 2022 x64 Developer PowerShell.")
endif()

find_package(Qt6 CONFIG QUIET COMPONENTS Widgets OpenGL OpenGLWidgets Svg Concurrent LinguistTools)
if(NOT Qt6_FOUND)
    message(FATAL_ERROR
        "Set CMAKE_PREFIX_PATH to a Qt 6 MSVC x64 kit containing Qt6Config.cmake "
        "and the Widgets, OpenGL, OpenGLWidgets, Svg, Concurrent and LinguistTools packages under lib/cmake. "
        "${Qt6_NOT_FOUND_MESSAGE}")
endif()

set(MPV_ROOT "" CACHE PATH "Root of the Windows x64 libmpv SDK")
if(NOT MPV_ROOT)
    message(FATAL_ERROR "Set -DMPV_ROOT:PATH=<SDK directory> containing include/mpv, libmpv.lib and libmpv-2.dll.")
endif()
foreach(file IN ITEMS include/mpv/client.h include/mpv/render.h include/mpv/render_gl.h libmpv.lib libmpv-2.dll)
    if(NOT EXISTS "${MPV_ROOT}/${file}" OR IS_DIRECTORY "${MPV_ROOT}/${file}")
        message(FATAL_ERROR "Missing file: ${MPV_ROOT}/${file}. Set -DMPV_ROOT:PATH=<SDK directory>.")
    endif()
endforeach()

add_library(mpv::mpv SHARED IMPORTED GLOBAL)
set_target_properties(mpv::mpv PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${MPV_ROOT}/include"
    IMPORTED_IMPLIB "${MPV_ROOT}/libmpv.lib"
    IMPORTED_LOCATION "${MPV_ROOT}/libmpv-2.dll"
)

add_subdirectory(src)
set(zopana_resource "${CMAKE_CURRENT_BINARY_DIR}/zopana.rc")
configure_file(resources/zopana.rc.in "${zopana_resource}" @ONLY)
add_executable(zopana WIN32 src/main.cpp "${zopana_resource}")
set_source_files_properties("${zopana_resource}" PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/resources"
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/brand/zopana.ico"
)
target_compile_features(zopana PRIVATE cxx_std_20)
target_link_libraries(zopana PRIVATE zopana_core)

set(QT_I18N_SOURCE_LANGUAGE en)
qt6_add_translations(
    TARGETS zopana_core
    SOURCE_TARGETS zopana_core zopana
    TS_FILES "${CMAKE_CURRENT_SOURCE_DIR}/translations/zopana_zh_CN.ts"
    PLURALS_TS_FILE "${CMAKE_CURRENT_SOURCE_DIR}/translations/zopana_en.ts"
    QM_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/src"
    RESOURCE_PREFIX "/i18n"
    LUPDATE_OPTIONS -locations none
    LRELEASE_OPTIONS -fail-on-unfinished -fail-on-invalid
)
set(qt_translations_dir "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}")
if(NOT EXISTS "${qt_translations_dir}/qtbase_zh_CN.qm")
    message(FATAL_ERROR "Install Qt translations (qttranslations) for the selected Qt kit.")
endif()
qt6_add_resources(zopana_core "zopana_qt_translations"
    PREFIX "/i18n" BASE "${qt_translations_dir}"
    FILES "${qt_translations_dir}/qtbase_zh_CN.qm"
)

add_custom_command(TARGET zopana POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:mpv::mpv>" "$<TARGET_FILE_DIR:zopana>"
    VERBATIM
)

option(BUILD_TESTING "Build Zopana tests" OFF)
include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
