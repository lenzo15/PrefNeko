add_library(prefneko_metrics STATIC
    core/metrics.cpp
    core/gpu_bandwidth.cpp
    core/device_info.cpp)
target_include_directories(prefneko_metrics PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/core")

if(NOT WIN32)
    return() # Portable metric/parser tests; desktop and ADB transport are Windows-only.
endif()

add_library(prefneko_monitor STATIC
    monitor/monitor.cpp
    monitor/monitor_fleet.cpp
    monitor/device_store.cpp
    platform/windows/adb_win.cpp
    platform/windows/gpu_bandwidth_adb.cpp
    platform/windows/device_info_adb.cpp)
target_include_directories(prefneko_monitor PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/monitor"
    "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows")
target_link_libraries(prefneko_monitor PUBLIC prefneko_metrics)

add_executable(PrefNeko cli/main.cpp)
target_link_libraries(PrefNeko PRIVATE prefneko_monitor)

enable_language(RC)
set(windows_resources "${PROJECT_SOURCE_DIR}/resources/windows")
target_sources(PrefNeko PRIVATE "${windows_resources}/version.rc")
add_executable(PrefNekoUI WIN32 desktop/desktop.cpp desktop/dialogs.cpp "${windows_resources}/desktop.rc")
target_include_directories(PrefNekoUI PRIVATE "${windows_resources}")
set_property(SOURCE "${windows_resources}/desktop.rc" APPEND PROPERTY OBJECT_DEPENDS
    "${windows_resources}/prefneko.ico" "${windows_resources}/desktop.manifest"
    "${windows_resources}/version.rc" "${windows_resources}/app_icon.h")
if(MSVC)
    target_link_options(PrefNekoUI PRIVATE /MANIFEST:NO)
endif()
target_compile_definitions(PrefNekoUI PRIVATE UNICODE _UNICODE PREFNEKO_DESKTOP)
target_link_libraries(PrefNekoUI PRIVATE
    prefneko_monitor d2d1 dwrite dwmapi comdlg32 shell32 ole32 windowscodecs)

# Runtime layout stays tools/android/... relative to the executable.
# The test-only adb.exe is deliberately outside this directory.
add_custom_target(prefneko_gpu_helper ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${PROJECT_SOURCE_DIR}/tools/android"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/tools/android"
    COMMENT "Copy optional Android GPU helper and its licenses")
add_dependencies(PrefNeko prefneko_gpu_helper)
add_dependencies(PrefNekoUI prefneko_gpu_helper)
