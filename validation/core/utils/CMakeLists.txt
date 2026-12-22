add_executable(test_fmt
  test_fmt.cpp
)

add_executable(test_c_str
  test_c_str.cpp
)

add_core_unit_test(test_c_str)
add_core_unit_test(test_fmt)
