# BozoEngine: The Bozos' static recompiler and runtime for PlayStation 2 games.
cmake_minimum_required(VERSION 3.20)
project(BozoEngine VERSION 0.7.103 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The headers recompiled code includes (bozo/recomp.h and what it pulls in).
add_library(bozo_runtime_headers INTERFACE)
target_include_directories(bozo_runtime_headers INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/runtime/include)

# The EE's main RAM in MB (bozo/ram_size.h): 32, the console's; a port may give its game 64 or 128 (a development kit's)
# for what it adds beside the game, whose own addresses stay below 32 MB. The runtime and the port's generated code
# must agree, so it is the headers' definition: everything built against them sees the same size.
set(BOZO_EE_RAM_MB 32 CACHE STRING "The EE's main RAM in MB: 32 (the console's), 64 or 128")
set_property(CACHE BOZO_EE_RAM_MB PROPERTY STRINGS 32 64 128)
if(NOT BOZO_EE_RAM_MB MATCHES "^(32|64|128)$")
  message(FATAL_ERROR "BOZO_EE_RAM_MB must be 32, 64 or 128 (it is ${BOZO_EE_RAM_MB})")
endif()
target_compile_definitions(bozo_runtime_headers INTERFACE BOZO_EE_RAM_MB=${BOZO_EE_RAM_MB})

# The checkers and log readers (tools/replay, tools/run) need zlib; a port building BozoEngine as part of its own tree
# without zlib (the build kit) turns them off. The recompiler and the runtime have no dependency.
option(BOZO_BUILD_TOOLS "Build the call-log and capture tools (bozo-run, bozo-replay; need zlib)" ON)

# The real-time platform layer (bozo_app: an SDL3 window with an OpenGL 3.3 context, the renderer presenting, the PC's
# keyboard and gamepad). Off, nothing needs SDL3 (headless runs, the checkers). SDL3 is built static from a pinned
# release (runtime/CMakeLists.txt); FETCHCONTENT_SOURCE_DIR_SDL3=<folder> builds it from a source tree already there
# (the build kit's deps/, no network).
option(BOZO_APP "Build the real-time platform layer (bozo_app: SDL3 window, OpenGL 3.3)" OFF)

# The PS1 target (docs/ps1-target.md): a second machine beside the EE, for PlayStation games. Off, nothing of it is
# configured or built, and a PS2 port builds exactly as before.
option(BOZO_PS1 "Build the PS1 target (bozo_ps1; with BOZO_APP, bozo_ps1_app)" OFF)

add_subdirectory(recompiler)
add_subdirectory(runtime)
if(BOZO_BUILD_TOOLS)
  add_subdirectory(tools/replay)
  add_subdirectory(tools/run)
endif()
add_subdirectory(tools/externals)

include(CTest)
if(BUILD_TESTING AND PROJECT_IS_TOP_LEVEL)
  add_subdirectory(tests)
endif()
