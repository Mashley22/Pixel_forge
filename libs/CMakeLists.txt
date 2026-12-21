add_subdirectory(core)
add_subdirectory(containers)
add_subdirectory(mem)
add_subdirectory(job_system)
add_subdirectory(log_backends)

if(PIXELFORGE_GPU_TEST)
  add_subdirectory(gpu)
endif()

if(PIXELFORGE_AUDIO_TEST)
  add_subdirectory(audio)
endif()

# always at the end!
add_subdirectory(alloc)
