add_library(PixelForge_alloc_lib)

target_link_libraries(PixelForge_alloc_lib
  PUBLIC
    PixelForge_alloc
    PixelForge_logging
    PixelForge_mem
    PixelForge_containers
    PixelForge_core
)

function(add_alloc_unit_test TEST_NAME)
  target_link_libraries(${TEST_NAME}
    PUBLIC
      PixelForge_alloc_lib
  )

  add_unit_test(${TEST_NAME})
endfunction()

add_executable(test_alloc_api
  test_alloc_api.cpp
)

add_alloc_unit_test(test_alloc_api)

add_executable(test_reservation
  test_reservation.cpp
)

add_alloc_unit_test(test_reservation)
