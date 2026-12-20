add_log_unit_test(test_console_backend)

target_sources(test_console_backend
  PRIVATE
    test_console_backend.cpp
)

add_log_unit_test(test_combined_backend)

target_sources(test_combined_backend
  PRIVATE
    test_combined_backend.cpp
)
