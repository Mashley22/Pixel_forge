if(PIXELFORGE_TEST)
  target_compile_options(PixelForge_core
    PRIVATE
      ${PEDANTIC_COMPILE_OPTIONS}
  )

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
add_subdirectory(worker)

target_cxx_modules_public(PixelForge_core
  core.cppm
)
