cmake_minimum_required(VERSION 3.25)

# Verdandi MIDI Probe (A, B, C): a TEST plug-in (several VST3 event output buses, one note a second per bus), a project of its own: plugin/CMakeLists.txt,
# plugin/probe/CMakeLists.txt and the Verdandi Companion plug-ins are not touched by it. Built against the same pinned Steinberg VST3 SDK (MIT).
# Usage:  cmake -S plugin/probe/midi -B build-midiprobe -DVST3_SDK_ROOT=<path to vst3sdk> [-DPROBE_BUILD=<commit>]

set(SMTG_USE_STATIC_CRT ON CACHE BOOL "" FORCE) # no Visual C++ redistributable needed on the owner's PC
set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES ON CACHE BOOL "") # gives the validator (and sdk_hosting)
set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "" FORCE)
set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)
set(SMTG_RUN_VST_VALIDATOR OFF CACHE BOOL "" FORCE)

set(VST3_SDK_ROOT "" CACHE PATH "path to the vst3sdk checkout")
if(NOT VST3_SDK_ROOT OR NOT EXISTS "${VST3_SDK_ROOT}/CMakeLists.txt")
  message(FATAL_ERROR "set -DVST3_SDK_ROOT=<vst3sdk checkout> (see plugin/ci/fetch-sdk.sh)")
endif()

project(VerdandiMidiProbe VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(PROBE_BUILD "dev" CACHE STRING "commit shown in the plug-in window and log")

add_subdirectory(${VST3_SDK_ROOT} ${CMAKE_BINARY_DIR}/vst3sdk)
smtg_enable_vst3_sdk()

# target | PROBE_VARIANT
set(PROBE_VARIANTS "midiprobe_a|0" "midiprobe_b|1" "midiprobe_c|2")
foreach(v IN LISTS PROBE_VARIANTS)
  string(REPLACE "|" ";" f "${v}")
  list(GET f 0 vtarget)
  list(GET f 1 vvariant)
  smtg_add_vst3plugin(${vtarget} src/midiprobe.cpp)
  target_include_directories(${vtarget} PRIVATE src)
  target_compile_definitions(${vtarget} PRIVATE PROBE_VARIANT=${vvariant} "PROBE_BUILD=\"${PROBE_BUILD}\"" _CRT_SECURE_NO_WARNINGS)
  target_link_libraries(${vtarget} PRIVATE sdk)
  if(MSVC)
    target_compile_options(${vtarget} PRIVATE /W3 /utf-8)
  else()
    target_compile_options(${vtarget} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
endforeach()

# the test host: loads a built module like a DAW would and plays it
add_executable(midiprobe_test_host tests/midiprobe_host.cpp ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp)
target_link_libraries(midiprobe_test_host PRIVATE sdk_hosting)
if(WIN32)
  target_sources(midiprobe_test_host PRIVATE ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
  target_link_libraries(midiprobe_test_host PRIVATE user32)
  target_compile_definitions(midiprobe_test_host PRIVATE _CRT_SECURE_NO_WARNINGS)
elseif(UNIX AND NOT APPLE)
  target_sources(midiprobe_test_host PRIVATE ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
  target_link_libraries(midiprobe_test_host PRIVATE dl pthread)
  target_link_options(midiprobe_test_host PRIVATE -rdynamic)
endif()
