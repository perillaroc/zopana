find_package(Qt6 REQUIRED COMPONENTS Test)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(TEST_POWERSHELL pwsh REQUIRED)

get_filename_component(default_media "${PROJECT_SOURCE_DIR}/../../test-media/zopana-ui-v1" ABSOLUTE)
set(ZOPANA_TEST_MEDIA "${default_media}" CACHE PATH "Base GUI fixture directory (zopana-ui-v1)")
set(ZOPANA_TEST_ARCHIVE "${PROJECT_BINARY_DIR}/dist/zopana-windows-x64.zip" CACHE FILEPATH "Portable ZIP from this build")
set(test_bin "$<TARGET_FILE_DIR:zopana>")
set(qt_bin "$<TARGET_FILE_DIR:Qt6::Core>")
set(pwsh "${TEST_POWERSHELL}" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File)

function(test_program target)
    add_executable(${target} ${ARGN})
    target_link_libraries(${target} PRIVATE zopana_core Qt6::Test)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
    target_compile_options(${target} PRIVATE /utf-8)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
    # All probes run beside the application and share its deployed libmpv DLL.
    add_dependencies(${target} zopana)
endfunction()

add_custom_target(tests_headless)
function(headless_check name source)
    string(REPLACE "." "_" target "test_${name}")
    test_program(${target} headless/main.cpp "headless/${source}")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/headless")
    add_dependencies(tests_headless ${target})
    add_test(NAME "headless.${name}" COMMAND "${CMAKE_COMMAND}" -E env
        "PATH=${qt_bin};$ENV{PATH}" "QT_QPA_PLATFORM_PLUGIN_PATH=${qt_bin}/../plugins/platforms" ${ARGN} "$<TARGET_FILE:${target}>")
    set_tests_properties("headless.${name}" PROPERTIES LABELS headless)
endfunction()

headless_check(i18n.language i18n/language.cpp)
headless_check(settings.migration settings/migration.cpp)
headless_check(settings.storage settings/storage.cpp)
headless_check(settings.preferences settings/preferences.cpp)
headless_check(settings.write_protection settings/protected-directory.cpp
    ${pwsh} "${CMAKE_CURRENT_SOURCE_DIR}/headless/settings/test-write-protection.ps1")
headless_check(playlist.comparators playlist/comparators.cpp)
headless_check(playlist.shuffle playlist/shuffle.cpp)
headless_check(playlist.model playlist/model.cpp)
headless_check(playlist.related_names playlist/related-names.cpp)
headless_check(playlist.file_io playlist/file-io.cpp)
headless_check(playback.skip_policy playback/skip-policy.cpp)
headless_check(playback.time_input playback/time-input.cpp)
headless_check(playback.view_geometry playback/view-geometry.cpp)
headless_check(playback.frame_comparison playback/frame-comparison.cpp)

test_program(zopana_rendering gui/playback/rendering.cpp)
target_link_libraries(zopana_rendering PRIVATE Psapi)
test_program(zopana_resize_trace gui/benchmarks/resize.cpp)
target_link_libraries(zopana_resize_trace PRIVATE Comctl32)
set_target_properties(zopana_resize_trace PROPERTIES EXCLUDE_FROM_ALL TRUE)
test_program(zopana_framing_trace gui/benchmarks/framing.cpp)
target_link_libraries(zopana_framing_trace PRIVATE Psapi)
set_target_properties(zopana_framing_trace PROPERTIES EXCLUDE_FROM_ALL TRUE)
test_program(zopana_navigation_trace gui/benchmarks/navigation.cpp)
target_link_libraries(zopana_navigation_trace PRIVATE Psapi)
set_target_properties(zopana_navigation_trace PROPERTIES EXCLUDE_FROM_ALL TRUE)

# Keep the native presentation control independent of Qt and the player.
add_executable(zopana_wgl_memory EXCLUDE_FROM_ALL gui/benchmarks/wglmemory.cpp)
target_compile_features(zopana_wgl_memory PRIVATE cxx_std_20)
target_compile_options(zopana_wgl_memory PRIVATE /utf-8)
target_link_libraries(zopana_wgl_memory PRIVATE Opengl32 Gdi32 User32 Psapi)
set_target_properties(zopana_wgl_memory PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")

test_program(zopana_playback_trace gui/benchmarks/playbacktrace.cpp
    gui/benchmarks/switchmemory.cpp gui/benchmarks/switchlayers.cpp
    gui/benchmarks/decoderstudy.cpp gui/benchmarks/decoderseek.cpp
    gui/benchmarks/decoderswitch.cpp gui/benchmarks/decoderimages.cpp)
target_link_libraries(zopana_playback_trace PRIVATE Dxgi Pdh Psapi)
set_target_properties(zopana_playback_trace PROPERTIES EXCLUDE_FROM_ALL TRUE)
test_program(zopana_inspection_trace gui/benchmarks/inspection.cpp)
target_link_libraries(zopana_inspection_trace PRIVATE Psapi)
set_target_properties(zopana_inspection_trace PROPERTIES EXCLUDE_FROM_ALL TRUE)
test_program(zopana_language gui/i18n/language.cpp)
test_program(zopana_main_window gui/interface/main-window.cpp)
test_program(zopana_resize gui/interface/resize.cpp)
test_program(zopana_opacity gui/interface/opacity.cpp)
test_program(zopana_topmost gui/interface/topmost.cpp)
test_program(zopana_input gui/playback/input.cpp)
test_program(zopana_queue gui/playlist/queue.cpp)
test_program(zopana_tracks_capture gui/playback/tracks-capture.cpp)
test_program(zopana_session gui/settings/session.cpp)
test_program(zopana_interface_release gui/interface/release.cpp)
target_link_libraries(zopana_interface_release PRIVATE Ole32 Psapi)
test_program(zopana_portable_smoke gui/packaging/portable-smoke.cpp)
test_program(zopana_playback_preferences gui/settings/preferences.cpp)
test_program(zopana_playback_settings gui/settings/settings.cpp)
test_program(zopana_playback_seek gui/playback/seek.cpp)
test_program(zopana_playback_navigation gui/playback/navigation.cpp)
test_program(zopana_playback_frames gui/playback/frame-step.cpp)
test_program(zopana_playback_rotation gui/playback/rotation.cpp)
test_program(zopana_playback_metadata gui/playlist/metadata.cpp gui/playlist/metadata-scenarios.cpp)
test_program(zopana_playback_repeat gui/playback/repeat.cpp gui/playback/completion.cpp)
test_program(zopana_control_window gui/interface/control-window.cpp)
test_program(zopana_playback_skip gui/playback/skip.cpp)
test_program(zopana_playlist_sort gui/playlist/sort.cpp)
test_program(zopana_playlist_io gui/playlist/playlist-io.cpp)
test_program(zopana_playback_release gui/playback/integration.cpp)

add_test(NAME headless.i18n.catalogs COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/headless/i18n/catalogs.py")
set_tests_properties(headless.i18n.catalogs PROPERTIES LABELS headless)
add_test(NAME headless.reports.background COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/headless/reports/background.py")
set_tests_properties(headless.reports.background PROPERTIES LABELS headless)
add_test(NAME headless.reports.playback COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/headless/reports/playback.py")
set_tests_properties(headless.reports.playback PROPERTIES LABELS headless)
add_test(NAME headless.reports.probes COMMAND ${pwsh} "${CMAKE_CURRENT_SOURCE_DIR}/headless/reports/probes.ps1")
set_tests_properties(headless.reports.probes PROPERTIES LABELS headless)
add_test(NAME headless.playback.framing_evidence COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/headless/reports/framing.py")
set_tests_properties(headless.playback.framing_evidence PROPERTIES LABELS headless)
add_test(NAME headless.interface.assets COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/headless/interface/assets.py")
add_test(NAME headless.playlist.metadata_worker COMMAND "${CMAKE_COMMAND}" -E env "PATH=${qt_bin};$ENV{PATH}"
    "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/headless/playlist/metadata-worker.py" "$<TARGET_FILE:zopana>")
add_test(NAME headless.packaging.manifest COMMAND ${pwsh} "${CMAKE_CURRENT_SOURCE_DIR}/headless/packaging/inspect.ps1"
    -Archive "${ZOPANA_TEST_ARCHIVE}" -EvidenceRoot "${test_bin}/reports/package")
add_test(NAME headless.packaging.staging COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/headless/packaging/audit-staging.py"
    "${test_bin}" "${ZOPANA_TEST_ARCHIVE}" "${test_bin}/reports/staging")
set_tests_properties(headless.interface.assets headless.playlist.metadata_worker PROPERTIES LABELS headless)
set_tests_properties(headless.packaging.manifest headless.packaging.staging PROPERTIES LABELS "headless;packaging")

function(gui_test name runner)
    add_test(NAME "gui.${name}" COMMAND ${pwsh} "${CMAKE_CURRENT_SOURCE_DIR}/gui/run.ps1"
        -Suite "${name}" -Runner "${runner}" -BuildDir "${test_bin}" -QtRoot "${qt_bin}/.."
        -FixtureDir "${ZOPANA_TEST_MEDIA}" -Archive "${ZOPANA_TEST_ARCHIVE}" ${ARGN})
    set_tests_properties("gui.${name}" PROPERTIES LABELS gui RESOURCE_LOCK zopana_desktop TIMEOUT 900)
endfunction()

foreach(name IN ITEMS interface.main_window interface.opacity interface.topmost interface.resize playback.input playlist.queue playback.tracks_capture
        playback.renderer_recovery settings.dialog_history settings.restart settings.fullscreen_restart
        settings.abrupt_exit playlist.lifecycle interface.shortcuts interface.about interface.stress
        interface.control_window interface.clipboard_fit interface.clipboard_crop)
    gui_test(${name} run-core.ps1)
endforeach()
gui_test(i18n.language i18n/run-language.ps1)
gui_test(playback.rendering playback/run-rendering.ps1)
gui_test(settings.preferences settings/run-preferences.ps1)
gui_test(settings.dialog settings/run-settings.ps1)
gui_test(playback.seek playback/run-seek.ps1)
gui_test(playback.navigation playback/run-navigation.ps1)
gui_test(playback.frame_step playback/run-frame-step.ps1)
gui_test(playback.reference_frame playback/run-frame-step.ps1 -Variant Reference)
gui_test(playback.reference_images playback/run-frame-step.ps1 -Variant ReferenceImages)
gui_test(playback.render_timeout playback/run-frame-step.ps1 -Variant RenderTimeout)
gui_test(playback.slow_settings playback/run-frame-step.ps1 -Variant SlowSettings)
gui_test(playback.rotation playback/run-rotation.ps1)
gui_test(playlist.metadata playlist/run-metadata.ps1)
gui_test(playback.repeat playback/run-repeat.ps1)
gui_test(playback.repeat_controls playback/run-repeat.ps1 -Variant Controls)
gui_test(playback.completion playback/run-repeat.ps1 -Variant Completion)
gui_test(playback.skip playback/run-skip.ps1)
gui_test(playlist.sort playlist/run-sort.ps1)
gui_test(playlist.file_io playlist/run-playlist-io.ps1)
gui_test(playback.integration playback/run-integration.ps1)
gui_test(packaging.languages packaging/run-languages.ps1)
gui_test(packaging.startup packaging/run-startup.ps1)
gui_test(packaging.runtime packaging/run-runtime.ps1)

# Opt in only after checking that the test needs no system keyboard input,
# shared clipboard, or physical pointer positioning on the input desktop.
# External UI Automation and CloseMainWindow checks need the interactive desktop.
foreach(name IN ITEMS interface.main_window interface.topmost interface.resize interface.about interface.control_window
        playlist.queue playlist.lifecycle playlist.metadata playlist.sort playlist.file_io i18n.language
        settings.dialog_history settings.restart settings.fullscreen_restart settings.abrupt_exit
        settings.preferences settings.dialog playback.tracks_capture playback.renderer_recovery
        playback.rendering playback.seek playback.frame_step playback.reference_images
        playback.render_timeout playback.slow_settings playback.rotation playback.repeat
        playback.repeat_controls playback.completion playback.skip playback.integration
        packaging.runtime)
    set_property(TEST "gui.${name}" APPEND PROPERTY LABELS background)
endforeach()
