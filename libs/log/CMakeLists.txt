target_link_libraries(PixelForge_logging
  PRIVATE
    PixelForge_mem
    PixelForge_containers
    PixelForge_core
)

if(PIXELFORGE_TEST)
  target_compile_options(PixelForge_logging
    PRIVATE
      ${PEDANTIC_COMPILE_OPTIONS}
  )

  # -Wstrict-overflow fires inside libstdc++'s chrono formatter
  # (__formatter_chrono / bits/chrono.h) when GCC instantiates the
  # timestamp formatting in the console backend. The diagnostic lands in
  # system-header code (or at end-of-TU under -O0), so it cannot be scoped
  # with pragmas from module purview; disable it just for this file.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(PixelForge_logging PRIVATE
      -Wno-strict-overflow
    )
  endif()
endif()

set(PixelForge_logging_sources
  modules/record.cppm
  modules/logger_ref.cppm
  modules/console_backend.cppm
  modules/combined_backend.cppm
  logging.cppm
)

target_cxx_modules_public(PixelForge_logging
  ${PixelForge_logging_sources}
)
