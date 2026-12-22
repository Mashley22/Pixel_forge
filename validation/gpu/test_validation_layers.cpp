#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <volk.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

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
make_instance(bool validation_layers) {
  try {
    return pf::gpu::Instance{"PixelForge_tests", PF_GPU_API_VERSION, validation_layers};
  } catch (const pf::gpu::VulkanError& e) {
    FAIL("unexpected VulkanError result from instance creation: "
         << static_cast<int>(e.result()));
  }
  return std::nullopt;
}

} // namespace

PF_TEST_CASE("validation layer availability matches the loader", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  std::uint32_t count = 0;
  REQUIRE(vkEnumerateInstanceLayerProperties(&count, nullptr) == VK_SUCCESS);
  std::array<VkLayerProperties, 64> layers{};
  auto query_count = std::min<std::uint32_t>(count, 64u);
  const auto result = vkEnumerateInstanceLayerProperties(&query_count, layers.data());
  REQUIRE((result == VK_SUCCESS || result == VK_INCOMPLETE));

  bool native_available = false;
  for (std::uint32_t i = 0; i < query_count; ++i) {
    if (std::string_view{layers[i].layerName} == pf::gpu::validation_layer_name) {
      native_available = true;
    }
  }
  CHECK(pf::gpu::validation_layer_name == "VK_LAYER_KHRONOS_validation");
  CHECK(pf::gpu::validation_layer_available() == native_available);
}

PF_TEST_CASE("instance enables validation layers when requested", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;
  if (!pf::gpu::validation_layer_available()) {
    SKIP("no validation layer present");
  }

  auto instance = make_instance(true);
  REQUIRE(instance.has_value());
  REQUIRE_FALSE(instance->is_null());

  std::uint32_t device_count = 0;
  REQUIRE(vkEnumeratePhysicalDevices(instance->native_handle(), &device_count, nullptr) ==
          VK_SUCCESS);
  REQUIRE(device_count >= 1u);
  std::array<VkPhysicalDevice, 16> devices{};
  auto device_query = std::min<std::uint32_t>(device_count, 16u);
  REQUIRE(vkEnumeratePhysicalDevices(
              instance->native_handle(), &device_query, devices.data()) == VK_SUCCESS);

  std::uint32_t layer_count = 0;
  REQUIRE(vkEnumerateDeviceLayerProperties(devices[0], &layer_count, nullptr) ==
          VK_SUCCESS);
  std::array<VkLayerProperties, 16> enabled_layers{};
  auto layer_query = std::min<std::uint32_t>(layer_count, 16u);
  REQUIRE(vkEnumerateDeviceLayerProperties(
              devices[0], &layer_query, enabled_layers.data()) == VK_SUCCESS);

  bool active = false;
  for (std::uint32_t i = 0; i < layer_query; ++i) {
    if (std::string_view{enabled_layers[i].layerName} == pf::gpu::validation_layer_name) {
      active = true;
    }
  }
  CHECK(active);
}

PF_TEST_CASE("instance uses the build-configured default for validation layers",
             "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;
#ifdef PIXELFORGE_GPU_VALIDATION_LAYERS
  if (!pf::gpu::validation_layer_available()) {
    SKIP("no validation layer present");
  }
#endif

  try {
    pf::gpu::Instance instance{"PixelForge_tests"};
    REQUIRE_FALSE(instance.is_null());
  } catch (const pf::gpu::VulkanError& e) {
    FAIL("unexpected VulkanError result from default instance creation: "
         << static_cast<int>(e.result()));
  }
}

PF_TEST_CASE("instance runs without validation layers when disabled", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance(false);
  REQUIRE(instance.has_value());
  REQUIRE_FALSE(instance->is_null());
}

#ifdef PIXELFORGE_GPU_VALIDATION_LAYERS

PF_TEST_CASE("strict validation layers fail when the layer is missing", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;
  if (pf::gpu::validation_layer_available()) {
    SKIP("validation layer is present");
  }

  try {
    pf::gpu::Instance instance{"PixelForge_tests", PF_GPU_API_VERSION, true};
    FAIL("expected VulkanError when the validation layer is missing");
  } catch (const pf::gpu::VulkanError& e) {
    CHECK(e.result() == VK_ERROR_LAYER_NOT_PRESENT);
  }
}

#endif
