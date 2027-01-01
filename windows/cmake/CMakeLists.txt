# Verdandi for Windows: norns.exe (M1). built in the MSYS2 UCRT64 shell (windows/ci/build-norns.sh): Ninja + gcc 
#   cmake -S windows/cmake -B build/win -G Ninja -DCMAKE_PREFIX_PATH=<prefix with Lua 5.3 and libmonome>
# the sources are listed in norns-sources.txt (one list for this file and for windows/ci/xcheck.sh, the mingw cross-check on Linux). waf is not used on Windows.
cmake_minimum_required(VERSION 3.20)
project(verdandi LANGUAGES C CXX RC)

set(REPO "${CMAKE_CURRENT_SOURCE_DIR}/../..")
# M22: every program of Verdandi gets the UTF-8 code page manifest (windows/manifest/verdandi-utf8.rc): paths with accents or letters outside the Windows code page
set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} -I${REPO}/windows/manifest")
set(VERDANDI_UTF8_RC ${REPO}/windows/manifest/verdandi-utf8.rc)
get_filename_component(REPO "${REPO}" ABSOLUTE)

if(NOT WIN32)
  message(FATAL_ERROR "this build is for Windows (MSYS2 UCRT64). on Linux use waf (linux/build.sh).")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
# no build paths (they contain the user name of whoever builds) in the binaries
add_compile_options(-ffile-prefix-map=${REPO}=/build/norns -O2 -Wall)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LUA53 REQUIRED IMPORTED_TARGET lua53)
pkg_check_modules(LIBLO REQUIRED IMPORTED_TARGET liblo)
pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
pkg_check_modules(SNDFILE REQUIRED IMPORTED_TARGET sndfile)
# box_style.c uses FreeType directly (cairo's pkg-config file does not pass it on)
pkg_check_modules(FREETYPE2 REQUIRED IMPORTED_TARGET freetype2)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
# M2: the sound card (WASAPI host API of PortAudio)
pkg_check_modules(PORTAUDIO REQUIRED portaudio-2.0)
# M19: PortAudio MUST be the DLL (libportaudio-2.dll next to norns.exe), never linked in: the ASIO zip is the same norns.exe with another DLL of that name. the import library is named, so that the linker cannot take the static one
find_library(PORTAUDIO_IMPORT NAMES libportaudio.dll.a portaudio.dll.a HINTS ${PORTAUDIO_LIBRARY_DIRS} REQUIRED)
# nng: MSYS2 ships a CMake package, not a pkg-config file (first M1 run: "Package nng not found"); header and library are searched directly
find_path(NNG_INC nng/nng.h REQUIRED)
find_library(NNG_LIB NAMES nng libnng REQUIRED)
# the static library (no extra DLL to ship); it needs the Windows SetupAPI for the serial port lookup
find_library(MONOME_LIB NAMES libmonome.a monome REQUIRED)
find_path(MONOME_INC monome.h REQUIRED)

# the list of sources
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/norns-sources.txt" _lines)
set(NORNS_SOURCES "")
foreach(_l IN LISTS _lines)
  string(STRIP "${_l}" _l)
  if(NOT _l STREQUAL "" AND NOT _l MATCHES "^#")
    list(APPEND NORNS_SOURCES "${REPO}/${_l}")
  endif()
endforeach()

# lua-cjson (the JSON module of the Lua side)
add_library(lua-cjson STATIC
  ${REPO}/third-party/lua-cjson/lua_cjson.c
  ${REPO}/third-party/lua-cjson/strbuf.c
  ${REPO}/third-party/lua-cjson/fpconv.c)
target_include_directories(lua-cjson PRIVATE ${REPO}/third-party/lua-cjson)
target_compile_definitions(lua-cjson PRIVATE NDEBUG)
target_link_libraries(lua-cjson PRIVATE PkgConfig::LUA53)
target_compile_options(lua-cjson PRIVATE -w)

# the version of the Windows build: windows/VERSION ("0.2.0"), the one place; the zip name, BUILD.txt, the logs and the pages show it
file(STRINGS ${REPO}/windows/VERSION VERDANDI_VERSION_LINE LIMIT_COUNT 1)
string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)" _v "${VERDANDI_VERSION_LINE}")
if(NOT _v)
  message(FATAL_ERROR "windows/VERSION must start with major.minor.patch, got '${VERDANDI_VERSION_LINE}'")
endif()
set(VERDANDI_VERSION_MAJOR ${CMAKE_MATCH_1})
set(VERDANDI_VERSION_MINOR ${CMAKE_MATCH_2})
set(VERDANDI_VERSION_PATCH ${CMAKE_MATCH_3})
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${REPO}/windows/VERSION)

add_executable(norns ${NORNS_SOURCES} ${VERDANDI_UTF8_RC})
set_target_properties(norns PROPERTIES OUTPUT_NAME "norns")

# the version of the Windows build: 0.2.0 = milestone M2 (real audio; 0.1.0 was M1) (matron VERSION_*; the norns update number on the home screen comes from update/version.txt)
target_compile_definitions(norns PRIVATE
  # HAVE_ABLETON_LINK=1: the Lua side registers and calls the clock_link_* functions; in M1 they are the stand-ins of stubs_win.cc (no Link yet)
  NORNS_DESKTOP=1 NORNS_LINUX_DESKTOP=1 NORNS_WINDOWS=1
  HAVE_LIBMONOME=1 HAVE_NNG=1 HAVE_LUA_CJSON=1 HAVE_ABLETON_LINK=1
  VERSION_MAJOR=${VERDANDI_VERSION_MAJOR} VERSION_MINOR=${VERDANDI_VERSION_MINOR} VERSION_PATCH=${VERDANDI_VERSION_PATCH} VERSION_HASH="${VERDANDI_VERSION_HASH}"
  LINK_PLATFORM_WINDOWS=1 _WIN32_WINNT=0x0601
  _GNU_SOURCE=1)
# the force-included compatibility header: every translation unit sees it first
target_compile_options(norns PRIVATE "SHELL:-include ${REPO}/matron/src/platform/windows/compat_win.h")
# headers named like system headers (io.h, stat.h) are found only through #include "..." from their own folders, never as <...>
target_compile_options(norns PRIVATE
  "SHELL:-iquote ${REPO}/matron/src/hardware" "SHELL:-iquote ${REPO}/matron/src/device")
target_include_directories(norns PRIVATE
  ${REPO}/norns
  ${REPO}/matron/src
  ${REPO}/matron/src/platform/windows/include
  ${REPO}/matron/src/platform/windows/jack_null/include
  ${REPO}/matron/src/platform/macos/include
  ${REPO}/crone
  ${REPO}/crone/src
  ${REPO}/crone/faust
  ${REPO}/crone/softcut/softcut-lib/include
  ${REPO}/third-party/concurrentqueue
  ${REPO}/third-party/readerwriterqueue
  ${REPO}/third-party/lua-cjson
  # M4: Ableton Link (header only, GPL-2.0-or-later) with its standalone asio, and the C wrapper abl_link
  ${REPO}/third-party/link/include ${REPO}/third-party/link/modules/asio-standalone/asio/include ${REPO}/third-party/link/extensions/abl_link/include
  ${MONOME_INC} ${NNG_INC})
# winsock macros (connect, close, ...) for the one file that talks to a socket
set_source_files_properties(${REPO}/matron/src/platform/macos/sdl_bridge.cc PROPERTIES
  COMPILE_OPTIONS "-include;${REPO}/matron/src/platform/windows/compat_win.h;-include;${REPO}/matron/src/platform/windows/compat_sock.h")
target_compile_options(norns PRIVATE -Wno-unused-parameter)
target_link_libraries(norns PRIVATE
  lua-cjson ${MONOME_LIB}
  PkgConfig::LUA53 PkgConfig::LIBLO PkgConfig::CAIRO PkgConfig::SNDFILE PkgConfig::FREETYPE2 PkgConfig::SDL2 ${PORTAUDIO_IMPORT} ${NNG_LIB}
  ws2_32 mswsock iphlpapi advapi32 setupapi cfgmgr32 winmm ole32 shell32 dbghelp psapi pthread m)
target_include_directories(norns PRIVATE ${PORTAUDIO_INCLUDE_DIRS})
target_link_options(norns PRIVATE -static-libgcc -static-libstdc++ -Wl,--stack,8388608)

# M6: ws-wrapper.exe puts a program's standard input and output on a websocket (maiden's norns and sclang consoles); see windows/ws-wrapper/ws_wrapper_win.c
add_executable(ws-wrapper ${REPO}/windows/ws-wrapper/ws_wrapper_win.c ${VERDANDI_UTF8_RC})
target_include_directories(ws-wrapper PRIVATE ${NNG_INC})
target_link_libraries(ws-wrapper PRIVATE ${NNG_LIB} ws2_32 mswsock advapi32 bcrypt pthread)
target_link_options(ws-wrapper PRIVATE -municode -static-libgcc)

# plugin stage P1: norns-companion.exe, the norns of the VST3 plug-in, built from the SAME sources with VERDANDI_COMPANION: no PortAudio / WASAPI / ASIO (the plug-in's host blocks are its sound card), and no
# grid, Push 2, MIDI hardware or SHARE (guarded in the code; docs: plugin/docs/phase-p1.md). OFF by default: the standalone's build is the same with and without this block.
option(VERDANDI_BUILD_COMPANION "also build norns-companion.exe (the plug-in's norns)" OFF)
if(VERDANDI_BUILD_COMPANION)
  set(COMPANION_SOURCES ${NORNS_SOURCES})
  list(FILTER COMPANION_SOURCES EXCLUDE REGEX "audio/(audio_backend_pa|audio_asio_probe)\\.c$|audio/wasapi_loopback\\.cc$")
  list(APPEND COMPANION_SOURCES
    ${REPO}/matron/src/platform/windows/audio/audio_backend_pump.c
    ${REPO}/matron/src/platform/windows/audio/vcomp_clockgen.c
    ${REPO}/matron/src/platform/windows/companion/comp_devices.c
    ${REPO}/matron/src/platform/windows/companion/comp_real.cc
    ${REPO}/matron/src/platform/windows/companion/comp_real_glue.cc
    ${REPO}/matron/src/platform/windows/companion/comp_snap.cc
    ${REPO}/matron/src/platform/windows/companion/comp_claim_win.c
    ${REPO}/matron/src/platform/windows/companion/comp_share.c
    ${REPO}/matron/src/platform/windows/companion/companion_engine_win.c
    ${REPO}/matron/src/clocks/clock_host.cc)
  add_executable(norns-companion ${COMPANION_SOURCES} ${VERDANDI_UTF8_RC})
  set_target_properties(norns-companion PROPERTIES OUTPUT_NAME "norns-companion")
  get_target_property(_defs norns COMPILE_DEFINITIONS)
  target_compile_definitions(norns-companion PRIVATE ${_defs} VERDANDI_COMPANION=1)
  get_target_property(_opts norns COMPILE_OPTIONS)
  target_compile_options(norns-companion PRIVATE ${_opts})
  get_target_property(_inc norns INCLUDE_DIRECTORIES)
  target_include_directories(norns-companion PRIVATE ${_inc} ${REPO}/plugin/ipc ${REPO}/windows/launcher ${REPO}/windows/twins) # (the launcher's pure headers: pack_refresh.h, plugin_heal.h: the same rules for the plug-in packs)
  target_link_libraries(norns-companion PRIVATE
    lua-cjson ${MONOME_LIB}
    PkgConfig::LUA53 PkgConfig::LIBLO PkgConfig::CAIRO PkgConfig::SNDFILE PkgConfig::FREETYPE2 PkgConfig::SDL2 ${NNG_LIB}
    ws2_32 mswsock iphlpapi advapi32 setupapi cfgmgr32 winmm ole32 shell32 dbghelp psapi pthread m)
  target_link_options(norns-companion PRIVATE -static-libgcc -static-libstdc++ -Wl,--stack,8388608)
  install(TARGETS norns-companion RUNTIME DESTINATION .)
endif()

install(TARGETS norns ws-wrapper RUNTIME DESTINATION .)
