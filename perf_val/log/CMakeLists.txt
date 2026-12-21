add_library(PixelForge_log_perf_val_lib)

target_link_libraries(PixelForge_log_perf_val_lib
  PUBLIC
    PixelForge_log_backends
    PixelForge_containers
    PixelForge_mem
    PixelForge_core
)

function(add_log_perf_val VAL_NAME)

  add_executable(${VAL_NAME})

  target_link_libraries(${VAL_NAME}
    PRIVATE
      PixelForge_log_perf_val_lib
  )

  add_perf_val(${VAL_NAME})

endfunction()

add_log_perf_val(logger_ref_cost)

target_sources(logger_ref_cost
  PRIVATE
    pv_logger_ref_cost.cpp
)

# Catch2's TEST_CASE uses __COUNTER__; same suppression as add_unit_test
target_compile_options(logger_ref_cost
  PRIVATE
    -Wno-c2y-extensions
)

if(PIXELFORGE_ENABLE_FAST_LOG_BACKEND)
  add_subdirectory(fast)
endif()
