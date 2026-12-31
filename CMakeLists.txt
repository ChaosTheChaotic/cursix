cmake_minimum_required(VERSION 3.16)
project(cursix VERSION 0.1.0 LANGUAGES C)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "cursix is Linux-only (evdev / VT ioctls)")
endif()

include(GNUInstallDirs)
include(CTest)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(USE_CCACHE "Use ccache if available" OFF)
option(USE_LTO "Enable LTO if supported" ON)
option(BUILD_SHARED "Build the LD_PRELOAD library" ON)
option(BUILD_STATIC "Build the core as a static library" ON)
option(WERROR "Treat warnings as errors" OFF)

find_package(Threads REQUIRED)
find_program(CCACHE_PROGRAM ccache)
if(USE_CCACHE AND CCACHE_PROGRAM)
  set(CMAKE_C_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
endif()

set(CURSIX_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
if(WERROR)
  list(APPEND CURSIX_WARNINGS -Werror)
endif()

set(CURSIX_CORE_SOURCES
  src/config.c src/device.c src/speed.c src/touchpad.c
  src/pipeline.c src/caps.c src/vt.c)

# Syscall free so it is linkable into the preload library and into the tests
add_library(cursix_core OBJECT ${CURSIX_CORE_SOURCES})
target_include_directories(cursix_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/private>)
target_compile_definitions(cursix_core PRIVATE
  _GNU_SOURCE CURSIX_VERSION="${PROJECT_VERSION}")
target_compile_options(cursix_core PRIVATE ${CURSIX_WARNINGS} -pthread)

if(USE_LTO)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT lto_ok OUTPUT lto_err)
  if(lto_ok)
    set_property(TARGET cursix_core PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
  else()
    message(STATUS "LTO unavailable: ${lto_err}")
  endif()
endif()

if(BUILD_SHARED)
  add_library(cursix SHARED src/interpose.c $<TARGET_OBJECTS:cursix_core>)
  target_include_directories(cursix PRIVATE include src/private)
  target_compile_definitions(cursix PRIVATE
    _GNU_SOURCE CURSIX_VERSION="${PROJECT_VERSION}")
  target_compile_options(cursix PRIVATE ${CURSIX_WARNINGS} -pthread)
  target_link_libraries(cursix PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
  target_link_options(cursix PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/export.map")
  set_property(TARGET cursix APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/export.map")
  install(TARGETS cursix LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()

if(BUILD_STATIC)
  add_library(cursix-static STATIC $<TARGET_OBJECTS:cursix_core>)
  set_target_properties(cursix-static PROPERTIES OUTPUT_NAME cursix)
  target_include_directories(cursix-static PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
  install(TARGETS cursix-static ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()

configure_file(scripts/cursix-run.in ${CMAKE_CURRENT_BINARY_DIR}/cursix-run @ONLY)
install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/cursix-run DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
