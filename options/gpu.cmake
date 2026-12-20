option(PIXELFORGE_GPU_TEST "Build the GPU (Vulkan) layer and its validation tests" ON)

if(PIXELFORGE_GPU_TEST)
  find_package(Vulkan REQUIRED)
endif()
