find_package(Git QUIET)
set(zopana_build_info_source "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/buildinfo.cpp")
# Keep Debug builds incremental while still checking the Git revision and dirty flag.
string(TIMESTAMP zopana_configure_time "%Y-%m-%d %H:%M:%S UTC" UTC)
add_custom_target(zopana_build_info
    COMMAND "${CMAKE_COMMAND}"
        "-DOUTPUT=${zopana_build_info_source}"
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DVERSION=${PROJECT_VERSION}"
        "-DBUILD_TIME=$<$<CONFIG:Debug>:${zopana_configure_time}>"
        "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}"
        -P "${PROJECT_SOURCE_DIR}/cmake/generate-build-info.cmake"
    BYPRODUCTS "${zopana_build_info_source}"
    COMMENT "Recording Zopana build information"
    VERBATIM
)

add_library(zopana_core STATIC
    "${zopana_build_info_source}" buildinfo.h

    app/uilanguage.cpp app/uilanguage.h
    app/playbacksession.cpp app/playbacksession.h
    app/sessioncontroller.cpp app/sessioncontroller.h

    capture/captureservice.cpp capture/captureservice.h capture/framecomparison.h

    playback/mediastate.h
    playback/player.cpp playback/player.h
    playback/skippolicy.h

    playlist/folderscanner.cpp playlist/folderscanner.h
    playlist/mediafiles.cpp playlist/mediafiles.h
    playlist/metadataprobe.cpp playlist/metadataprobe.h
    playlist/playlistcontroller.cpp playlist/playlistcontroller.h
    playlist/playlistfile.cpp playlist/playlistfile.h
    playlist/playlistmetadata.h
    playlist/playlistmodel.cpp playlist/playlistmodel.h
    playlist/playlistsort.h
    playlist/relatedvideomode.h
    playlist/repeatmode.h

    settings/historystore.cpp settings/historystore.h
    settings/preferences.cpp settings/preferences.h
    settings/settingsstore.cpp settings/settingsstore.h

    video/videowidget.cpp video/videowidget.h
    video/viewgeometry.h

    ui/mainwindow.cpp ui/mainwindow.h
    ui/theme.cpp ui/theme.h

    ui/actions/menubuilder.cpp ui/actions/menubuilder.h
    ui/actions/playeractions.cpp ui/actions/playeractions.h
    ui/actions/playermenu.cpp ui/actions/playermenu.h

    ui/controls/controlbar.cpp ui/controls/controlbar.h
    ui/controls/controlwindow.cpp ui/controls/controlwindow.h
    ui/controls/framecontrols.cpp ui/controls/framecontrols.h
    ui/controls/framingpad.cpp ui/controls/framingpad.h
    ui/controls/mediacontrols.cpp ui/controls/mediacontrols.h
    ui/controls/navigationpreview.cpp ui/controls/navigationpreview.h
    ui/controls/savedviews.cpp ui/controls/savedviews.h

    ui/dialogs/aboutdialog.cpp ui/dialogs/aboutdialog.h
    ui/dialogs/playbackdialogs.cpp ui/dialogs/playbackdialogs.h
    ui/dialogs/settingsdialog.cpp ui/dialogs/settingsdialog.h

    ui/playlist/playlistcontrols.cpp ui/playlist/playlistcontrols.h
    ui/playlist/playlisthost.cpp ui/playlist/playlisthost.h
    ui/playlist/playlistpanel.cpp ui/playlist/playlistpanel.h

    ui/window/fullscreencontroller.cpp ui/window/fullscreencontroller.h
    ui/window/opacityslider.cpp ui/window/opacityslider.h
    ui/window/resizepreview.cpp ui/window/resizepreview.h
    ui/window/topmostcontroller.cpp ui/window/topmostcontroller.h
    ui/window/videosurface.cpp ui/window/videosurface.h
    ui/window/referenceoverlay.cpp ui/window/referenceoverlay.h
    ui/window/windowsizecontroller.cpp ui/window/windowsizecontroller.h
    ui/window/windowsizing.h
    ui/window/windowwidgets.h

    ../resources/player.qrc
)
add_dependencies(zopana_core zopana_build_info)
set_target_properties(zopana_core PROPERTIES AUTOMOC ON AUTORCC ON)
target_compile_features(zopana_core PUBLIC cxx_std_20)
target_compile_options(zopana_core PRIVATE /utf-8)
target_compile_definitions(zopana_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_include_directories(zopana_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(zopana_core PUBLIC Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Svg Qt6::Concurrent mpv::mpv)
target_link_libraries(zopana_core PRIVATE Dwmapi)

set(libmpv_license "${MPV_ROOT}/LICENSE.LGPL")
if(EXISTS "${libmpv_license}" AND NOT IS_DIRECTORY "${libmpv_license}")
    set_source_files_properties("${libmpv_license}" PROPERTIES QT_RESOURCE_ALIAS "libmpv.txt")
    qt6_add_resources(zopana_core "zopana_libmpv_license" PREFIX "/licenses" FILES "${libmpv_license}")
endif()
