cmake_minimum_required(VERSION 3.25)

# Verdandi Companion, stage P0: a tone-only VST3 test instrument. Built against the Steinberg VST3 SDK (MIT), pinned in ci/fetch-sdk.sh.
# Usage:  cmake -S plugin -B build -DVST3_SDK_ROOT=<path to vst3sdk> [-DCOMPANION_BUILD=<commit>]

# the C runtime is linked statically on Windows (/MT): no Visual C++ redistributable is needed on the owner's PC
set(SMTG_USE_STATIC_CRT ON CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES ON CACHE BOOL "") # gives the validator (and sdk_hosting)
set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "" FORCE)
set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)          # no symlink into the user's VST3 folder from a build
set(SMTG_RUN_VST_VALIDATOR OFF CACHE BOOL "" FORCE)           # CI runs the validator itself, with a clear log

set(VST3_SDK_ROOT "" CACHE PATH "path to the vst3sdk checkout")
if(NOT VST3_SDK_ROOT OR NOT EXISTS "${VST3_SDK_ROOT}/CMakeLists.txt")
  message(FATAL_ERROR "set -DVST3_SDK_ROOT=<vst3sdk checkout> (see plugin/ci/fetch-sdk.sh)")
endif()

project(VerdandiCompanionTest VERSION 0.2.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(COMPANION_BUILD "dev" CACHE STRING "commit shown in the plug-in window and log")
option(COMPANION_MIDI_SPIKE "P2s: declare an event output bus and, when VERDANDI_MIDI_SPIKE=1, send test MIDI (an experiment: a separate zip, never the normal build)" OFF)

add_subdirectory(${VST3_SDK_ROOT} ${CMAKE_BINARY_DIR}/vst3sdk)
smtg_enable_vst3_sdk()

set(COMPANION_SOURCES
  src/processor.cpp src/controller.cpp src/log.cpp src/entry.cpp src/editor_win.cpp src/link.cpp src/launch.cpp)

# the variants table: name | target | aux buses | channels per aux bus | class id set (ids.h)
# a third layout = one more line here and one more block in src/ids.h
# channels "S" = the single plug-in (option A): COMPANION_SINGLE_STEREO_BUSES stereo buses, then COMPANION_SINGLE_MONO_BUSES mono buses (src/companion_config.h)
set(COMPANION_SINGLE_STEREO_BUSES 3 CACHE STRING "the single plug-in: stereo aux buses (3). 0 = drop them and keep only the mono buses")
set(COMPANION_SINGLE_MONO_BUSES 6 CACHE STRING "the single plug-in: mono aux buses (6)")
set(COMPANION_VARIANTS
  "Verdandi Companion Test 6 mono|companion_6mono|6|1|1"
  "Verdandi Companion Test 3 stereo|companion_3stereo|3|2|2"
  "Verdandi Companion Test SINGLE|companion_single|0|S|3")

set(COMPANION_TARGETS "")
foreach(v IN LISTS COMPANION_VARIANTS)
  string(REPLACE "|" ";" f "${v}")
  list(GET f 0 vname)
  list(GET f 1 vtarget)
  list(GET f 2 vaux)
  list(GET f 3 vch)
  list(GET f 4 vid)
  smtg_add_vst3plugin(${vtarget} ${COMPANION_SOURCES})
  target_include_directories(${vtarget} PRIVATE src)
  if(vch STREQUAL "S")
    target_compile_definitions(${vtarget} PRIVATE
      COMPANION_SINGLE=1 COMPANION_SINGLE_STEREO_BUSES=${COMPANION_SINGLE_STEREO_BUSES} COMPANION_SINGLE_MONO_BUSES=${COMPANION_SINGLE_MONO_BUSES} COMPANION_VARIANT=${vid}
      "COMPANION_PLUGIN_NAME=\"${vname}\"" "COMPANION_BUILD=\"${COMPANION_BUILD}\"")
  else()
    target_compile_definitions(${vtarget} PRIVATE
      COMPANION_AUX_COUNT=${vaux} COMPANION_AUX_CHANNELS=${vch} COMPANION_VARIANT=${vid}
      "COMPANION_PLUGIN_NAME=\"${vname}\"" "COMPANION_BUILD=\"${COMPANION_BUILD}\"")
  endif()
  if(COMPANION_MIDI_SPIKE)
    target_compile_definitions(${vtarget} PRIVATE COMPANION_MIDI_SPIKE=1)
  endif()
  target_link_libraries(${vtarget} PRIVATE sdk)
  if(MSVC)
    target_compile_options(${vtarget} PRIVATE /W3 /utf-8)
  else()
    target_compile_options(${vtarget} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
  list(APPEND COMPANION_TARGETS ${vtarget})
endforeach()

# a stand-in for norns-companion (same protocol, plays a known sine, reports what it received): the tests of the plug-in's supervisor and audio path run against it
add_executable(norns-companion tests/companion_stub.cpp)
target_include_directories(norns-companion PRIVATE ipc)
if(UNIX AND NOT APPLE)
  target_link_libraries(norns-companion PRIVATE pthread)
endif()
set_target_properties(norns-companion PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/stub>")
if(WIN32)
  target_compile_definitions(norns-companion PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# the test host: loads a built module like a DAW would, without Ableton
add_executable(companion_test_host tests/test_host.cpp ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp)
target_link_libraries(companion_test_host PRIVATE sdk_hosting)
target_include_directories(companion_test_host PRIVATE src)
if(WIN32)
  target_sources(companion_test_host PRIVATE ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(UNIX AND NOT APPLE)
  target_sources(companion_test_host PRIVATE ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
if(UNIX AND NOT APPLE)
  target_link_libraries(companion_test_host PRIVATE dl pthread)
  target_link_options(companion_test_host PRIVATE -rdynamic)
endif()
if(WIN32)
  target_link_libraries(companion_test_host PRIVATE user32)
endif()
