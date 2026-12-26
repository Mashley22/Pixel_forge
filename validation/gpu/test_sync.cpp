#include <optional>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;
import PixelForge.gpu_test_helpers;

using pf::RequireFail;
using pf::gpu::TimelineSemaphore;
using pf::gpu_test_helpers::loader_available;
using pf::gpu_test_helpers::make_instance;
using pf::gpu_test_helpers::make_logical_device;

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
