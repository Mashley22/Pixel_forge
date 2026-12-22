#include <optional>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::RequireFail;
using pf::gpu::TimelineSemaphore;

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

struct DeviceWithPhysical {
  pf::gpu::PhysicalDevice physical;
  std::uint32_t family{0};
  pf::gpu::LogicalDevice device;
};

std::optional<DeviceWithPhysical>
make_logical_device(const pf::gpu::Instance& instance) {
  const std::uint32_t count = instance.count_physical_devices();
  if (count == 0) {
    return std::nullopt;
  }
  std::vector<pf::gpu::PhysicalDevice> devices(count);
  if (instance.physical_devices(devices) < 1u) {
    return std::nullopt;
  }
  const pf::gpu::PhysicalDevice physical = devices.front();

  const std::uint32_t family_count = pf::gpu::count_queue_families(physical);
  std::vector<pf::gpu::QueueFamilyProperties> families(family_count);
  const auto written = pf::gpu::queue_families(physical, families);
  if (written < 1u) {
    return std::nullopt;
  }
  const auto family = pf::gpu::compute_queue_family(families);
  if (!family.has_value()) {
    return std::nullopt;
  }
  return DeviceWithPhysical{physical, *family, pf::gpu::LogicalDevice{physical, *family}};
}

} // namespace

PF_TEST_CASE("timeline semaphore host signal and wait", "[gpu]") {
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

  TimelineSemaphore signal{result->device};
  CHECK(!signal.is_null());
  CHECK(signal.native_handle() != VK_NULL_HANDLE);
  CHECK(signal.counter_value() == 0);

  signal.signal(5);
  CHECK(signal.counter_value() == 5);
  signal.wait(5);
  signal.wait(4);

  signal.signal(8);
  signal.wait(8);
  CHECK(signal.counter_value() == 8);
}

PF_TEST_CASE("timeline semaphore issues strictly increasing values", "[gpu]") {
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

  TimelineSemaphore signal{result->device};
  CHECK(signal.issue() == 1);
  CHECK(signal.issue() == 2);
  CHECK(signal.issue() == 3);

  const TimelineSemaphore::ticket_t value = signal.issue();
  signal.signal(value);
  CHECK(signal.counter_value() == value);
  signal.wait(value);
}

PF_TEST_CASE("timeline semaphore move", "[gpu]") {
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

  TimelineSemaphore source{result->device};
  const std::uint64_t value = source.issue();
  source.signal(value);

  TimelineSemaphore moved{std::move(source)};
  CHECK(source.is_null());
  CHECK(!moved.is_null());
  moved.wait(value);
  CHECK(moved.counter_value() == value);
  CHECK(moved.issue() == value + 1);

  TimelineSemaphore assigned{result->device};
  assigned = std::move(moved);
  CHECK(moved.is_null());
  CHECK(!assigned.is_null());
  CHECK(assigned.counter_value() == value);
  CHECK(assigned.issue() == value + 2);
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("timeline semaphores require valid arguments", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  pf::gpu::LogicalDevice moved_away{std::move(result->device)};
  REQUIRE_PF_REQUIRE_FAIL(TimelineSemaphore{result->device});

  TimelineSemaphore signal{moved_away};
  TimelineSemaphore moved{std::move(signal)};
  REQUIRE_PF_REQUIRE_FAIL(signal.signal(1));
  REQUIRE_PF_REQUIRE_FAIL(signal.wait(1));
  REQUIRE_PF_REQUIRE_FAIL(signal.counter_value());
  REQUIRE_PF_REQUIRE_FAIL(signal.issue());
}

#endif
