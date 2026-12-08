# macOS product build: the existing Win32 device implementations compile
# unchanged against the in-tree Win32 compatibility layer
# (platform/win32compat), which is implemented natively on SDL3 + SDL3_ttf.
# The layer never defines _WIN32, so every "#ifdef _WIN32" path keeps using the
# project's own POSIX code.
include_guard(GLOBAL)
find_package(SDL3 CONFIG REQUIRED)
find_package(SDL3_ttf CONFIG REQUIRED)
find_package(ZLIB REQUIRED)

set(CONCORD_WIN32COMPAT_ROOT "${CMAKE_SOURCE_DIR}/platform/win32compat")
# libc++ includes far fewer headers transitively than MSVC's STL; several
# sources include standard headers inside their own namespaces, so every
# translation unit sees the full standard library first.
add_compile_definitions(CONCORD_WIN32_COMPAT=1)
if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
    add_compile_options("SHELL:-include ${CONCORD_WIN32COMPAT_ROOT}/include/w32compat/std_prelude.h")
else()
    message(FATAL_ERROR "The Win32 compatibility layer requires a GNU-style compiler frontend.")
endif()
include_directories(BEFORE SYSTEM "${CONCORD_WIN32COMPAT_ROOT}/include")
get_target_property(_concord_sdl3_includes SDL3::Headers INTERFACE_INCLUDE_DIRECTORIES)
include_directories(SYSTEM ${_concord_sdl3_includes})
unset(_concord_sdl3_includes)

file(GLOB _concord_win32compat_sources CONFIGURE_DEPENDS "${CONCORD_WIN32COMPAT_ROOT}/src/*.cpp")
add_library(concord_win32compat STATIC ${_concord_win32compat_sources})
target_compile_features(concord_win32compat PRIVATE cxx_std_20)
target_link_libraries(concord_win32compat PUBLIC SDL3::SDL3 SDL3_ttf::SDL3_ttf ZLIB::ZLIB
    "-framework CoreFoundation" "-framework CoreText" "-framework CoreServices")
unset(_concord_win32compat_sources)

# Windows import-library names used by target_link_libraries resolve to these
# targets. GUI/multimedia libraries map to the compatibility layer; the rest
# have native POSIX implementations in the sources and link nothing.
foreach(_concord_lib IN ITEMS user32 gdi32 winmm comdlg32 msimg32 shell32 ole32 kernel32 imm32 shlwapi dbghelp)
    add_library(${_concord_lib} INTERFACE)
    target_link_libraries(${_concord_lib} INTERFACE concord_win32compat)
endforeach()
foreach(_concord_lib IN ITEMS ws2_32 bcrypt secur32 crypt32 advapi32 xaudio2 xapobase dwmapi d3d11 dxgi iphlpapi mswsock ntdll synchronization)
    add_library(${_concord_lib} INTERFACE)
endforeach()
unset(_concord_lib)
