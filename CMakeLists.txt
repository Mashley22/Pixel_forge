# since the c++ modules stuff
cmake_minimum_required(VERSION 3.28)

project(PixelForge VERSION 0.0.1 LANGUAGES CXX)

set(PIXELFORGE_MINIMUM_CXX_STANDARD 26)

if(NOT DEFINED CMAKE_CXX_STANDARD)
  message(STATUS "No c++ standard found, defaulting to ${PIXELFORGE_MINIMUM_CXX_STANDARD}")
  set(CMAKE_CXX_STANDARD ${PIXELFORGE_MINIMUM_CXX_STANDARD})
elseif(CMAKE_CXX_STANDARD LESS ${PIXELFORGE_MINIMUM_CXX_STANDARD})
  message(FATAL_ERROR 
    "c++ standard set too low: ${CMAKE_CXX_STANDARD}. Need ${PIXELFORGE_MINIMUM_CXX_STANDARD} atleast!")
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # no stable abi
  add_compile_options(-Wno-interference-size)
endif()

# Doxygen configuration
if(NOT TARGET doxygen)
  find_package(Doxygen QUIET)
  if(DOXYGEN_FOUND)
    set(DOXYGEN_IN ${CMAKE_CURRENT_SOURCE_DIR}/docs/doxygen/Doxyfile.in)
    set(DOXYGEN_OUT ${CMAKE_CURRENT_BINARY_DIR}/doxygen)
    configure_file(${DOXYGEN_IN} ${DOXYGEN_OUT} @ONLY)
    doxygen_add_docs(doxydocs ${DOXYGEN_OUT} COMMENT "Generating API documentation")
    add_custom_target(doxygen ALL DEPENDS doxydocs)
  endif()
endif()

include(cmake/utils.cmake)

# These declare the options guarding the target creation below.
include(options/gpu.cmake)
include(options/audio.cmake)
include(options/examples.cmake)

add_library(PixelForge_core OBJECT)
add_library(PixelForge_containers OBJECT)
add_library(PixelForge_mem OBJECT)
add_library(PixelForge_job_system OBJECT)
add_library(PixelForge_log_backends OBJECT)
add_library(PixelForge_alloc OBJECT)

if(PIXELFORGE_GPU_TEST)
  enable_language(C)
  add_library(PixelForge_gpu OBJECT)
  add_subdirectory(extern/volk)
endif()

if(PIXELFORGE_AUDIO_TEST)
  enable_language(C)
  add_library(PixelForge_audio OBJECT)
  add_library(miniaudio STATIC)
  target_sources(miniaudio PRIVATE extern/miniaudio/miniaudio.c)
  target_include_directories(miniaudio PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/extern/miniaudio>
  )
  target_compile_definitions(miniaudio PUBLIC
    MA_NO_ENGINE
    MA_NO_NODE_GRAPH
    MA_NO_RESOURCE_MANAGER
  )
  find_package(Threads REQUIRED)
  set(MINIAUDIO_LIBS Threads::Threads ${CMAKE_DL_LIBS})
  if(UNIX AND NOT APPLE)
    list(APPEND MINIAUDIO_LIBS m)
  endif()
  target_link_libraries(miniaudio PUBLIC ${MINIAUDIO_LIBS})
endif()



include(options/build.cmake)
include(options/log.cmake)

add_subdirectory(libs)

if(PIXELFORGE_TEST)
  enable_testing()
  include(CTest)

  add_subdirectory(extern/catch2)
  list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/extern/catch2/extras")
  include(Catch)

  add_subdirectory(validation)
endif()

if(PIXELFORGE_PERF_VAL)
  enable_testing()
  include(CTest)

  add_subdirectory(extern/catch2)
  list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/extern/catch2/extras")
  include(Catch)

  add_subdirectory(extern/benchpp)

  add_subdirectory(perf_val)
endif()

if(PIXELFORGE_EXAMPLES AND PIXELFORGE_AUDIO_TEST)
  add_subdirectory(examples)
endif()
