foreach(name IN ITEMS metrics_test gpu_bandwidth_test jank_test device_info_test)
    add_executable(${name} "unit/${name}.cpp")
    target_link_libraries(${name} PRIVATE prefneko_metrics)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES LABELS "unit")
endforeach()
target_include_directories(gpu_bandwidth_test PRIVATE "${PROJECT_SOURCE_DIR}/android/src")

if(NOT WIN32)
    return()
endif()

# --help must identify the application and exit without contacting a device.
add_test(NAME cli_help_test COMMAND PrefNeko --help)
set_tests_properties(cli_help_test PROPERTIES
    PASS_REGULAR_EXPRESSION "Usage: PrefNeko " LABELS "unit")

add_executable(monitor_test unit/monitor_test.cpp)
target_link_libraries(monitor_test PRIVATE prefneko_monitor)
add_test(NAME monitor_test COMMAND monitor_test)
set_tests_properties(monitor_test PROPERTIES LABELS "unit")

# This executable simulates ADB; never install it or copy it next to the application.
add_executable(fake_adb_test support/fake_adb.cpp)
set_target_properties(fake_adb_test PROPERTIES OUTPUT_NAME adb
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test-support/adb/$<CONFIG>")
add_executable(monitor_fleet_test integration/monitor_fleet_test.cpp)
target_link_libraries(monitor_fleet_test PRIVATE prefneko_monitor)
add_dependencies(monitor_fleet_test fake_adb_test prefneko_gpu_helper)
add_test(NAME monitor_fleet_test COMMAND monitor_fleet_test $<TARGET_FILE:fake_adb_test>)
set_tests_properties(monitor_fleet_test PROPERTIES TIMEOUT 120 LABELS "integration")

# Keep the simulated transport next to this test executable (first in SearchPathW).
add_executable(device_management_test integration/device_management_test.cpp)
set_target_properties(device_management_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test-support/adb/$<CONFIG>")
target_link_libraries(device_management_test PRIVATE prefneko_monitor)
add_dependencies(device_management_test fake_adb_test)
add_test(NAME device_management_test COMMAND device_management_test)
set_tests_properties(device_management_test PROPERTIES LABELS "integration" TIMEOUT 90)

# Opt-in native window test. Requires a window station that permits private desktops.
add_executable(desktop_devices_ui_test integration/desktop_devices_ui_test.cpp)
target_include_directories(desktop_devices_ui_test PRIVATE "${PROJECT_SOURCE_DIR}/resources/windows")
add_dependencies(desktop_devices_ui_test PrefNekoUI fake_adb_test)

# Explicit opt-in only: these executables may query or deploy helpers to real phones.
if(PREFNEKO_BUILD_LIVE_TESTS)
    foreach(name IN ITEMS monitor_live_test monitor_fleet_live_test gpu_bandwidth_live_test)
        add_executable(${name} "live/${name}.cpp")
        target_link_libraries(${name} PRIVATE prefneko_monitor)
    endforeach()
    add_dependencies(gpu_bandwidth_live_test prefneko_gpu_helper)
endif()
