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

using pf::gpu::CommandBuffers;
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
using pf::RequireFail;
#endif
using pf::gpu::CommandBufferUsageFlagBits;
using pf::gpu::CommandBufferUsageFlags;
using pf::gpu::CommandPool;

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

PF_TEST_CASE("command buffers record with default and explicit usage", "[gpu]") {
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
  CommandPool pool{device, queue};
  CHECK(pool.queue() == &queue);
  CommandBuffers<2> commands{pool};
  REQUIRE(commands.native_handle().size() == 2);
  CHECK_FALSE(commands.is_null());

  CHECK_NOTHROW(commands.record([](CommandBuffers<2>&) {}));

  pool.reset();
  std::size_t recorded_index = 0;
  const auto returned = commands.record(
      [&](CommandBuffers<2>&, std::size_t& index) {
        recorded_index = index;
        return index + 1u;
      },
      1,
      CommandBufferUsageFlags(CommandBufferUsageFlagBits::SimultaneousUse));
  CHECK(recorded_index == 1u);
  CHECK(returned == 2u);

  pool.reset();
  CHECK_NOTHROW(
      commands.record([](CommandBuffers<2>&) {},
                      0,
                      CommandBufferUsageFlags(CommandBufferUsageFlagBits::None)));

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  pool.reset();
  const auto invalid_combo =
      CommandBufferUsageFlags(CommandBufferUsageFlagBits::OneTimeSubmit) |
      CommandBufferUsageFlags(CommandBufferUsageFlagBits::SimultaneousUse);
  REQUIRE_PF_REQUIRE_FAIL(commands.record([](CommandBuffers<2>&) {}, 0, invalid_combo));
  REQUIRE_PF_REQUIRE_FAIL(commands.record(
      [](CommandBuffers<2>&) {},
      0,
      CommandBufferUsageFlags(CommandBufferUsageFlagBits::RenderPassContinue)));
#endif
  CHECK_NOTHROW(commands.record([](CommandBuffers<2>&) {}));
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
  const pf::gpu::DeviceQueue queue{device, *family};
  CommandPool pool{device, queue};
  std::array<pf::gpu::TimelineSemaphore, 2> signals{pf::gpu::TimelineSemaphore{device},
                                                    pf::gpu::TimelineSemaphore{device}};
  const std::span<const pf::gpu::TimelineSemaphore, 2> signal_span{signals};

  CommandBuffers<1> single{pool};
  CHECK_NOTHROW(single.record([](CommandBuffers<1>&) {}));

  const auto tickets = pf::gpu::submit(queue, single, signal_span);
  REQUIRE(tickets.size() == 2);
  CHECK(tickets[0] == 1u);
  CHECK(tickets[1] == 1u);
  CHECK_NOTHROW(signals[0].wait(tickets[0]));
  CHECK_NOTHROW(signals[1].wait(tickets[1]));
  CHECK(signals[0].counter_value() >= tickets[0]);
  CHECK(signals[1].counter_value() >= tickets[1]);

  pool.reset();
  CommandBuffers<2> pair{pool};
  CHECK_NOTHROW(pair.record([](CommandBuffers<2>&) {}, 0));
  CHECK_NOTHROW(pair.record([](CommandBuffers<2>&) {}, 1));

  const auto next_tickets = pf::gpu::submit(queue, pair, signal_span);
  CHECK(next_tickets[0] == 2u);
  CHECK(next_tickets[1] == 2u);
  CHECK_NOTHROW(signals[0].wait(next_tickets[0]));
  CHECK_NOTHROW(signals[1].wait(next_tickets[1]));

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  const pf::gpu::DeviceQueue null_queue;
  CommandBuffers<1> null_buffers;
  const std::span<const pf::gpu::TimelineSemaphore, 1> one_signal{&signals[0], 1};
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::submit(null_queue, single, one_signal));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::submit(queue, null_buffers, one_signal));

  pf::gpu::TimelineSemaphore moved_signal{std::move(signals[0])};
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::submit(queue, single, one_signal));
  (void) moved_signal;
#endif
}
