#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;

namespace {

std::optional<pf::gpu::Instance>
make_instance() {
  try {
    return pf::gpu::Instance{"PixelForge_tests"};
  } catch (const pf::gpu::VulkanError& e) {
    if (e.result() == VK_ERROR_INITIALIZATION_FAILED) {
      SKIP("no vulkan loader present");
    }
    FAIL("unexpected VulkanError result from instance creation");
  }
  return std::nullopt;
}

} // namespace

PF_TEST_CASE("instance creation and move", "[gpu]") {
  auto instance = make_instance();
  REQUIRE(instance.has_value());
  REQUIRE(instance->handle() != VK_NULL_HANDLE);

  pf::gpu::Instance moved{std::move(*instance)};
  REQUIRE(moved.handle() != VK_NULL_HANDLE);
  REQUIRE(instance->handle() == VK_NULL_HANDLE);
}

PF_TEST_CASE("physical device enumeration", "[gpu]") {
  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const std::uint32_t count = instance->count_physical_devices();
  if (count == 0) {
    SKIP("no vulkan device present");
  }

  std::vector<VkPhysicalDevice> handles(count);
  const auto n = instance->physical_devices(handles);
  CHECK(n <= handles.size());
  for (std::uint32_t i = 0; i < n; ++i) {
    CHECK(handles[i] != VK_NULL_HANDLE);
  }
}
