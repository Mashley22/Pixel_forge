add_library(PixelForge_gpu_lib)

target_link_libraries(PixelForge_gpu_lib
  PUBLIC
    PixelForge_gpu
    PixelForge_core
)

function(add_gpu_unit_test TEST_NAME)
  target_link_libraries(${TEST_NAME}
    PUBLIC
      PixelForge_gpu_lib
  )

  add_unit_test(${TEST_NAME})
endfunction()

add_executable(test_loader
  test_loader.cpp
)

add_gpu_unit_test(test_loader)

add_executable(test_device
  test_device.cpp
)

add_gpu_unit_test(test_device)
