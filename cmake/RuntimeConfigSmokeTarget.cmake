add_executable(concord_runtime_config_smoke
    "${PROJECT_SOURCE_DIR}/tests/infrastructure/RuntimeConfigSmoke.cpp"
    "${PROJECT_SOURCE_DIR}/src/runtime/config/RuntimeConfig.cpp"
    "${PROJECT_SOURCE_DIR}/src/runtime/config/RuntimeConfigPaths.cpp"
    "${PROJECT_SOURCE_DIR}/src/core/io/RuntimeExecutableDirectory.cpp"
    "${PROJECT_SOURCE_DIR}/src/runtime/campaign/RuntimeCampaignDataSource.cpp"
    "${PROJECT_SOURCE_DIR}/src/ui/settings/RuntimeSettings.cpp"
    "${PROJECT_SOURCE_DIR}/src/core/io/RuntimeAtomicFile.cpp"
    "${PROJECT_SOURCE_DIR}/src/core/io/IniFile.cpp"
    "${PROJECT_SOURCE_DIR}/src/assets/archive/MixArchive.cpp"
    "${PROJECT_SOURCE_DIR}/src/assets/archive/WestwoodCrypto.cpp"
)
target_include_directories(concord_runtime_config_smoke PRIVATE "${PROJECT_SOURCE_DIR}/src")
if(CONCORD_MSVC_FRONTEND)
    concord_target_compile_options(concord_runtime_config_smoke PRIVATE /utf-8 /FS /W4 /permissive-)
endif()
