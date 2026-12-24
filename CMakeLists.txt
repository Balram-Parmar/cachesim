cmake_minimum_required(VERSION 3.16)
project(cachesim VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(CACHESIM_BUILD_TESTS "Build the cachesim test suite" ON)
option(CACHESIM_ENABLE_SANITIZERS "Enable address/undefined-behavior sanitizers" OFF)
option(CACHESIM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

function(cachesim_enable_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive-)
    if(CACHESIM_WARNINGS_AS_ERRORS)
      target_compile_options(${target} PRIVATE /WX)
    endif()
  else()
    target_compile_options(${target} PRIVATE
      -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion
    )
    if(CACHESIM_WARNINGS_AS_ERRORS)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
endfunction()

add_library(cachesim_core STATIC
  src/cache.cpp
  src/config.cpp
  src/hierarchy.cpp
  src/metrics.cpp
  src/report.cpp
  src/trace.cpp
  src/workload.cpp
)

target_include_directories(cachesim_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_compile_definitions(cachesim_core PUBLIC CACHESIM_VERSION="${PROJECT_VERSION}")
cachesim_enable_warnings(cachesim_core)

if(CACHESIM_ENABLE_SANITIZERS)
  if(MSVC)
    message(FATAL_ERROR "CACHESIM_ENABLE_SANITIZERS is only supported with GCC and Clang")
  endif()
  target_compile_options(cachesim_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(cachesim_core PUBLIC -fsanitize=address,undefined)
endif()

add_executable(cachesim src/main.cpp)
target_link_libraries(cachesim PRIVATE cachesim_core)
cachesim_enable_warnings(cachesim)

include(GNUInstallDirs)
install(TARGETS cachesim RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(CACHESIM_BUILD_TESTS)
  enable_testing()
  add_executable(cachesim_tests tests/test_main.cpp)
  target_link_libraries(cachesim_tests PRIVATE cachesim_core)
  cachesim_enable_warnings(cachesim_tests)
  add_test(NAME cachesim_tests COMMAND cachesim_tests)
endif()
