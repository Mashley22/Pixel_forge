option(PIXELFORGE_AGGRESSIVE_OPTIMISATIONS "Enable -O3 with LTO" OFF)
option(PIXELFORGE_PERF_VAL "Performance validation" OFF)
option(PIXELFORGE_TEST "Test build" OFF)
option(PIXELFORGE_SANITIZE_ADDRESS "Build with AddressSanitizer" OFF)
option(PIXELFORGE_SANITIZE_THREAD "Build with ThreadSanitizer" OFF)

if(CMAKE_BUILD_TYPE MATCHES "^Rel")
  set(PIXELFORGE_REQUIRE_THROWS_ON_FAILURE_DEFAULT OFF)
else()
  set(PIXELFORGE_REQUIRE_THROWS_ON_FAILURE_DEFAULT ${PIXELFORGE_TEST})
endif()
option(PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  "Throw on pf::require failure instead of using the configured fail policy"
  ${PIXELFORGE_REQUIRE_THROWS_ON_FAILURE_DEFAULT})

if(PIXELFORGE_TEST)
  add_compile_definitions(PIXELFORGE_TEST)
endif()

if(PIXELFORGE_REQUIRE_THROWS_ON_FAILURE)
  add_compile_definitions(PIXELFORGE_REQUIRE_THROWS_ON_FAILURE)
endif()

if(PIXELFORGE_PERF_VAL)
  add_compile_definitions(PIXELFORGE_TEST)
  if (NOT PIXELFORGE_AGGRESSIVE_OPTIMISATIONS)
    message(FATAL_ERROR "Please enable aggressive optimisations when building performance validations")
  endif()
endif()

if(PIXELFORGE_SANITIZE_ADDRESS AND PIXELFORGE_SANITIZE_THREAD)
  message(FATAL_ERROR "AddressSanitizer and ThreadSanitizer cannot be combined, pick one")
endif()

if(PIXELFORGE_SANITIZE_ADDRESS)
  message(STATUS "AddressSanitizer and UndefinedBehaviorSanitizer enabled")
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

if(PIXELFORGE_SANITIZE_THREAD)
  message(STATUS "ThreadSanitizer enabled")
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
endif()

if(PIXELFORGE_AGGRESSIVE_OPTIMISATIONS)
  add_compile_definitions(PIXELFORGE_AGGRESSIVE_OPTIMISATIONS)

  include(CheckIPOSupported)
  check_ipo_supported(RESULT supported OUTPUT error)

  if(supported)
    message(STATUS "IPO / LTO enabled")
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)

  else()
    message(STATUS "IPO / LTO not supported: <${error}>")
  endif()

  if(MSVC)
    add_compile_options("/Ox")
  else()
    add_compile_options("-O3")
  endif()
endif()

