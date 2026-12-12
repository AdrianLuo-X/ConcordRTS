add_library(concord_internet_service_host_core STATIC
    src/network/internet/RuntimeInternetServiceHost.cpp
    src/network/internet/RuntimeInternetServiceHostConfig.cpp
    src/network/transport/RuntimeInternetServiceTransport.cpp
    src/network/transport/RuntimeInternetTlsTransport.cpp
    src/network/internet/RuntimeInternetCommunity.cpp
    src/network/internet/RuntimeInternetCoordinator.cpp
    src/network/internet/RuntimeInternetMatchmaking.cpp
    src/network/transport/RuntimeInternetMatchmakingProtocol.cpp
    src/network/transport/RuntimeInternetConnectivity.cpp
    src/network/transport/RuntimeInternetTcpTunnelProxy.cpp
    src/network/session/RuntimeLanTransport.cpp
    src/network/protocol/RuntimeMultiplayerProtocol.cpp
    src/network/session/RuntimeMultiplayerSessionSystem.cpp
    src/network/protocol/RuntimeMultiplayerMatchSetup.cpp
    src/network/snapshots/RuntimeMultiplayerSnapshotTransfer.cpp
    src/network/lockstep/RuntimeMultiplayerGameplayCommand.cpp
    src/network/lockstep/RuntimeMultiplayerLockstep.cpp
)
target_include_directories(concord_internet_service_host_core PUBLIC src)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(OpenSSL 3.0 QUIET COMPONENTS SSL Crypto)
    if(OpenSSL_FOUND)
        target_sources(concord_internet_service_host_core PRIVATE
            src/network/transport/RuntimeInternetTlsTransportOpenSsl.cpp)
        target_compile_definitions(concord_internet_service_host_core PRIVATE
            CONCORD_RUNTIME_TLS_OPENSSL=1)
        target_link_libraries(concord_internet_service_host_core PRIVATE
            OpenSSL::SSL OpenSSL::Crypto)
    else()
        message(STATUS "Internet service TLS requires OpenSSL 3 development files")
    endif()
endif()

add_executable(concord_internet_service
    src/network/internet/RuntimeInternetServiceMain.cpp
)
target_link_libraries(
    concord_internet_service PRIVATE concord_internet_service_host_core
)

function(concord_add_internet_service_config_smoke)
    add_executable(concord_internet_service_host_config_smoke
        tests/internet/RuntimeInternetServiceHostConfigSmoke.cpp
    )
    target_link_libraries(
        concord_internet_service_host_config_smoke
        PRIVATE concord_internet_service_host_core
    )
endfunction()

# Called at the existing late integration point, after compiler profiles.
function(concord_complete_internet_service_sources)
    target_sources(concord_internet_service_host_core PRIVATE src/network/internet/RuntimeInternetRankedMatch.cpp)
    if(CONCORD_MSVC_FRONTEND)
        concord_target_compile_options(concord_internet_service_host_core PRIVATE /utf-8)
    endif()
    concord_add_profiled_leaf(concord_community_state_service_tools_leaf
        src/network/internet/RuntimeInternetCommunityState.cpp concord_internet_service_host_core Tools)
    target_link_libraries(concord_internet_service_host_core PRIVATE concord_community_state_service_tools_leaf)
    target_sources(concord_internet_service_host_core PRIVATE src/core/io/RuntimeAtomicFile.cpp)
    if(CONCORD_MSVC_FRONTEND)
        concord_target_compile_options(concord_internet_service_host_core PRIVATE /wd4702)
    endif()
    target_sources(concord_internet_service_host_core PRIVATE src/network/maps/RuntimeMultiplayerMapTransfer.cpp)
    target_sources(concord_internet_service_host_core PRIVATE src/network/maps/RuntimeMultiplayerCompatibilityFingerprint.cpp)
endfunction()
