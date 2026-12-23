#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::RequireFail;
using pf::gpu::DeviceExtension;
using pf::gpu::DeviceFeatures;
using pf::gpu::DeviceLimits;
using pf::gpu::DeviceProperties;
using pf::gpu::PhysicalDeviceType;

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

std::optional<pf::gpu::PhysicalDevice>
first_physical_device(const pf::gpu::Instance& instance) {
  const std::uint32_t count = instance.count_physical_devices();
  if (count == 0) {
    return std::nullopt;
  }
  std::vector<pf::gpu::PhysicalDevice> devices(count);
  const auto written = instance.physical_devices(devices);
  REQUIRE(written >= 1u);
  return devices[0];
}

VkPhysicalDeviceProperties
synthetic_properties(std::string_view name) {
  VkPhysicalDeviceProperties native{};
  native.apiVersion = VK_API_VERSION_1_3;
  native.driverVersion = 0x1234u;
  native.vendorID = 0xabcdu;
  native.deviceID = 0x5678u;
  native.deviceType = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
  std::memcpy(native.deviceName, name.data(), name.size());
  native.limits.maxStorageBufferRange = 1u << 27u;
  native.limits.maxComputeSharedMemorySize = 1u << 15u;
  native.limits.maxComputeWorkGroupCount[0] = 65535u;
  native.limits.maxComputeWorkGroupCount[1] = 65535u;
  native.limits.maxComputeWorkGroupCount[2] = 65535u;
  native.limits.maxComputeWorkGroupSize[0] = 1024u;
  native.limits.maxComputeWorkGroupSize[1] = 1024u;
  native.limits.maxComputeWorkGroupSize[2] = 64u;
  native.limits.maxComputeWorkGroupInvocations = 1024u;
  native.limits.nonCoherentAtomSize = 64u;
  native.limits.maxPushConstantsSize = 256u;
  return native;
}

} // namespace

constexpr bool
physical_device_type_is_constexpr() {
  return pf::gpu::from_native(VK_PHYSICAL_DEVICE_TYPE_CPU) == PhysicalDeviceType::Cpu &&
         pf::gpu::to_native(PhysicalDeviceType::Cpu) == VK_PHYSICAL_DEVICE_TYPE_CPU &&
         pf::gpu::to_native(PhysicalDeviceType::IntegratedGpu) ==
             VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
}

static_assert(physical_device_type_is_constexpr());
static_assert(DeviceProperties{}.device_name().empty());
static_assert(DeviceProperties{}.device_type() == PhysicalDeviceType::Other);
static_assert(DeviceLimits{}.non_coherent_atom_size() == 1u);
static_assert(DeviceFeatures{}.timeline_semaphore() == false);
static_assert(DeviceExtension{}.name().empty());

PF_TEST_CASE("physical device type conversion", "[gpu]") {
  const auto check = [](VkPhysicalDeviceType native, PhysicalDeviceType type) {
    CHECK(pf::gpu::from_native(native) == type);
    CHECK(pf::gpu::to_native(type) == native);
  };

  check(VK_PHYSICAL_DEVICE_TYPE_OTHER, PhysicalDeviceType::Other);
  check(VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, PhysicalDeviceType::IntegratedGpu);
  check(VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, PhysicalDeviceType::DiscreteGpu);
  check(VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU, PhysicalDeviceType::VirtualGpu);
  check(VK_PHYSICAL_DEVICE_TYPE_CPU, PhysicalDeviceType::Cpu);
}

PF_TEST_CASE("device properties and limits values", "[gpu]") {
  const DeviceProperties empty{};
  CHECK(empty.api_version() == 0u);
  CHECK(empty.driver_version() == 0u);
  CHECK(empty.vendor_id() == 0u);
  CHECK(empty.device_id() == 0u);
  CHECK(empty.device_type() == PhysicalDeviceType::Other);
  CHECK(empty.device_name().empty());
  CHECK(empty.limits().max_storage_buffer_range() == 0u);
  CHECK(empty.limits().non_coherent_atom_size() == 1u);
  CHECK(empty.limits().max_push_constants_size() == 128u);

  const DeviceLimits limits{1u << 26u,
                            1u << 14u,
                            {65535u, 65535u, 65535u},
                            {1024u, 1024u, 64u},
                            1024u,
                            128u,
                            256u};
  const DeviceProperties value{VK_API_VERSION_1_3,
                               42u,
                               0x1002u,
                               0x73bfu,
                               PhysicalDeviceType::DiscreteGpu,
                               "Test GPU",
                               limits};
  CHECK(value.api_version() == VK_API_VERSION_1_3);
  CHECK(value.driver_version() == 42u);
  CHECK(value.vendor_id() == 0x1002u);
  CHECK(value.device_id() == 0x73bfu);
  CHECK(value.device_type() == PhysicalDeviceType::DiscreteGpu);
  CHECK(value.device_name() == "Test GPU");
  CHECK(value.limits().max_storage_buffer_range() == (1u << 26u));
  CHECK(value.limits().max_compute_shared_memory_size() == (1u << 14u));
  CHECK(value.limits().max_compute_work_group_count() ==
        std::array<std::uint32_t, 3>{65535u, 65535u, 65535u});
  CHECK(value.limits().max_compute_work_group_size() ==
        std::array<std::uint32_t, 3>{1024u, 1024u, 64u});
  CHECK(value.limits().max_compute_work_group_invocations() == 1024u);
  CHECK(value.limits().non_coherent_atom_size() == 128u);
  CHECK(value.limits().max_push_constants_size() == 256u);

  const auto native = synthetic_properties("Native GPU");
  const auto converted = pf::gpu::from_native(native);
  CHECK(converted.api_version() == VK_API_VERSION_1_3);
  CHECK(converted.driver_version() == 0x1234u);
  CHECK(converted.vendor_id() == 0xabcdu);
  CHECK(converted.device_id() == 0x5678u);
  CHECK(converted.device_type() == PhysicalDeviceType::DiscreteGpu);
  CHECK(converted.device_name() == "Native GPU");
  CHECK(converted.limits().max_storage_buffer_range() == (1u << 27u));
  CHECK(converted.limits().max_compute_shared_memory_size() == (1u << 15u));
  CHECK(converted.limits().max_compute_work_group_size()[2] == 64u);
  CHECK(converted.limits().max_compute_work_group_invocations() == 1024u);
  CHECK(converted.limits().non_coherent_atom_size() == 64u);
  CHECK(converted.limits().max_push_constants_size() == 256u);
}

PF_TEST_CASE("device features and extension values", "[gpu]") {
  const DeviceFeatures empty{};
  CHECK_FALSE(empty.shader_int64());
  CHECK_FALSE(empty.shader_float64());
  CHECK_FALSE(empty.timeline_semaphore());
  CHECK_FALSE(empty.buffer_device_address());

  const DeviceFeatures features{true, false, true, false};
  CHECK(features.shader_int64());
  CHECK_FALSE(features.shader_float64());
  CHECK(features.timeline_semaphore());
  CHECK_FALSE(features.buffer_device_address());

  const DeviceExtension empty_extension{};
  CHECK(empty_extension.name().empty());
  CHECK(empty_extension.spec_version() == 0u);

  const DeviceExtension value{"VK_KHR_timeline_semaphore", 2u};
  CHECK(value.name() == "VK_KHR_timeline_semaphore");
  CHECK(value.spec_version() == 2u);

  VkExtensionProperties native{};
  std::memcpy(native.extensionName, "VK_KHR_swapchain", 16);
  native.specVersion = 70u;
  const auto converted = pf::gpu::from_native(native);
  CHECK(converted.name() == "VK_KHR_swapchain");
  CHECK(converted.spec_version() == 70u);
}

PF_TEST_CASE("physical device properties and features query", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto physical = first_physical_device(*instance);
  if (!physical.has_value()) {
    SKIP("no vulkan device present");
  }

  const DeviceProperties properties{*physical};
  CHECK(physical->properties().device_name() == properties.device_name());
  CHECK(physical->properties().api_version() == properties.api_version());
  CHECK(physical->properties().limits().non_coherent_atom_size() ==
        properties.limits().non_coherent_atom_size());
  CHECK_FALSE(properties.device_name().empty());
  CHECK(properties.api_version() >= VK_API_VERSION_1_0);
  CHECK(properties.limits().max_storage_buffer_range() > 0u);
  CHECK(properties.limits().max_compute_work_group_invocations() > 0u);
  CHECK(properties.limits().non_coherent_atom_size() > 0u);

  const DeviceFeatures features{*physical};
  CHECK(features.timeline_semaphore());
}

PF_TEST_CASE("device extension enumeration", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto physical = first_physical_device(*instance);
  if (!physical.has_value()) {
    SKIP("no vulkan device present");
  }

  const std::uint32_t count = pf::gpu::count_device_extensions(*physical);
  std::vector<DeviceExtension> extensions(count > 0u ? count : 1u);
  const auto written = pf::gpu::device_extensions(*physical, extensions);
  CHECK(written <= extensions.size());
  for (std::uint32_t i = 0; i < written; ++i) {
    CHECK_FALSE(extensions[i].name().empty());
    CHECK(extensions[i].spec_version() > 0u);
  }

  std::vector<DeviceExtension> smaller(1u);
  const auto small_written = pf::gpu::device_extensions(*physical, smaller);
  CHECK(small_written == std::min<std::uint32_t>(count, 1u));
  if (count > 0u) {
    CHECK(smaller[0].name() == extensions[0].name());
    CHECK(smaller[0].spec_version() == extensions[0].spec_version());
  }
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("physical device queries require a device handle", "[gpu]") {
  REQUIRE_PF_REQUIRE_FAIL(DeviceProperties{pf::gpu::PhysicalDevice{}});
  REQUIRE_PF_REQUIRE_FAIL(DeviceFeatures{pf::gpu::PhysicalDevice{}});
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::count_device_extensions(pf::gpu::PhysicalDevice{}));
  std::vector<DeviceExtension> storage(1u);
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::device_extensions(pf::gpu::PhysicalDevice{}, storage));
}

PF_TEST_CASE("device properties and extensions require valid storage", "[gpu]") {
  std::array<char, DeviceProperties::max_name_size> long_name{};
  long_name.fill('x');
  const std::string_view too_long{long_name.data(), long_name.size()};

  REQUIRE_PF_REQUIRE_FAIL((DeviceProperties{
      0u, 0u, 0u, 0u, PhysicalDeviceType::Other, too_long, DeviceLimits{}}));
  REQUIRE_PF_REQUIRE_FAIL((DeviceExtension{too_long, 0u}));

  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;
  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto physical = first_physical_device(*instance);
  if (!physical.has_value()) {
    SKIP("no vulkan device present");
  }

  REQUIRE_PF_REQUIRE_FAIL(
      pf::gpu::device_extensions(*physical, std::span<DeviceExtension>{}));
}

#endif
