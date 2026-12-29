cmake_minimum_required(VERSION 3.25)

project(DesktopReplay
    VERSION 2.0.0
    DESCRIPTION "Continuous desktop replay buffer for Windows"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Ninja compares /showIncludes markers byte for byte. CMake can transcode
# localized MSVC output with the wrong code page and silently record zero
# header dependencies. Probe the actual compiler bytes in the build shell.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja" AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(_probe_dir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles")
    file(WRITE "${_probe_dir}/dr_include_probe.h" "// dependency probe\n")
    file(WRITE "${_probe_dir}/dr_include_probe.cpp" "#include \"dr_include_probe.h\"\n")
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" /nologo /Zs /showIncludes
        "${_probe_dir}/dr_include_probe.cpp"
        OUTPUT_VARIABLE _includes ERROR_VARIABLE _includes ENCODING NONE)
    if(_includes MATCHES "([^\r\n]+: +)[A-Za-z]:[/\\\\][^\r\n]*dr_include_probe[.]h")
        set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_1}")
    endif()
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(DESKTOPREPLAY_BUILD_TESTS "Build DesktopReplay unit tests" ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Qml Quick QuickControls2 Network Multimedia)
qt_standard_project_setup()
qt_policy(SET QTP0001 NEW)  # /qt/qml/ resource prefix for QML modules

find_package(spdlog CONFIG REQUIRED)

# Deploy the Qt runtime next to executables so both the application and the
# test binary can be started from the build tree without extra PATH setup.
get_target_property(_dr_qt_core_location Qt6::Core IMPORTED_LOCATION_DEBUG)
if(NOT _dr_qt_core_location)
    get_target_property(_dr_qt_core_location Qt6::Core IMPORTED_LOCATION_RELEASE)
endif()
get_filename_component(_dr_qt_bin_dir "${_dr_qt_core_location}" DIRECTORY)
find_program(WINDEPLOYQT_EXECUTABLE NAMES windeployqt HINTS "${_dr_qt_bin_dir}")

function(dr_deploy_qt_runtime target)
    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                    --no-translations
                    --no-compiler-runtime
                    --no-opengl-sw
                    --no-system-d3d-compiler
                    --qmldir "${CMAKE_CURRENT_SOURCE_DIR}/ui"
                    "$<TARGET_FILE:${target}>"
            COMMENT "Deploying Qt runtime for ${target}"
            VERBATIM
        )
    endif()
endfunction()

# ---------------------------------------------------------------------------
# Core library: configuration and diagnostics. Contains no GUI, capture,
# encoding or platform code so it can be unit tested without a desktop session.
# ---------------------------------------------------------------------------
add_library(dr_core STATIC
    src/settings/AppSettings.cpp
    src/settings/SettingsManager.cpp
    src/settings/SettingsValidator.cpp
    src/settings/SettingsMigration.cpp
    src/settings/ReplayPresets.cpp
    src/diagnostics/Logger.cpp
)

target_include_directories(dr_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(dr_core PUBLIC Qt6::Core Qt6::Gui spdlog::spdlog_header_only)
if(WIN32)
    target_compile_definitions(dr_core PUBLIC SPDLOG_WCHAR_FILENAMES)
endif()

set_source_files_properties(src/main.cpp src/app/Application.cpp src/app/UpdateChecker.cpp
    tools/CaptureProbe.cpp tools/ExportProbe.cpp tools/BufferProbe.cpp
    tests/unit/update_tests.cpp tests/ui/VideoSettings.cpp PROPERTIES COMPILE_DEFINITIONS "DR_APP_VERSION=\"${PROJECT_VERSION}\"")
target_compile_definitions(dr_core PUBLIC
    SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE
)

if(MSVC)
    target_compile_options(dr_core PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
else()
    target_compile_options(dr_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# Capture library: monitor enumeration, D3D11 device management and DXGI
# Desktop Duplication. Windows-only by construction.
# ---------------------------------------------------------------------------
# Compile once with the Windows SDK. No runtime shader compiler or shader
# files are required on the machine that runs DesktopReplay.
find_program(DR_FXC NAMES fxc.exe HINTS
    "$ENV{WindowsSdkDir}/bin/$ENV{WindowsSDKVersion}/x64"
    "$ENV{WindowsSdkVerBinPath}/x64" REQUIRED)
function(dr_compile_scrgb name entry stage)
    add_custom_command(
        OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${name}.h"
        COMMAND "${DR_FXC}" /nologo /O3 /T "${stage}_4_0" /E "${entry}"
                /Vn "${name}" /Fh "${CMAKE_CURRENT_BINARY_DIR}/${name}.h"
                "${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/ScRgbToSdr.hlsl"
        DEPENDS src/graphics/ScRgbToSdr.hlsl
        VERBATIM)
endfunction()
dr_compile_scrgb(ScRgbVertex fullscreen vs)
dr_compile_scrgb(ScRgbPixel convert ps)

add_library(dr_capture STATIC
    "${CMAKE_CURRENT_BINARY_DIR}/ScRgbVertex.h"
    "${CMAKE_CURRENT_BINARY_DIR}/ScRgbPixel.h"
    src/graphics/ScRgbConverter.cpp
    src/capture/MonitorId.cpp
    src/capture/MonitorManager.cpp
    src/capture/DxgiCapture.cpp
    src/capture/CaptureManager.cpp
    src/capture/AppWindow.cpp
    src/capture/WindowCapture.cpp
    src/graphics/D3D11Context.cpp
    src/graphics/CursorRenderer.cpp
    src/graphics/TextureSaver.cpp
    src/graphics/GpuFrameComposer.cpp
    src/graphics/Nv12Reader.cpp
)

target_include_directories(dr_capture PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(dr_capture PUBLIC
    dr_core
    Qt6::Core
    Qt6::Gui
    d3d11
    d2d1
    dxgi
    dxguid
    windowsapp
    dwmapi
    user32
    gdi32
)

target_compile_definitions(dr_capture PUBLIC
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(dr_capture PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
endif()

# Console diagnostic tool. Captures real desktop frames and writes a PNG so the
# capture path can be verified on hardware without a GUI.
add_executable(dr_capture_probe tools/CaptureProbe.cpp)

target_link_libraries(dr_capture_probe PRIVATE dr_capture Qt6::Core Qt6::Gui)

if(MSVC)
    target_compile_options(dr_capture_probe PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
endif()

# ---------------------------------------------------------------------------
# Video encoding (Stage 3). Optional: a shared FFmpeg SDK is required.
# Set FFMPEG_ROOT or configure -DDR_FFMPEG_ROOT=<path>.
# ---------------------------------------------------------------------------
option(DESKTOPREPLAY_ENABLE_ENCODING "Build FFmpeg-based video encoding tools" ON)

if(DEFINED ENV{FFMPEG_ROOT})
    set(_dr_ffmpeg_default "$ENV{FFMPEG_ROOT}")
else()
    set(_dr_ffmpeg_default "E:/ffmpeg")
endif()
set(DR_FFMPEG_ROOT "${_dr_ffmpeg_default}" CACHE PATH "FFmpeg shared SDK root")

if(DESKTOPREPLAY_ENABLE_ENCODING AND EXISTS "${DR_FFMPEG_ROOT}/include/libavcodec/avcodec.h")
    find_library(DR_AVCODEC_LIB NAMES avcodec PATHS "${DR_FFMPEG_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
    find_library(DR_AVFORMAT_LIB NAMES avformat PATHS "${DR_FFMPEG_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
    find_library(DR_AVUTIL_LIB NAMES avutil PATHS "${DR_FFMPEG_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
    find_library(DR_SWSCALE_LIB NAMES swscale PATHS "${DR_FFMPEG_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
    find_library(DR_SWRESAMPLE_LIB NAMES swresample PATHS "${DR_FFMPEG_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)

    add_subdirectory(speexdsp-1.2.1 EXCLUDE_FROM_ALL)
    target_include_directories(speexdsp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/speexdsp-1.2.1/include")

    add_library(dr_encode STATIC
        src/audio/AudioDeviceManager.cpp
        src/audio/WasapiLoopback.cpp
        src/audio/AudioMixer.cpp
        src/encode/AudioEncoder.cpp
        src/encode/VideoEncoder.cpp
        src/replay/ReplayBuffer.cpp
        src/replay/ReplayEngine.cpp
        src/replay/GpuLoad.cpp
        src/replay/ReplayFramePipeline.cpp
        src/replay/ReplayExporter.cpp
        src/replay/ReplayNaming.cpp
        src/replay/ClipTrimmer.cpp
        src/replay/ReplaySelection.cpp
        src/replay/SnapshotExporter.cpp
    )
    target_compile_definitions(dr_encode PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(dr_encode PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        "${DR_FFMPEG_ROOT}/include"
    )
    target_link_libraries(dr_encode PUBLIC
        speexdsp
        dr_capture
        dr_core
        Qt6::Core
        Qt6::Gui
        "${DR_AVCODEC_LIB}"
        "${DR_AVFORMAT_LIB}"
        "${DR_AVUTIL_LIB}"
        "${DR_SWSCALE_LIB}"
        "${DR_SWRESAMPLE_LIB}"
    )

    if(WIN32)
        target_link_libraries(dr_encode PUBLIC ole32 uuid propsys d3d11 pdh mmdevapi)
    endif()

    if(MSVC)
        target_compile_options(dr_encode PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
    endif()

    function(dr_deploy_ffmpeg_runtime target)
        file(GLOB _dr_ffmpeg_runtime_dlls
            "${DR_FFMPEG_ROOT}/bin/avcodec-*.dll"
            "${DR_FFMPEG_ROOT}/bin/avformat-*.dll"
            "${DR_FFMPEG_ROOT}/bin/avutil-*.dll"
            "${DR_FFMPEG_ROOT}/bin/swscale-*.dll"
            "${DR_FFMPEG_ROOT}/bin/swresample-*.dll"
        )
        if(_dr_ffmpeg_runtime_dlls)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        ${_dr_ffmpeg_runtime_dlls}
                        "$<TARGET_FILE_DIR:${target}>"
                COMMENT "Deploying FFmpeg runtime for ${target}"
                VERBATIM
            )
        endif()
    endfunction()

    add_executable(dr_export_probe tools/ExportProbe.cpp)
    target_link_libraries(dr_export_probe PRIVATE dr_capture dr_encode Qt6::Core Qt6::Gui)
    if(MSVC)
        target_compile_options(dr_export_probe PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
    endif()
    dr_deploy_ffmpeg_runtime(dr_export_probe)

    # Stage 4: records into the in-memory replay buffer and exports the tail.
    add_executable(dr_buffer_probe tools/BufferProbe.cpp)
    target_link_libraries(dr_buffer_probe PRIVATE dr_capture dr_encode Qt6::Core Qt6::Gui)
    if(MSVC)
        target_compile_options(dr_buffer_probe PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
    endif()
    dr_deploy_ffmpeg_runtime(dr_buffer_probe)
    add_executable(dr_game_source_probe tools/GameSourceProbe.cpp)
    target_link_libraries(dr_game_source_probe PRIVATE dr_encode Qt6::Widgets winmm)
    dr_deploy_ffmpeg_runtime(dr_game_source_probe)
    dr_deploy_qt_runtime(dr_game_source_probe)

    add_executable(dr_gpu_render_load tools/GpuRenderLoad.cpp)
    target_include_directories(dr_gpu_render_load PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(dr_gpu_render_load PRIVATE d3d11 dxgi d3dcompiler)

    add_executable(dr_gpu_replay_probe tools/GpuReplayProbe.cpp)
    target_link_libraries(dr_gpu_replay_probe PRIVATE dr_capture dr_encode Qt6::Core Qt6::Gui)
    dr_deploy_ffmpeg_runtime(dr_gpu_replay_probe)
    dr_deploy_qt_runtime(dr_gpu_replay_probe)
    add_executable(dr_d3d11_nvenc_probe tools/D3D11NvencProbe.cpp)
    target_include_directories(dr_d3d11_nvenc_probe PRIVATE "${DR_FFMPEG_ROOT}/include")
    target_link_libraries(dr_d3d11_nvenc_probe PRIVATE "${DR_AVCODEC_LIB}" "${DR_AVUTIL_LIB}" d3d11)
    dr_deploy_ffmpeg_runtime(dr_d3d11_nvenc_probe)
    add_executable(dr_audio_probe tools/AudioProbe.cpp)
    target_link_libraries(dr_audio_probe PRIVATE dr_encode Qt6::Core Qt6::Gui)
    if(MSVC)
        target_compile_options(dr_audio_probe PRIVATE /utf-8)
    endif()
    dr_deploy_ffmpeg_runtime(dr_audio_probe)
else()
    message(WARNING "FFmpeg not found at '${DR_FFMPEG_ROOT}'; video encoding targets are disabled")
endif()

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
qt_add_executable(DesktopReplay WIN32
    src/main.cpp
    src/app/version.rc
    src/app/Application.cpp src/app/GameSources.cpp src/app/ReplayLibrary.cpp src/app/Sequence.cpp src/app/Timeline.cpp src/app/TimelineExport.cpp src/app/VideoCheck.cpp src/app/Diagnostics.cpp
    src/app/UpdateChecker.cpp
    src/app/GlobalHotkey.cpp
    src/presentation/ThemeManager.cpp
)

target_link_libraries(DesktopReplay PRIVATE
    dr_core
    dr_capture
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2 Qt6::Multimedia
)

set_source_files_properties(ui/Main.qml PROPERTIES QT_RESOURCE_ALIAS Main.qml)

qt_add_qml_module(DesktopReplay
    URI DesktopReplay
    VERSION 1.0
    QML_FILES
        ui/Main.qml
)

find_program(DR_LRELEASE NAMES lrelease HINTS "${_dr_qt_bin_dir}" REQUIRED)
set(DR_RU_QM "${CMAKE_CURRENT_BINARY_DIR}/desktopreplay_ru.qm")
add_custom_command(OUTPUT "${DR_RU_QM}"
    COMMAND "${DR_LRELEASE}" "${CMAKE_CURRENT_SOURCE_DIR}/translations/desktopreplay_ru.ts" -qm "${DR_RU_QM}"
    DEPENDS translations/desktopreplay_ru.ts VERBATIM)
set_source_files_properties("${DR_RU_QM}" PROPERTIES QT_RESOURCE_ALIAS "desktopreplay_ru.qm")
qt_add_resources(DesktopReplay "translations" PREFIX "/translations" FILES "${DR_RU_QM}")

qt_add_resources(DesktopReplay "app_icons"
    PREFIX "/"
    FILES logo.png
)

target_compile_definitions(DesktopReplay PRIVATE
    DR_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
)

if(WIN32)
    target_link_libraries(DesktopReplay PRIVATE dwmapi wtsapi32)
endif()

if(TARGET dr_encode)
    target_link_libraries(DesktopReplay PRIVATE dr_encode)
    target_compile_definitions(DesktopReplay PRIVATE DR_HAS_ENCODING=1)
    dr_deploy_ffmpeg_runtime(DesktopReplay)
    # Keep the editor tools together with the matching SDK runtime.
    file(GLOB DR_MEDIA_TOOLS "${DR_FFMPEG_ROOT}/bin/avfilter-*.dll" "${DR_FFMPEG_ROOT}/bin/avdevice-*.dll")
    list(APPEND DR_MEDIA_TOOLS "${DR_FFMPEG_ROOT}/bin/ffmpeg.exe" "${DR_FFMPEG_ROOT}/bin/ffprobe.exe")
    add_custom_target(dr_media_tools
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DR_MEDIA_TOOLS} "${CMAKE_CURRENT_BINARY_DIR}"
        VERBATIM)
    add_dependencies(DesktopReplay dr_media_tools)
endif()

if(MSVC)
    target_compile_options(DesktopReplay PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
endif()

dr_deploy_qt_runtime(DesktopReplay)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(DESKTOPREPLAY_BUILD_TESTS)
    enable_testing()
    find_package(GTest CONFIG REQUIRED)

    add_executable(dr_tests
        src/app/GlobalHotkey.cpp
        src/app/UpdateChecker.cpp
        tests/unit/update_tests.cpp
        tests/unit/logger_tests.cpp
        tests/unit/hotkey_tests.cpp
        tests/unit/settings_tests.cpp
        tests/unit/replay_presets_tests.cpp
        tests/unit/monitor_id_tests.cpp
        tests/unit/cursor_renderer_tests.cpp
    )
    if(TARGET dr_encode)
        target_sources(dr_tests PRIVATE tests/unit/encoder_tests.cpp
                                     tests/unit/replay_buffer_tests.cpp
                                     tests/unit/replay_naming_tests.cpp
                                     tests/unit/replay_selection_tests.cpp
                                     tests/unit/audio_tests.cpp)
    endif()
    target_link_libraries(dr_tests PRIVATE dr_core dr_capture Qt6::Network GTest::gtest_main)
    if(TARGET dr_encode)
        target_link_libraries(dr_tests PRIVATE dr_encode)
        dr_deploy_ffmpeg_runtime(dr_tests)
    endif()
    if(MSVC)
        target_compile_options(dr_tests PRIVATE /utf-8)
    endif()

    dr_deploy_qt_runtime(dr_tests)

    include(GoogleTest)
    gtest_discover_tests(dr_tests DISCOVERY_TIMEOUT 60)

    # Exercise the actual QML controls without starting capture, registering
    # shortcuts, checking GitHub or touching the user's settings.
    add_executable(dr_video_ui_test tests/ui/VideoSettings.cpp
        src/app/Application.cpp src/app/GameSources.cpp src/app/ReplayLibrary.cpp src/app/Sequence.cpp src/app/Timeline.cpp src/app/TimelineExport.cpp src/app/VideoCheck.cpp src/app/Diagnostics.cpp src/app/GlobalHotkey.cpp src/app/UpdateChecker.cpp
        src/presentation/ThemeManager.cpp)
    target_link_libraries(dr_video_ui_test PRIVATE dr_capture Qt6::Widgets Qt6::Network
        Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia dwmapi)
    if(TARGET dr_encode)
        add_dependencies(dr_video_ui_test dr_media_tools)
        target_link_libraries(dr_video_ui_test PRIVATE dr_encode)
        target_compile_definitions(dr_video_ui_test PRIVATE DR_HAS_ENCODING=1)
    endif()
    if(MSVC)
        target_compile_options(dr_video_ui_test PRIVATE /utf-8)
    endif()
    qt_add_resources(dr_video_ui_test "video_ui" PREFIX "/" FILES ui/Main.qml logo.png)
    if(TARGET dr_encode)
        add_test(NAME Editor.Sequence COMMAND dr_video_ui_test --sequence)
        add_test(NAME Recording.VoiceChat COMMAND dr_video_ui_test --chat-modes)
        add_test(NAME Recording.EarlySave COMMAND dr_video_ui_test --early-save)
        add_test(NAME Recording.RecoverDevices COMMAND dr_video_ui_test --audio-recovery)
        add_test(NAME Recording.SwitchMergeWhileCapturing COMMAND dr_video_ui_test --audio-modes)
        add_test(NAME Editor.TracksAndSplices COMMAND dr_video_ui_test --montage)
        add_test(NAME Editor.SeekAndRelease COMMAND dr_video_ui_test --sync)
        set_tests_properties(Editor.Sequence Editor.SeekAndRelease Editor.TracksAndSplices Recording.EarlySave Recording.VoiceChat Recording.RecoverDevices Recording.SwitchMergeWhileCapturing PROPERTIES TIMEOUT 90
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORM_PLUGIN_PATH=${_dr_qt_bin_dir}/../plugins/platforms")
    endif()
    add_test(NAME VideoSettings.SavesAndDiscardsProfiles COMMAND dr_video_ui_test)
    set_tests_properties(VideoSettings.SavesAndDiscardsProfiles PROPERTIES
        SKIP_RETURN_CODE 77 TIMEOUT 60
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QPA_PLATFORM_PLUGIN_PATH=${_dr_qt_bin_dir}/../plugins/platforms")
endif()
