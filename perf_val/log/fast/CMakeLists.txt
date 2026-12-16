add_log_perf_val(fast_block_add_record)

target_sources(fast_block_add_record
  PRIVATE
    pv_fast_block.cpp
)

# Catch2's TEST_CASE uses __COUNTER__; same suppression as add_unit_test
target_compile_options(fast_block_add_record
  PRIVATE
    -Wno-c2y-extensions
)
