#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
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

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("instance requires an initialized loader", "[gpu]") {
  REQUIRE_FALSE(pf::gpu::is_initialized());
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::Instance{"PixelForge_tests"});
}

#endif

static_assert(pf::gpu::PhysicalDevice{}.is_null());
static_assert(!std::is_constructible_v<pf::gpu::CommandDispatcher<>,
                                       const pf::gpu::LogicalDevice&,
                                       pf::gpu::DeviceQueue>);
static_assert(!std::is_constructible_v<pf::gpu::CommandDispatcher<>,
                                       const pf::gpu::LogicalDevice&,
                                       const pf::gpu::DeviceQueue>);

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

PF_TEST_CASE("queue request defaults to one queue", "[gpu]") {
  const pf::gpu::QueueRequest request{3};
  CHECK(request.family == 3u);
  CHECK(request.count == 1u);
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
  const pf::gpu::DeviceQueue queue{logical, *family};
  REQUIRE_FALSE(queue.is_null());
  CHECK(queue.native_handle() != VK_NULL_HANDLE);
  CHECK(queue.family() == *family);
  CHECK(queue.flags() == families[*family].queue_flags());
  CHECK((queue.flags() & QueueFlags(QueueFlagBits::Compute)).val() != 0);

  pf::gpu::LogicalDevice moved{std::move(logical)};
  REQUIRE(moved.native_handle() != VK_NULL_HANDLE);
  REQUIRE_FALSE(moved.is_null());
  REQUIRE_FALSE(pf::gpu::DeviceQueue{moved, *family}.is_null());
  REQUIRE(logical.native_handle() == VK_NULL_HANDLE);
  REQUIRE(logical.is_null());

  logical = std::move(moved);
  REQUIRE(logical.native_handle() != VK_NULL_HANDLE);
  REQUIRE_FALSE(logical.is_null());
  REQUIRE_FALSE(pf::gpu::DeviceQueue{logical, *family}.is_null());
  REQUIRE(moved.native_handle() == VK_NULL_HANDLE);
  REQUIRE(moved.is_null());
}

PF_TEST_CASE("logical device creates queues via queue requests", "[gpu]") {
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
  REQUIRE(instance->physical_devices(devices) >= 1u);
  const pf::gpu::PhysicalDevice physical = devices.front();

  const std::uint32_t family_count = pf::gpu::count_queue_families(physical);
  std::vector<pf::gpu::QueueFamilyProperties> families(family_count);
  REQUIRE(pf::gpu::queue_families(physical, families) == family_count);

  std::vector<pf::gpu::QueueRequest> requests;
  for (std::uint32_t i = 0; i < family_count && requests.size() < 2; ++i) {
    const auto is_protected =
        (families[i].queue_flags() & QueueFlags(QueueFlagBits::Protected)).val() != 0;
    if (families[i].queue_count() == 0 || is_protected) {
      continue;
    }
    requests.push_back({i, families[i].queue_count() >= 2 ? 2u : 1u});
  }
  if (requests.empty()) {
    SKIP("no non-protected queue family available");
  }

  pf::gpu::LogicalDevice logical{physical, requests};
  REQUIRE_FALSE(logical.is_null());
  for (const auto& request : requests) {
    for (std::uint32_t index = 0; index < request.count; ++index) {
      CHECK_FALSE(pf::gpu::DeviceQueue{logical, request.family, index}.is_null());
    }
  }
}

PF_TEST_CASE("logical device throws on duplicate or excessive queue requests", "[gpu]") {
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
  REQUIRE(instance->physical_devices(devices) >= 1u);
  const pf::gpu::PhysicalDevice physical = devices.front();

  const std::vector<pf::gpu::QueueRequest> duplicates{{0u, 1u}, {0u, 1u}};
  REQUIRE_THROWS_AS((pf::gpu::LogicalDevice{physical, duplicates}),
                    pf::gpu::QueueRequestError);

  const std::vector<pf::gpu::QueueRequest> too_many_queues{{0u, 1000u}};
  REQUIRE_THROWS_AS((pf::gpu::LogicalDevice{physical, too_many_queues}),
                    pf::gpu::QueueRequestError);

  const std::vector<pf::gpu::QueueRequest> too_many_families(
      33, pf::gpu::QueueRequest{0u, 1u});
  REQUIRE_THROWS_AS((pf::gpu::LogicalDevice{physical, too_many_families}),
                    pf::gpu::QueueRequestError);
}

PF_TEST_CASE("command dispatcher creation and move", "[gpu]") {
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
  REQUIRE(instance->physical_devices(devices) >= 1u);
  const pf::gpu::PhysicalDevice physical = devices.front();

  const std::uint32_t family_count = pf::gpu::count_queue_families(physical);
  std::vector<pf::gpu::QueueFamilyProperties> families(family_count);
  REQUIRE(pf::gpu::queue_families(physical, families) == family_count);

  auto family = pf::gpu::compute_queue_family(families);
  if (!family.has_value()) {
    SKIP("no compute-capable queue family");
  }

  pf::gpu::LogicalDevice logical{physical, *family};
  const pf::gpu::DeviceQueue queue{logical, *family};
  REQUIRE_FALSE(queue.is_null());
  CHECK(queue.family() == *family);

  pf::gpu::CommandDispatcher dispatcher{logical, queue};
  REQUIRE(dispatcher.native_handle() != VK_NULL_HANDLE);
  REQUIRE_FALSE(dispatcher.is_null());
  CHECK(dispatcher.queue() == &queue);

  dispatcher.reset();

  pf::gpu::CommandDispatcher moved{std::move(dispatcher)};
  REQUIRE(moved.native_handle() != VK_NULL_HANDLE);
  CHECK(moved.queue() == &queue);
  CHECK(dispatcher.is_null());
  CHECK(dispatcher.queue() == nullptr);

  moved.reset();

  dispatcher = std::move(moved);
  REQUIRE_FALSE(dispatcher.is_null());
  CHECK(dispatcher.queue() == &queue);
  CHECK(moved.is_null());
  CHECK(moved.queue() == nullptr);
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("logical device requires a physical device", "[gpu]") {
  REQUIRE_PF_REQUIRE_FAIL((pf::gpu::LogicalDevice{pf::gpu::PhysicalDevice{}, 0}));
}

PF_TEST_CASE("logical device rejects invalid queue requests", "[gpu]") {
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
  REQUIRE(instance->physical_devices(devices) >= 1u);
  const pf::gpu::PhysicalDevice physical = devices.front();

  REQUIRE_PF_REQUIRE_FAIL(
      (pf::gpu::LogicalDevice{physical, std::span<const pf::gpu::QueueRequest>{}}));

  const std::vector<pf::gpu::QueueRequest> out_of_range{{1000u, 1u}};
  REQUIRE_PF_REQUIRE_FAIL((pf::gpu::LogicalDevice{physical, out_of_range}));

  const std::vector<pf::gpu::QueueRequest> zero_count{{0u, 0u}};
  REQUIRE_PF_REQUIRE_FAIL((pf::gpu::LogicalDevice{physical, zero_count}));
}

PF_TEST_CASE("command dispatcher requires a logical device", "[gpu]") {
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
  REQUIRE(instance->physical_devices(devices) >= 1u);
  const pf::gpu::PhysicalDevice physical = devices.front();

  const std::uint32_t family_count = pf::gpu::count_queue_families(physical);
  std::vector<pf::gpu::QueueFamilyProperties> families(family_count);
  REQUIRE(pf::gpu::queue_families(physical, families) == family_count);

  auto family = pf::gpu::compute_queue_family(families);
  if (!family.has_value()) {
    SKIP("no compute-capable queue family");
  }

  pf::gpu::LogicalDevice logical{physical, *family};
  pf::gpu::LogicalDevice owner{std::move(logical)};
  const pf::gpu::DeviceQueue valid_queue{owner, *family};
  REQUIRE_PF_REQUIRE_FAIL((pf::gpu::CommandDispatcher{logical, valid_queue}));
  REQUIRE_PF_REQUIRE_FAIL((pf::gpu::DeviceQueue{owner, family_count + 100u}));
  REQUIRE_PF_REQUIRE_FAIL(
      (pf::gpu::DeviceQueue{owner, *family, families[*family].queue_count()}));

  const pf::gpu::DeviceQueue out_of_range_queue{valid_queue.native_handle(),
                                                family_count + 100u};
  REQUIRE_PF_REQUIRE_FAIL((pf::gpu::CommandDispatcher{owner, out_of_range_queue}));
  const pf::gpu::DeviceQueue null_queue{};
  REQUIRE_PF_REQUIRE_FAIL((pf::gpu::CommandDispatcher{owner, null_queue}));

  pf::gpu::CommandDispatcher dispatcher{owner, valid_queue};
  pf::gpu::CommandDispatcher moved{std::move(dispatcher)};
  REQUIRE_PF_REQUIRE_FAIL(dispatcher.reset());
}
#endif
