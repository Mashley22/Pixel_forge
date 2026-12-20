option(PIXELFORGE_GPU_TEST "Build the GPU (Vulkan) layer and its validation tests" OFF)

if(PIXELFORGE_GPU_TEST)
  find_package(Vulkan REQUIRED)
endif()
