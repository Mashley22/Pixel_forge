module;

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <type_traits>
#include <utility>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:command;

import PixelForge.core;
import :instance;
import :device;
import :sync;

export namespace pf::gpu {

/**
 *@brief How a command buffer will be submitted, mirroring VkCommandBufferUsageFlagBits
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit VkCommandBufferUsageFlags
enum class CommandBufferUsageFlagBits : std::uint32_t {
  None = 0,
  OneTimeSubmit = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
  RenderPassContinue = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT,
  SimultaneousUse = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT,
};

// NOLINTNEXTLINE(readability-identifier-naming)
using CommandBufferUsageFlags = pf::Flag<CommandBufferUsageFlagBits>;

/**
 *@brief Convert a native Vulkan command-buffer usage bit into CommandBufferUsageFlagBits
 */
[[nodiscard]] constexpr CommandBufferUsageFlagBits
from_native(VkCommandBufferUsageFlagBits bit) PF_NOEXCEPT {
  return static_cast<CommandBufferUsageFlagBits>(bit);
}

/**
 *@brief Convert a CommandBufferUsageFlagBits bit into its native Vulkan value
 */
[[nodiscard]] constexpr VkCommandBufferUsageFlagBits
to_native(CommandBufferUsageFlagBits bit) PF_NOEXCEPT {
  return static_cast<VkCommandBufferUsageFlagBits>(bit);
}

/**
 *@brief Convert CommandBufferUsageFlags into a native Vulkan bit pattern
 *
 * No from_native counterpart exists for the whole flag set: VkQueueFlags and
 * VkCommandBufferUsageFlags are both uint32_t, so the overloads would collide;
 * convert through CommandBufferUsageFlagBits instead.
 */
[[nodiscard]] constexpr VkCommandBufferUsageFlags
to_native(CommandBufferUsageFlags flags) PF_NOEXCEPT {
  return to_native(static_cast<CommandBufferUsageFlagBits>(flags.val()));
}

/**
 *@brief Non-owning handle to a device queue and the family it belongs to
 *
 * Family flags are fixed at construction: queues built from a logical device
 * capture the family's QueueFlags, raw-handle queues take them as an
 * argument. There is no way to change them afterwards.
 */
class DeviceQueue {
public:
  constexpr DeviceQueue() PF_NOEXCEPT = default;

  constexpr DeviceQueue(VkQueue handle,
                        std::uint32_t queue_family,
                        QueueFlags flags = QueueFlags(QueueFlagBits::None)) PF_NOEXCEPT
    : m_handle(handle),
      m_queue_family(queue_family),
      m_flags(flags) {}

  /**
   *@brief Queue at the given index of a family enabled at device creation
   *
   * The returned queue remembers @p family and the family's QueueFlags.
   *
   *@param family queue family index enabled at device creation
   *@param index queue index within that family
   *@pre this device is not null, @p family indexes one of the physical
   * device's queue families, and @p family/@p index were enabled at creation
   */
  DeviceQueue(const LogicalDevice& device, std::uint32_t family, std::uint32_t index = 0)
    : m_queue_family(family) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");

    std::array<QueueFamilyProperties, QueueFamilyProperties::max_count> families{};
    const auto family_count = queue_families(device.physical(), families);
    PF_REQUIRE(family < family_count && family < families.size(),
               "queue family index is out of range");
    PF_REQUIRE(index < families[family].queue_count(), "queue index is out of range");
    m_flags = families[family].queue_flags();

    VkQueue handle = VK_NULL_HANDLE;
    vkGetDeviceQueue(device.native_handle(), family, index, &handle);
    if (handle == VK_NULL_HANDLE) {
      throw VulkanError{VK_ERROR_UNKNOWN, "queue handle is null"};
    }
    m_handle = handle;
  }

  [[nodiscard]] constexpr VkQueue
  native_handle() const PF_NOEXCEPT {
    return m_handle;
  }

  /**
   *@brief Queue family this queue belongs to
   *
   * A null (default-constructed) queue reports family zero.
   */
  [[nodiscard]] constexpr std::uint32_t
  family() const PF_NOEXCEPT {
    return m_queue_family;
  }

  /**
   *@brief Read-only flags of the family this queue belongs to
   *
   * A raw-handle queue without explicit flags reports QueueFlagBits::None.
   */
  [[nodiscard]] constexpr QueueFlags
  flags() const PF_NOEXCEPT {
    return m_flags;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_handle == VK_NULL_HANDLE;
  }

private:
  VkQueue m_handle{VK_NULL_HANDLE};
  std::uint32_t m_queue_family{0};
  QueueFlags m_flags{QueueFlagBits::None};
};

/**
 *@brief Owning handle to a Vulkan command pool and its primary command buffers
 *
 * Creates a pool for @p queue's family with no flags and allocates N primary
 * command buffers from it: buffers are reclaimed with reset(), matching the
 * arena-reset-per-frame decision. The owner is singular and the handle may be
 * moved; destruction destroys the pool and must not overlap device execution
 * that still uses its command buffers. The dispatcher must not outlive the
 * logical device it was created on, nor the DeviceQueue object it was created
 * from.
 */
template <std::size_t N = 1>
class CommandDispatcher {
  static_assert(N > 0 && N <= std::numeric_limits<std::uint32_t>::max());

public:
  /**
   *@brief Create a dispatcher for the family of @p queue on @p device
   *
   * The dispatcher remembers @p queue and must not outlive it.
   *
   *@pre @p device is not null, @p queue was obtained from @p device, and
   * @p queue's family indexes one of the physical device's queue families
   *@param device logical device to create the pool on
   *@param queue queue whose family the pool records command buffers for
   */
  explicit CommandDispatcher(const LogicalDevice& device,
                             PF_LIFETIMEBOUND const DeviceQueue& queue)
    : m_device(device.native_handle()), m_queue(&queue) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!queue.is_null(), "queue handle is null");
    PF_REQUIRE(queue.family() < count_queue_families(device.physical()),
               "queue family index is out of range");

    VkCommandPoolCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    create_info.queueFamilyIndex = queue.family();

    VkCommandPool pool = VK_NULL_HANDLE;
    throw_on_failure(vkCreateCommandPool(m_device, &create_info, nullptr, &pool));

    VkCommandBufferAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate_info.commandPool = pool;
    allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate_info.commandBufferCount = N;

    std::array<VkCommandBuffer, N> buffers{VK_NULL_HANDLE};
    const VkResult result =
        vkAllocateCommandBuffers(m_device, &allocate_info, buffers.data());
    if (result != VK_SUCCESS) {
      vkDestroyCommandPool(m_device, pool, nullptr);
      throw_on_failure(result);
    }
    m_pool = pool;
    m_buffers = buffers;
  }

  CommandDispatcher(const LogicalDevice&, DeviceQueue&&) PF_NOEXCEPT = delete;
  CommandDispatcher(const LogicalDevice&, const DeviceQueue&&) PF_NOEXCEPT = delete;

  ~CommandDispatcher() PF_NOEXCEPT {
    if (m_pool != VK_NULL_HANDLE) {
      vkDestroyCommandPool(m_device, m_pool, nullptr);
    }
  }

  CommandDispatcher(const CommandDispatcher&) PF_NOEXCEPT = delete;
  CommandDispatcher&
  operator=(const CommandDispatcher&) PF_NOEXCEPT = delete;

  CommandDispatcher(CommandDispatcher&& other) PF_NOEXCEPT : m_device(other.m_device),
                                                             m_pool(other.m_pool),
                                                             m_queue(other.m_queue),
                                                             m_buffers(other.m_buffers) {
    other.m_pool = VK_NULL_HANDLE;
    other.m_queue = nullptr;
    other.m_buffers.fill(VK_NULL_HANDLE);
  }

  CommandDispatcher&
  operator=(CommandDispatcher&& other) PF_NOEXCEPT {
    if (this != &other) {
      if (m_pool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(m_device, m_pool, nullptr);
      }
      m_device = other.m_device;
      m_pool = other.m_pool;
      m_queue = other.m_queue;
      m_buffers = other.m_buffers;
      other.m_pool = VK_NULL_HANDLE;
      other.m_queue = nullptr;
      other.m_buffers.fill(VK_NULL_HANDLE);
    }
    return *this;
  }

  /**
   *@brief Reclaim every command buffer in this dispatcher
   *
   * The per-frame reset of the arena scheme: all command buffers move back to
   * the initial state. Must not overlap device execution that still uses them.
   *
   *@pre the dispatcher is not null
   */
  void
  reset() {
    PF_REQUIRE(!is_null(), "command dispatcher is null");
    throw_on_failure(vkResetCommandPool(m_device, m_pool, 0));
  }

  /**
   *@brief Record commands into the buffer at @p buffer_index
   *
   *@pre the buffer at @p buffer_index is in the initial state (call reset()
   * before re-recording, since individual buffers cannot be reset on this
   * pool), @p usage does not combine OneTimeSubmit with SimultaneousUse and
   * does not set RenderPassContinue (this pool allocates primary buffers only)
   *@param fn callback invoked with the command buffer (and @p buffer_index
   * when it accepts a second argument)
   *@param buffer_index index of the buffer to record
   *@param usage how the finished buffer will be submitted; defaults to
   * OneTimeSubmit
   */
  template <typename Fn>
    requires std::invocable<Fn, VkCommandBuffer, std::size_t&> ||
             std::invocable<Fn, VkCommandBuffer>
  decltype(auto)
  record(Fn&& fn,
         std::size_t buffer_index = 0,
         CommandBufferUsageFlags usage =
             CommandBufferUsageFlags(CommandBufferUsageFlagBits::OneTimeSubmit)) {
    PF_REQUIRE(buffer_index < N);
    const auto buffer = m_buffers[buffer_index];
    PF_REQUIRE(buffer != VK_NULL_HANDLE, "command buffer handle is null");
    PF_REQUIRE((usage & CommandBufferUsageFlagBits::RenderPassContinue).val() == 0,
               "render-pass-continue requires a secondary command buffer");
    PF_REQUIRE((usage & CommandBufferUsageFlagBits::OneTimeSubmit).val() == 0 ||
                   (usage & CommandBufferUsageFlagBits::SimultaneousUse).val() == 0,
               "one-time-submit and simultaneous-use are mutually exclusive");

    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = to_native(usage);
    throw_on_failure(vkBeginCommandBuffer(buffer, &begin_info),
                     "Failed to start recording command buffer");

    const auto invoke_and_end = [&]<typename... Args>(Args&&... args) -> decltype(auto) {
      if constexpr (std::is_void_v<std::invoke_result_t<Fn, Args...>>) {
        std::forward<Fn>(fn)(std::forward<Args>(args)...);
        throw_on_failure(vkEndCommandBuffer(buffer),
                         "Failed to stop recording command buffer");
      } else {
        decltype(auto) result = std::forward<Fn>(fn)(std::forward<Args>(args)...);
        throw_on_failure(vkEndCommandBuffer(buffer),
                         "Failed to stop recording command buffer");
        return result;
      }
    };

    if constexpr (std::invocable<Fn, VkCommandBuffer, std::size_t&>) {
      return invoke_and_end(buffer, buffer_index);
    } else {
      return invoke_and_end(buffer);
    }
  }

  /**
   *@brief Submit all N recorded command buffers, signaling timeline semaphores
   *
   * Issues one ticket from each semaphore in @p signals via
   * TimelineSemaphore::issue() and returns them in the same order. Each ticket
   * is signaled when the submitted command buffers finish executing. This
   * submission does not wait on any prior work; callers chain submissions by
   * waiting on the returned tickets from the host.
   *
   *@pre the dispatcher and its queue are not null, every submitted buffer is
   * recorded and not pending, every semaphore in @p signals is not null, and
   * no semaphore appears more than once; a OneTimeSubmit recording must be
   * reset() and recorded again before it is submitted a second time
   */
  template <std::size_t NSignals>
    requires(NSignals > 0 && NSignals != std::dynamic_extent &&
             NSignals <= std::numeric_limits<std::uint32_t>::max())
  [[nodiscard]] std::array<TimelineSemaphore::ticket_t, NSignals>
  submit(std::span<const TimelineSemaphore, NSignals> signals) const {
    return submit_buffers_(m_buffers.data(), N, signals);
  }

  /**
   *@brief Submit the command buffer at @p buffer_index, signaling timeline
   * semaphores
   *
   * Same preconditions as submit(signals), applied to the single buffer.
   */
  template <std::size_t NSignals>
    requires(NSignals > 0 && NSignals != std::dynamic_extent &&
             NSignals <= std::numeric_limits<std::uint32_t>::max())
  [[nodiscard]] std::array<TimelineSemaphore::ticket_t, NSignals>
  submit(std::size_t buffer_index,
         std::span<const TimelineSemaphore, NSignals> signals) const {
    PF_REQUIRE(buffer_index < N);
    return submit_buffers_(&m_buffers[buffer_index], 1, signals);
  }

  [[nodiscard]] constexpr const DeviceQueue*
  queue() const PF_NOEXCEPT {
    return m_queue;
  }

  [[nodiscard]] constexpr std::span<const VkCommandBuffer, N>
  command_buffers() const PF_NOEXCEPT {
    return m_buffers;
  }

  /**
   *@brief Raw Vulkan command pool handle
   */
  [[nodiscard]] VkCommandPool
  native_handle() const PF_NOEXCEPT {
    return m_pool;
  }

  [[nodiscard]] VkDevice
  native_device() const PF_NOEXCEPT {
    return m_device;
  }

  /**
   *@brief Whether this handle owns no Vulkan command pool
   */
  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return m_pool == VK_NULL_HANDLE;
  }

private:
  template <std::size_t NSignals>
    requires(NSignals <= std::numeric_limits<std::uint32_t>::max())
  std::array<TimelineSemaphore::ticket_t, NSignals>
  submit_buffers_(const VkCommandBuffer* buffers,
                  std::size_t count,
                  std::span<const TimelineSemaphore, NSignals> signals) const {
    PF_REQUIRE(!is_null(), "command dispatcher is null");
    PF_REQUIRE(m_queue != nullptr, "command dispatcher has no associated queue");
    PF_REQUIRE(!m_queue->is_null(), "queue handle is null");
    for (std::size_t i = 0; i < count; ++i) {
      PF_REQUIRE(buffers[i] != VK_NULL_HANDLE, "command buffer handle is null");
    }

    std::array<VkSemaphore, NSignals> native_signals{};
    for (std::size_t i = 0; i < NSignals; ++i) {
      PF_REQUIRE(!signals[i].is_null(), "timeline semaphore handle is null");
      const auto handle = signals[i].native_handle();
      for (std::size_t j = 0; j < i; ++j) {
        PF_REQUIRE(native_signals[j] != handle, "duplicate timeline semaphore in submit");
      }
      native_signals[i] = handle;
    }

    std::array<TimelineSemaphore::ticket_t, NSignals> signal_values{};
    for (std::size_t i = 0; i < NSignals; ++i) {
      signal_values[i] = signals[i].issue();
    }

    VkTimelineSemaphoreSubmitInfo timeline_info{};
    timeline_info.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timeline_info.signalSemaphoreValueCount = NSignals;
    timeline_info.pSignalSemaphoreValues = signal_values.data();

    VkSubmitInfo submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.pNext = &timeline_info;
    submit_info.commandBufferCount = static_cast<std::uint32_t>(count);
    submit_info.pCommandBuffers = buffers;
    submit_info.signalSemaphoreCount = NSignals;
    submit_info.pSignalSemaphores = native_signals.data();

    throw_on_failure(
        vkQueueSubmit(m_queue->native_handle(), 1, &submit_info, VK_NULL_HANDLE));

    return signal_values;
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkCommandPool m_pool{VK_NULL_HANDLE};
  const DeviceQueue* m_queue{nullptr};
  std::array<VkCommandBuffer, N> m_buffers{VK_NULL_HANDLE};
};

} // namespace pf::gpu
