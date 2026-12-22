#include <cstdint>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::RequireFail;
using pf::gpu::QueueFlagBits;
using pf::gpu::QueueFlags;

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

PF_TEST_CASE("queue family enumeration", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const std::uint32_t device_count = instance->count_physical_devices();
  if (device_count == 0) {
    SKIP("no vulkan device present");
  }

  std::vector<pf::gpu::PhysicalDevice> devices(device_count);
  const auto n = instance->physical_devices(devices);
  REQUIRE(n >= 1u);

  const pf::gpu::PhysicalDevice device = devices[0];
  const std::uint32_t count = pf::gpu::count_queue_families(device);
  REQUIRE(count >= 1u);

  std::vector<pf::gpu::QueueFamilyProperties> families(count);
  CHECK(pf::gpu::queue_families(device, families) == count);
  for (std::uint32_t i = 0; i < count; ++i) {
    CHECK(families[i].queue_count() >= 1u);
  }

  std::vector<pf::gpu::QueueFamilyProperties> larger(count + 2u);
  CHECK(pf::gpu::queue_families(device, larger) == count);

  std::vector<pf::gpu::QueueFamilyProperties> smaller(1u);
  CHECK(pf::gpu::queue_families(device, smaller) == 1u);
  CHECK(smaller[0].queue_count() >= 1u);
}

constexpr bool
compute_family_is_constexpr() {
  const pf::gpu::QueueFamilyProperties graphics{QueueFlags(QueueFlagBits::Graphics), 1};
  const pf::gpu::QueueFamilyProperties compute{QueueFlags(QueueFlagBits::Compute), 1};
  const pf::gpu::QueueFamilyProperties families[] = {graphics, compute};
  return pf::gpu::compute_queue_family(families) == 1u;
}

static_assert(compute_family_is_constexpr());
static_assert(pf::gpu::DeviceQueue{}.flags() == QueueFlagBits::None);

PF_TEST_CASE("queue flag bits conversion", "[gpu]") {
  const auto check_bit = [](VkQueueFlagBits native_bit, QueueFlagBits bit) {
    CHECK(pf::gpu::from_native(native_bit) == bit);
    CHECK(pf::gpu::to_native(bit) == native_bit);
  };

  check_bit(VK_QUEUE_GRAPHICS_BIT, QueueFlagBits::Graphics);
  check_bit(VK_QUEUE_COMPUTE_BIT, QueueFlagBits::Compute);
  check_bit(VK_QUEUE_TRANSFER_BIT, QueueFlagBits::Transfer);
  check_bit(VK_QUEUE_SPARSE_BINDING_BIT, QueueFlagBits::SparseBinding);
  check_bit(VK_QUEUE_PROTECTED_BIT, QueueFlagBits::Protected);
  check_bit(VK_QUEUE_VIDEO_DECODE_BIT_KHR, QueueFlagBits::VideoDecode);
  check_bit(VK_QUEUE_VIDEO_ENCODE_BIT_KHR, QueueFlagBits::VideoEncode);
  check_bit(VK_QUEUE_OPTICAL_FLOW_BIT_NV, QueueFlagBits::OpticalFlow);
  check_bit(VK_QUEUE_DATA_GRAPH_BIT_ARM, QueueFlagBits::DataGraph);

  const auto flags =
      QueueFlags(QueueFlagBits::Compute) | QueueFlags(QueueFlagBits::Transfer);
  const VkQueueFlags native_flags = VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
  CHECK(pf::gpu::from_native(native_flags) == flags);
  CHECK(pf::gpu::to_native(flags) == native_flags);
}

PF_TEST_CASE("queue family properties", "[gpu]") {
  const pf::gpu::QueueFamilyProperties defaults;
  CHECK(defaults.queue_flags() == QueueFlagBits::None);
  CHECK(defaults.queue_count() == 0);

  const auto flags =
      QueueFlags(QueueFlagBits::Compute) | QueueFlags(QueueFlagBits::Graphics);
  const pf::gpu::QueueFamilyProperties properties{flags, 3};
  CHECK((properties.queue_flags() & QueueFlags(QueueFlagBits::Compute)).val() != 0);
  CHECK((properties.queue_flags() & QueueFlags(QueueFlagBits::Graphics)).val() != 0);
  CHECK(properties.queue_count() == 3);

  const pf::gpu::DeviceQueue empty;
  CHECK(empty.is_null());
  CHECK(empty.native_handle() == VK_NULL_HANDLE);
  CHECK(empty.family() == 0u);
  CHECK(empty.flags() == QueueFlagBits::None);

  const pf::gpu::DeviceQueue raw{VK_NULL_HANDLE, 2, QueueFlags(QueueFlagBits::Compute)};
  CHECK(raw.family() == 2u);
  CHECK(raw.flags() == QueueFlags(QueueFlagBits::Compute));

  const pf::gpu::DeviceQueue raw_default_flags{VK_NULL_HANDLE, 2};
  CHECK(raw_default_flags.flags() == QueueFlagBits::None);
}

PF_TEST_CASE("compute queue family selection", "[gpu]") {
  CHECK(!pf::gpu::compute_queue_family({}).has_value());

  const pf::gpu::QueueFamilyProperties graphics_only{QueueFlags(QueueFlagBits::Graphics),
                                                     1};
  const pf::gpu::QueueFamilyProperties no_compute[] = {graphics_only};
  CHECK(!pf::gpu::compute_queue_family(no_compute).has_value());

  const pf::gpu::QueueFamilyProperties graphics{QueueFlags(QueueFlagBits::Graphics), 1};
  const pf::gpu::QueueFamilyProperties compute{QueueFlags(QueueFlagBits::Compute), 1};
  const pf::gpu::QueueFamilyProperties mixed[] = {graphics, compute, compute};
  const auto selected = pf::gpu::compute_queue_family(mixed);
  REQUIRE(selected.has_value());
  CHECK(*selected == 1u);

  const pf::gpu::QueueFamilyProperties compute_and_graphics{
      QueueFlags(QueueFlagBits::Compute) | QueueFlags(QueueFlagBits::Graphics), 1};
  const pf::gpu::QueueFamilyProperties compute_first[] = {compute_and_graphics};
  const auto first = pf::gpu::compute_queue_family(compute_first);
  REQUIRE(first.has_value());
  CHECK(*first == 0u);
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("queue families require a physical device handle", "[gpu]") {
  std::vector<pf::gpu::QueueFamilyProperties> storage(1);
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::queue_families(pf::gpu::PhysicalDevice{}, storage));
}

PF_TEST_CASE("queue families require storage", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const std::uint32_t device_count = instance->count_physical_devices();
  if (device_count == 0) {
    SKIP("no vulkan device present");
  }

  std::vector<pf::gpu::PhysicalDevice> devices(device_count);
  REQUIRE(instance->physical_devices(devices) >= 1u);

  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::queue_families(
      devices.front(), std::span<pf::gpu::QueueFamilyProperties>{}));
}

#endif
