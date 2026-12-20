add_subdirectory(core)
add_subdirectory(containers)
add_subdirectory(mem)
add_subdirectory(log)
add_subdirectory(log_backends)

if(PIXELFORGE_GPU_TEST)
  add_subdirectory(gpu)
endif()

# always at the end!
add_subdirectory(alloc)
