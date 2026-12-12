# Keep these tests in their own CTest directory alongside the portable core.
enable_testing()
include("${PROJECT_SOURCE_DIR}/cmake/RuntimeConfigSmokeTarget.cmake")
add_subdirectory(../file_path file_path)
add_subdirectory(../resource_path resource_path)
add_subdirectory(../menu_resource_watch menu_resource_watch)

set(file_service_targets)
foreach(fixture IN ITEMS
        runtime_config_smoke
        runtime_file_path_contract
        runtime_resource_path_contract
        menu_resource_watch_contract)
    set(target "concord_${fixture}")
    list(APPEND file_service_targets "${target}")
    add_test(
        NAME "${fixture}_test"
        COMMAND "${CMAKE_COMMAND}"
            "-DCONTRACT_PROGRAM=$<TARGET_FILE:${target}>"
            "-DFIXTURE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/fixtures/${fixture}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/RunFileServiceFixture.cmake"
    )
    set_tests_properties("${fixture}_test" PROPERTIES
        LABELS "unit;platform;files;fixture;linux-file-services"
        TIMEOUT 60)
endforeach()

add_custom_target(concord_linux_file_service_check
    COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${CMAKE_CURRENT_BINARY_DIR}"
        --no-tests=error --verbose -j 1
    DEPENDS ${file_service_targets}
    USES_TERMINAL VERBATIM)
