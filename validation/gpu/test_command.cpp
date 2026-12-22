#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::gpu::CommandDispatcher;
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
using pf::RequireFail;
#endif
using pf::gpu::CommandBufferUsageFlagBits;
using pf::gpu::CommandBufferUsageFlags;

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

static_assert(pf::gpu::from_native(VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT) ==
              CommandBufferUsageFlagBits::OneTimeSubmit);
static_assert(pf::gpu::from_native(VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT) ==
              CommandBufferUsageFlagBits::RenderPassContinue);
static_assert(pf::gpu::from_native(VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT) ==
              CommandBufferUsageFlagBits::SimultaneousUse);

static_assert(pf::gpu::to_native(CommandBufferUsageFlagBits::OneTimeSubmit) ==
              VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
static_assert(pf::gpu::to_native(CommandBufferUsageFlagBits::RenderPassContinue) ==
              VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT);
static_assert(pf::gpu::to_native(CommandBufferUsageFlagBits::SimultaneousUse) ==
              VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT);
static_assert(
    pf::gpu::to_native(CommandBufferUsageFlags(CommandBufferUsageFlagBits::None)) == 0u);
static_assert(pf::gpu::to_native(
                  CommandBufferUsageFlags(CommandBufferUsageFlagBits::OneTimeSubmit) |
                  CommandBufferUsageFlags(CommandBufferUsageFlagBits::SimultaneousUse)) ==
              (VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT |
               VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT));

PF_TEST_CASE("command buffer usage flag conversion", "[gpu]") {
  const auto check_bit = [](VkCommandBufferUsageFlagBits native_bit,
                            CommandBufferUsageFlagBits bit) {
    CHECK(pf::gpu::from_native(native_bit) == bit);
    CHECK(pf::gpu::to_native(bit) == native_bit);
  };

  check_bit(VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            CommandBufferUsageFlagBits::OneTimeSubmit);
  check_bit(VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT,
            CommandBufferUsageFlagBits::RenderPassContinue);
  check_bit(VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT,
            CommandBufferUsageFlagBits::SimultaneousUse);

  const auto flags = CommandBufferUsageFlags(CommandBufferUsageFlagBits::OneTimeSubmit) |
                     CommandBufferUsageFlags(CommandBufferUsageFlagBits::SimultaneousUse);
  const VkCommandBufferUsageFlags native_flags =
      VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT |
      VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;
  CHECK(pf::gpu::to_native(flags) == native_flags);
}

PF_TEST_CASE("command dispatchers record with default and explicit usage", "[gpu]") {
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
  const pf::gpu::PhysicalDevice physical = devices.front();

  const std::uint32_t family_count = pf::gpu::count_queue_families(physical);
  std::vector<pf::gpu::QueueFamilyProperties> families(family_count);
  REQUIRE(pf::gpu::queue_families(physical, families) == family_count);

  const auto family = pf::gpu::compute_queue_family(families);
  if (!family.has_value()) {
    SKIP("no compute-capable queue family");
  }

  const pf::gpu::LogicalDevice device{physical, *family};
  const pf::gpu::DeviceQueue queue{device, *family};
  CommandDispatcher<2> commands{device, queue};
  REQUIRE_FALSE(commands.is_null());
  CHECK(commands.queue() == &queue);
  CHECK(commands.native_handle() != VK_NULL_HANDLE);
  REQUIRE(commands.command_buffers().size() == 2);
  CHECK(commands.command_buffers()[0] != VK_NULL_HANDLE);
  CHECK(commands.command_buffers()[1] != VK_NULL_HANDLE);

  CHECK_NOTHROW(commands.record([](VkCommandBuffer) {}));

  commands.reset();
  std::size_t recorded_index = 99u;
  const auto returned = commands.record(
      [&](VkCommandBuffer, std::size_t& index) {
        recorded_index = index;
        return index + 1u;
      },
      1,
      CommandBufferUsageFlags(CommandBufferUsageFlagBits::SimultaneousUse));
  CHECK(recorded_index == 1u);
  CHECK(returned == 2u);

  commands.reset();
  CHECK_NOTHROW(
      commands.record([](VkCommandBuffer) {},
                      0,
                      CommandBufferUsageFlags(CommandBufferUsageFlagBits::None)));

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  commands.reset();
  const auto invalid_combo =
      CommandBufferUsageFlags(CommandBufferUsageFlagBits::OneTimeSubmit) |
      CommandBufferUsageFlags(CommandBufferUsageFlagBits::SimultaneousUse);
  REQUIRE_PF_REQUIRE_FAIL(commands.record([](VkCommandBuffer) {}, 0, invalid_combo));
  REQUIRE_PF_REQUIRE_FAIL(commands.record(
      [](VkCommandBuffer) {},
      0,
      CommandBufferUsageFlags(CommandBufferUsageFlagBits::RenderPassContinue)));
  REQUIRE_PF_REQUIRE_FAIL(commands.record([](VkCommandBuffer) {}, 2));
#endif
  commands.reset();
  CHECK_NOTHROW(commands.record([](VkCommandBuffer) {}));

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  CommandDispatcher<2> moved{std::move(commands)};
  CHECK(moved.queue() == &queue);
  REQUIRE_PF_REQUIRE_FAIL(commands.record([](VkCommandBuffer) {}));
  REQUIRE_PF_REQUIRE_FAIL(commands.reset());
  moved.reset();
  CHECK_NOTHROW(moved.record([](VkCommandBuffer) {}));
#endif
}

PF_TEST_CASE("submit issues signal tickets for completed command buffers", "[gpu]") {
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
  const pf::gpu::PhysicalDevice physical = devices.front();

  const std::uint32_t family_count = pf::gpu::count_queue_families(physical);
  std::vector<pf::gpu::QueueFamilyProperties> families(family_count);
  REQUIRE(pf::gpu::queue_families(physical, families) == family_count);

  const auto family = pf::gpu::compute_queue_family(families);
  if (!family.has_value()) {
    SKIP("no compute-capable queue family");
  }

  const pf::gpu::LogicalDevice device{physical, *family};
  pf::gpu::DeviceQueue queue{device, *family};
  std::array<pf::gpu::TimelineSemaphore, 2> signals{pf::gpu::TimelineSemaphore{device},
                                                    pf::gpu::TimelineSemaphore{device}};
  const std::span<const pf::gpu::TimelineSemaphore, 2> signal_span{signals};
  const std::span<const pf::gpu::TimelineSemaphore, 1> one_signal{&signals[0], 1};

  CommandDispatcher<1> single{device, queue};
  CHECK_NOTHROW(single.record([](VkCommandBuffer) {}));

  const auto tickets = single.submit(signal_span);
  REQUIRE(tickets.size() == 2);
  CHECK(tickets[0] == 1u);
  CHECK(tickets[1] == 1u);
  CHECK_NOTHROW(signals[0].wait(tickets[0]));
  CHECK_NOTHROW(signals[1].wait(tickets[1]));
  CHECK(signals[0].counter_value() >= tickets[0]);
  CHECK(signals[1].counter_value() >= tickets[1]);

  single.reset();
  CHECK_NOTHROW(single.record([](VkCommandBuffer) {}));
  const auto single_ticket = single.submit(0, one_signal);
  CHECK(single_ticket[0] == 2u);
  CHECK_NOTHROW(signals[0].wait(single_ticket[0]));

  CommandDispatcher<2> pair{device, queue};
  CHECK_NOTHROW(pair.record([](VkCommandBuffer) {}, 0));
  CHECK_NOTHROW(pair.record([](VkCommandBuffer) {}, 1));

  const auto next_tickets = pair.submit(one_signal);
  CHECK(next_tickets[0] == 3u);
  CHECK_NOTHROW(signals[0].wait(next_tickets[0]));

  pair.reset();
  CHECK_NOTHROW(pair.record([](VkCommandBuffer) {}, 0));
  CHECK_NOTHROW(pair.record([](VkCommandBuffer) {}, 1));
  const auto pair_tickets = pair.submit(signal_span);
  CHECK(pair_tickets[0] == 4u);
  CHECK(pair_tickets[1] == 2u);
  CHECK_NOTHROW(signals[0].wait(pair_tickets[0]));
  CHECK_NOTHROW(signals[1].wait(pair_tickets[1]));

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_PF_REQUIRE_FAIL(pair.submit(2, one_signal));
  CommandDispatcher<2> moved{std::move(pair)};
  CHECK(moved.queue() == &queue);
  REQUIRE_PF_REQUIRE_FAIL(pair.submit(one_signal));

  pf::gpu::TimelineSemaphore moved_signal{std::move(signals[0])};
  REQUIRE_PF_REQUIRE_FAIL(single.submit(one_signal));

  queue = pf::gpu::DeviceQueue{};
  REQUIRE(single.queue()->is_null());
  REQUIRE_PF_REQUIRE_FAIL(
      single.submit(std::span<const pf::gpu::TimelineSemaphore, 1>{&signals[1], 1}));
  (void) moved_signal;
#endif
}
