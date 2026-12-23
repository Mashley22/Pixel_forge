add_library(PixelForge_gpu_lib)

target_link_libraries(PixelForge_gpu_lib
  PUBLIC
    PixelForge_gpu
    PixelForge_core
)

function(add_gpu_unit_test TEST_NAME)
  target_sources(${TEST_NAME}
    PRIVATE
      ${CMAKE_CURRENT_LIST_DIR}/../helpers/vulkan_validation_listener.cpp
  )

  target_link_libraries(${TEST_NAME}
    PUBLIC
      PixelForge_gpu_lib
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
