cmake_minimum_required(VERSION 3.25)

# Verdandi Probe Params: a TEST plug-in (128 host parameters whose names change while it runs), a project of its own: plugin/CMakeLists.txt and the
# Verdandi Companion plug-ins are not touched by it. Built against the same pinned Steinberg VST3 SDK (MIT).
# Usage:  cmake -S plugin/probe -B build-probe -DVST3_SDK_ROOT=<path to vst3sdk> [-DPROBE_BUILD=<commit>]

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

project(VerdandiProbeParams VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(PROBE_BUILD "dev" CACHE STRING "commit shown in the plug-in window and log")

add_subdirectory(${VST3_SDK_ROOT} ${CMAKE_BINARY_DIR}/vst3sdk)
smtg_enable_vst3_sdk()

# target | PROBE_UNITS
set(PROBE_VARIANTS "probe_params|0" "probe_params_units|1")
foreach(v IN LISTS PROBE_VARIANTS)
  string(REPLACE "|" ";" f "${v}")
  list(GET f 0 vtarget)
  list(GET f 1 vunits)
  smtg_add_vst3plugin(${vtarget} src/probe.cpp)
  target_include_directories(${vtarget} PRIVATE src)
  target_compile_definitions(${vtarget} PRIVATE PROBE_UNITS=${vunits} "PROBE_BUILD=\"${PROBE_BUILD}\"" _CRT_SECURE_NO_WARNINGS)
  target_link_libraries(${vtarget} PRIVATE sdk)
  if(MSVC)
    target_compile_options(${vtarget} PRIVATE /W3 /utf-8)
  else()
    target_compile_options(${vtarget} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
endforeach()

# the test host: loads a built module like a DAW would, with a host that records what the plug-in tells it
add_executable(probe_test_host tests/probe_host.cpp ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp)
target_link_libraries(probe_test_host PRIVATE sdk_hosting)
target_include_directories(probe_test_host PRIVATE src)
if(WIN32)
  target_sources(probe_test_host PRIVATE ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
  target_link_libraries(probe_test_host PRIVATE user32)
  target_compile_definitions(probe_test_host PRIVATE _CRT_SECURE_NO_WARNINGS)
elseif(UNIX AND NOT APPLE)
  target_sources(probe_test_host PRIVATE ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
  target_link_libraries(probe_test_host PRIVATE dl pthread)
  target_link_options(probe_test_host PRIVATE -rdynamic)
endif()
