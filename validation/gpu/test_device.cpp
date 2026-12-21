#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::RequireFail;

namespace {

bool
loader_available() {
  try {
    pf::gpu::LoaderGuard guard;
  } catch (const pf::gpu::VulkanError& e) {
    if (e.result() == VK_ERROR_INITIALIZATION_FAILED) {
      return false;
    }
    throw;
  }
  return true;
}

std::optional<pf::gpu::Instance>
make_instance() {
  try {
    return pf::gpu::Instance{"PixelForge_tests"};
  } catch (const pf::gpu::VulkanError& e) {
    FAIL("unexpected VulkanError result from instance creation: "
         << static_cast<int>(e.result()));
  }
  return std::nullopt;
}

} // namespace

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("instance requires an initialized loader", "[gpu]") {
  REQUIRE_FALSE(pf::gpu::is_initialized());
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::Instance{"PixelForge_tests"});
}

#endif

static_assert(pf::gpu::PhysicalDevice{}.is_null());

PF_TEST_CASE("physical device nullness", "[gpu]") {
  const pf::gpu::PhysicalDevice null_device{};
  CHECK(null_device.is_null());
  CHECK(null_device.native_handle() == VK_NULL_HANDLE);

  const pf::gpu::PhysicalDevice device{VK_NULL_HANDLE};
  CHECK(device.is_null());
  CHECK(device.native_handle() == VK_NULL_HANDLE);
}

PF_TEST_CASE("instance creation and move", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  REQUIRE(instance->native_handle() != VK_NULL_HANDLE);
  REQUIRE_FALSE(instance->is_null());

  pf::gpu::Instance moved{std::move(*instance)};
  REQUIRE(moved.native_handle() != VK_NULL_HANDLE);
  REQUIRE_FALSE(moved.is_null());
  REQUIRE(instance->native_handle() == VK_NULL_HANDLE);
  REQUIRE(instance->is_null());
}

PF_TEST_CASE("physical device enumeration", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const std::uint32_t count = instance->count_physical_devices();
  if (count == 0) {
    SKIP("no vulkan device present");
  }

  std::vector<pf::gpu::PhysicalDevice> handles(count);
  const auto n = instance->physical_devices(handles);
  CHECK(n <= handles.size());
  for (std::uint32_t i = 0; i < n; ++i) {
    CHECK(handles[i].native_handle() != VK_NULL_HANDLE);
    CHECK_FALSE(handles[i].is_null());
  }
}

PF_TEST_CASE("logical device creation and move", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const std::uint32_t count = instance->count_physical_devices();
  if (count == 0) {
    SKIP("no vulkan device present");
  }

  std::vector<pf::gpu::PhysicalDevice> devices(count);
  const auto n = instance->physical_devices(devices);
  REQUIRE(n > 0);
  const pf::gpu::PhysicalDevice device = devices.front();

  const std::uint32_t family_count = pf::gpu::count_queue_families(device);
  std::vector<pf::gpu::QueueFamilyProperties> families(family_count);
  REQUIRE(pf::gpu::queue_families(device, families) == family_count);

  auto family = pf::gpu::compute_queue_family(families);
  if (!family.has_value()) {
    SKIP("no compute-capable queue family");
  }

  pf::gpu::LogicalDevice logical{device, *family};
  REQUIRE(logical.native_handle() != VK_NULL_HANDLE);
  REQUIRE_FALSE(logical.is_null());
  const auto queue = pf::gpu::device_queue(logical, *family);
  REQUIRE_FALSE(queue.is_null());
  CHECK(queue.native_handle() != VK_NULL_HANDLE);

  pf::gpu::LogicalDevice moved{std::move(logical)};
  REQUIRE(moved.native_handle() != VK_NULL_HANDLE);
  REQUIRE_FALSE(moved.is_null());
  REQUIRE_FALSE(pf::gpu::device_queue(moved, *family).is_null());
  REQUIRE(logical.native_handle() == VK_NULL_HANDLE);
  REQUIRE(logical.is_null());

  logical = std::move(moved);
  REQUIRE(logical.native_handle() != VK_NULL_HANDLE);
  REQUIRE_FALSE(logical.is_null());
  REQUIRE_FALSE(pf::gpu::device_queue(logical, *family).is_null());
  REQUIRE(moved.native_handle() == VK_NULL_HANDLE);
  REQUIRE(moved.is_null());
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("logical device requires a physical device", "[gpu]") {
  REQUIRE_PF_REQUIRE_FAIL((pf::gpu::LogicalDevice{pf::gpu::PhysicalDevice{}, 0}));
}

#endif
