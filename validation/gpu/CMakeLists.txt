add_library(PixelForge_gpu_lib INTERFACE)

target_link_libraries(PixelForge_gpu_lib
  INTERFACE
    $<TARGET_OBJECTS:PixelForge_gpu>
    $<TARGET_OBJECTS:PixelForge_core>
    PixelForge_gpu
    PixelForge_core
)

add_library(PixelForge_gpu_test_helpers)

target_cxx_modules_public(PixelForge_gpu_test_helpers
  gpu_test_helpers.cppm
)

target_link_libraries(PixelForge_gpu_test_helpers
  PUBLIC
    PixelForge_gpu_lib
    Catch2::Catch2WithMain
)

target_compile_options(PixelForge_gpu_test_helpers
  PRIVATE
    ${PEDANTIC_COMPILE_OPTIONS}
    -Wno-double-promotion
    -Wno-c2y-extensions
)

add_library(PixelForge_gpu_validation_listener STATIC
  ../helpers/vulkan_validation_listener.cpp
)

target_link_libraries(PixelForge_gpu_validation_listener
  PUBLIC
    PixelForge_gpu_lib
    Catch2::Catch2
)

target_compile_options(PixelForge_gpu_validation_listener
  PRIVATE
    ${PEDANTIC_COMPILE_OPTIONS}
    -Wno-double-promotion
    -Wno-c2y-extensions
)

set(PF_GPU_VALIDATION_LISTENER_LINK
  "$<LINK_LIBRARY:WHOLE_ARCHIVE,PixelForge_gpu_validation_listener>"
)

function(add_gpu_unit_test TEST_NAME)
  target_link_libraries(${TEST_NAME}
    PUBLIC
      PixelForge_gpu_lib
      PixelForge_gpu_test_helpers
      ${PF_GPU_VALIDATION_LISTENER_LINK}
  )

  if(PIXELFORGE_SANITIZE_ADDRESS)
    # The Vulkan driver makes a one-time 128-byte allocation from a driver
    # thread's pthread_once path (realloc inside the driver, not PixelForge
    # code), which LeakSanitizer reports at exit. Keep the address and
    # undefined behaviour sanitizers active for GPU tests, but turn off leak
    # detection so driver-internal allocations do not fail the sanitizer job.
    add_unit_test(${TEST_NAME} PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
  elseif(PIXELFORGE_SANITIZE_THREAD)
    # When the Khronos validation layer is active it creates a background
    # thread whose condvar/mutex accesses race with the layer's own teardown
    # on instance destruction. Both stacks are inside the uninstrumented layer
    # library; ignore interceptors called from non-instrumented modules so
    # races in PixelForge code (including our debug messenger callback) are
    # still reported.
    add_unit_test(${TEST_NAME}
      PROPERTIES ENVIRONMENT "TSAN_OPTIONS=ignore_noninstrumented_modules=1"
    )
  else()
    add_unit_test(${TEST_NAME})
  endif()
endfunction()

add_executable(test_loader
  test_loader.cpp
)

add_gpu_unit_test(test_loader)

add_executable(test_device
  test_device.cpp
)

add_gpu_unit_test(test_device)

add_executable(test_queues
  test_queues.cpp
)

add_gpu_unit_test(test_queues)

add_executable(test_properties
  test_properties.cpp
)

add_gpu_unit_test(test_properties)

add_executable(test_validation_layers
  test_validation_layers.cpp
)

add_gpu_unit_test(test_validation_layers)

add_executable(test_sync
  test_sync.cpp
)

add_gpu_unit_test(test_sync)

add_executable(test_memory
  test_memory.cpp
)

add_gpu_unit_test(test_memory)

add_executable(test_command
  test_command.cpp
)

add_gpu_unit_test(test_command)

add_executable(test_compute
  test_compute.cpp
)

target_compile_definitions(test_compute
  PRIVATE
    PF_GPU_COMPUTE_SHADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/kernels/double_buffer.spv"
    PF_GPU_COMPUTE_SHADER_3D_PATH="${CMAKE_CURRENT_SOURCE_DIR}/kernels/double_buffer_3d.spv"
)

add_executable(test_storage_buffer
  test_storage_buffer.cpp
)

target_compile_definitions(test_storage_buffer
  PRIVATE
    PF_GPU_COMPUTE_SHADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/kernels/double_buffer.spv"
)

add_gpu_unit_test(test_storage_buffer)

add_gpu_unit_test(test_compute)

# Deliberately failing case: run via the JUnit checker below rather than catch_discover_tests.
add_executable(test_validation_listener
  test_validation_listener.cpp
)

target_link_libraries(test_validation_listener
  PRIVATE
    PixelForge_gpu_lib
    Catch2::Catch2WithMain
    PixelForge_validation_helpers
    ${PF_GPU_VALIDATION_LISTENER_LINK}
)

target_compile_options(test_validation_listener
  PRIVATE
    ${PEDANTIC_COMPILE_OPTIONS}
    -Wno-double-promotion
    -Wno-c2y-extensions
)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_test(NAME validation_listener_junit
  COMMAND Python3::Interpreter
    ${CMAKE_CURRENT_LIST_DIR}/../../tools/check_validation_listener_junit.py
    $<TARGET_FILE:test_validation_listener>
)

if(PIXELFORGE_SANITIZE_ADDRESS)
  set_tests_properties(validation_listener_junit
    PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
  )
endif()
