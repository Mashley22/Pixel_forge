if(PIXELFORGE_TEST)
  target_compile_options(PixelForge_core
    PRIVATE
      ${PEDANTIC_COMPILE_OPTIONS}
  )

  # -Wstrict-overflow fires inside libstdc++'s chrono formatter
  # (__formatter_chrono / bits/chrono.h) when GCC instantiates the
  # timestamp formatting in the console backend. The diagnostic lands in
  # system-header code (or at end-of-TU under -O0), so it cannot be scoped
  # with pragmas from module purview; disable it just for this file.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(PixelForge_core PRIVATE
      -Wno-strict-overflow
    )
  endif()
endif()

target_include_directories(PixelForge_core
  PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/include
)

add_subdirectory(require) # require must be first for the stupid cmake file set stuff
add_subdirectory(math)
add_subdirectory(errors)
add_subdirectory(utils)
add_subdirectory(buffer)
add_subdirectory(meta)
add_subdirectory(pointers)
add_subdirectory(log)
add_subdirectory(job)

target_cxx_modules_public(PixelForge_core
  core.cppm
)
