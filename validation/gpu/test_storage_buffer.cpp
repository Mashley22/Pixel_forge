#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.gpu_test_helpers;

using pf::gpu::Buffer;
using pf::gpu::BufferDesc;
using pf::gpu::BufferUsageFlagBits;
using pf::gpu::BufferUsageFlags;
using pf::gpu::StorageBuffer;
using pf::gpu_test_helpers::loader_available;
using pf::gpu_test_helpers::make_instance;
using pf::gpu_test_helpers::make_logical_device;

PF_TEST_CASE("storage buffer view stores buffer, size and offset", "[gpu]") {
  constexpr StorageBuffer empty{};
  CHECK(empty.is_null());
  CHECK(empty.buffer() == nullptr);
  CHECK(empty.size_bytes() == 0u);
  CHECK(empty.offset_bytes() == 0u);

  constexpr StorageBuffer null_view{nullptr, 256, 64};
  CHECK(null_view.is_null());
  CHECK(null_view.buffer() == nullptr);
  CHECK(null_view.size_bytes() == 256u);
  CHECK(null_view.offset_bytes() == 64u);

  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  Buffer buffer{result->device,
                BufferDesc{.size_bytes = 256,
                           .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)}};
  const StorageBuffer whole{&buffer};
  CHECK_FALSE(whole.is_null());
  CHECK(whole.buffer() == &buffer);
  CHECK(whole.size_bytes() == VK_WHOLE_SIZE);
  CHECK(whole.offset_bytes() == 0u);

  const StorageBuffer view{&buffer, 128, 32};
  CHECK_FALSE(view.is_null());
  CHECK(view.buffer() == &buffer);
  CHECK(view.size_bytes() == 128u);
  CHECK(view.offset_bytes() == 32u);

  const StorageBuffer copied = view;
  CHECK(copied.buffer() == &buffer);
  CHECK(copied.size_bytes() == 128u);
  CHECK(copied.offset_bytes() == 32u);
}
