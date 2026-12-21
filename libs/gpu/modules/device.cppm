module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:device;

import PixelForge.core;
import :instance;
import :queue_families;
import :types;

export namespace pf::gpu {

/**
 *@brief Queues to enable from one family when creating a logical device
 */
struct QueueRequest {
  std::uint32_t family{0};
  std::uint32_t count{1};
};

/**
 *@brief Invalid queue requests passed to LogicalDevice
 */
class QueueRequestError : public Exception {
public:
  explicit QueueRequestError(const char* what) PF_NOEXCEPT : Exception(what) {}
};

/**
 *@brief Owning handle to a Vulkan logical device
 *
 * Creates a device with no extensions enabled, the requested queues, and
 * the timeline-semaphore feature enabled when the physical device supports
 * it, remembering the physical device it was created on. The owner is
 * singular and the handle may be moved; destruction releases the device.
 * Creation loads process-global volk device entry points (volkLoadDevice), so
 * only one device may be active at a time and creation and destruction must
 * not overlap other GPU activity.
 */
class LogicalDevice {
public:
  /**
   *@brief Create a logical device with one queue from the given family
   *
   *@pre the Vulkan loader is initialized (see LoaderGuard)
   *@param physical physical device to create the logical device on
   *@param queue_family queue family to enable a single queue from
   */
  explicit LogicalDevice(PhysicalDevice physical, std::uint32_t queue_family)
    : LogicalDevice(physical, std::array{QueueRequest{queue_family}}) {}

  /**
   *@brief Create a logical device with queues from the requested families
   *
   * Every queue gets priority 1.0f. Family indices must be unique and within
   * the physical device's family count; each count must fit that family.
   * Timeline semaphores are enabled when the physical device supports them;
   * TimelineSemaphore creation throws on devices without the feature.
   *
   *@pre the Vulkan loader is initialized (see LoaderGuard)
   *@param physical physical device to create the logical device on
   *@param requests families and queue counts to enable
   */
  explicit LogicalDevice(PhysicalDevice physical, std::span<const QueueRequest> requests)
    : m_physical(physical) {
    PF_REQUIRE(!physical.is_null(), "physical device handle is null");
    PF_REQUIRE(!requests.empty(), "queue request list is empty");
    if (requests.size() > QueueFamilyProperties::max_count) {
      throw QueueRequestError("too many queue families requested");
    }

    std::array<QueueFamilyProperties, QueueFamilyProperties::max_count> families{};
    const auto family_count = queue_families(physical, families);

    std::array<VkDeviceQueueCreateInfo, QueueFamilyProperties::max_count> queue_infos{};
    std::array<float, max_queues> priorities{};
    priorities.fill(1.0f);

    std::size_t priority_offset = 0;
    for (std::size_t i = 0; i < requests.size(); ++i) {
      const auto family = requests[i].family;
      const auto count = requests[i].count;
      for (std::size_t j = 0; j < i; ++j) {
        if (requests[j].family == family) {
          throw QueueRequestError("duplicate queue family");
        }
      }
      PF_REQUIRE(static_cast<std::size_t>(family) < family_count &&
                     static_cast<std::size_t>(family) < families.size(),
                 "queue family index is out of range");
      PF_REQUIRE(count >= 1, "queue count must be at least one");
      if (priority_offset + count > priorities.size()) {
        throw QueueRequestError("too many queues requested");
      }
      PF_REQUIRE(count <= families[family].queue_count(),
                 "queue count exceeds the family's capacity");

      auto& info = queue_infos[i];
      info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      info.queueFamilyIndex = family;
      info.queueCount = count;
      info.pQueuePriorities = priorities.data() + priority_offset;
      priority_offset += count;
    }

    VkPhysicalDeviceVulkan12Features supported_1_2{};
    supported_1_2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    VkPhysicalDeviceFeatures2 supported{};
    supported.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    supported.pNext = &supported_1_2;
    vkGetPhysicalDeviceFeatures2(physical.native_handle(), &supported);

    VkPhysicalDeviceVulkan12Features enabled_1_2{};
    enabled_1_2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    enabled_1_2.timelineSemaphore = supported_1_2.timelineSemaphore;

    VkDeviceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    create_info.pNext = &enabled_1_2;
    create_info.queueCreateInfoCount = static_cast<std::uint32_t>(requests.size());
    create_info.pQueueCreateInfos = queue_infos.data();

    throw_on_failure(
        vkCreateDevice(physical.native_handle(), &create_info, nullptr, &m_device));
    volkLoadDevice(m_device);
  }

  /**
   *@brief Release the Vulkan device on destruction
   */
  ~LogicalDevice() {
    if (m_device != VK_NULL_HANDLE) {
      vkDestroyDevice(m_device, nullptr);
    }
  }

  /**
   *@brief Non-copyable: a Vulkan device has a single owner
   */
  LogicalDevice(const LogicalDevice&) PF_NOEXCEPT = delete;

  /**
   *@brief Non-copyable: a Vulkan device has a single owner
   */
  LogicalDevice&
  operator=(const LogicalDevice&) PF_NOEXCEPT = delete;

  /**
   *@brief Move-construct from another device, leaving it empty
   */
  LogicalDevice(LogicalDevice&& other) PF_NOEXCEPT : m_physical(other.m_physical),
                                                     m_device(other.m_device) {
    other.m_physical = PhysicalDevice{};
    other.m_device = VK_NULL_HANDLE;
  }

  /**
   *@brief Move-assign from another device, releasing any device already held
   */
  LogicalDevice&
  operator=(LogicalDevice&& other) PF_NOEXCEPT {
    if (this != &other) {
      if (m_device != VK_NULL_HANDLE) {
        vkDestroyDevice(m_device, nullptr);
      }
      m_physical = other.m_physical;
      m_device = other.m_device;
      other.m_physical = PhysicalDevice{};
      other.m_device = VK_NULL_HANDLE;
    }
    return *this;
  }

  /**
   *@brief Raw Vulkan device handle
   */
  [[nodiscard]] VkDevice
  native_handle() const PF_NOEXCEPT {
    return m_device;
  }

  /**
   *@brief Physical device this logical device was created on
   */
  [[nodiscard]] constexpr PhysicalDevice
  physical() const PF_NOEXCEPT {
    return m_physical;
  }

  /**
   *@brief Whether this handle owns no Vulkan device
   */
  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return m_device == VK_NULL_HANDLE;
  }

  /**
   *@brief Queue at the given index of a family enabled at device creation
   *
   * The returned queue remembers @p family.
   *
   *@param family queue family index enabled at device creation
   *@param index queue index within that family
   *@pre this device is not null and the family/index were enabled at creation
   */
  [[nodiscard]] Queue
  queue(std::uint32_t family, std::uint32_t index = 0) const PF_NOEXCEPT {
    PF_REQUIRE(!is_null(), "logical device handle is null");
    VkQueue handle = VK_NULL_HANDLE;
    vkGetDeviceQueue(m_device, family, index, &handle);
    PF_REQUIRE(handle != VK_NULL_HANDLE, "queue handle is null");
    return Queue{handle, family};
  }

private:
  static constexpr std::size_t max_queues = 64;

  PhysicalDevice m_physical{};
  VkDevice m_device{VK_NULL_HANDLE};
};

/**
 *@brief Owning handle to a Vulkan command pool
 *
 * Creates a pool for the given queue family with no flags: command buffers
 * are reclaimed with reset(), matching the arena-reset-per-frame decision.
 * The owner is singular and the handle may be moved; destruction destroys
 * the pool and must not overlap device execution that still uses its
 * command buffers. The pool must not outlive the logical device it was
 * created on.
 */
class CommandPool {
public:
  /**
   *@brief Create a command pool for @p queue_family on @p device
   *
   * The family does not need to have been enabled at device creation, but
   * command buffers from this pool must be submitted to a queue of that
   * family (see LogicalDevice::queue).
   *
   *@pre @p device is not null and @p queue_family indexes one of the
   * physical device's queue families
   *@param device logical device to create the pool on
   *@param queue_family queue family the pool records command buffers for
   */
  explicit CommandPool(const LogicalDevice& device, std::uint32_t queue_family)
    : m_device(device.native_handle()), m_queue_family(queue_family) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(queue_family < count_queue_families(device.physical()),
               "queue family index is out of range");

    VkCommandPoolCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    create_info.queueFamilyIndex = m_queue_family;
    throw_on_failure(vkCreateCommandPool(m_device, &create_info, nullptr, &m_pool));
  }

  /**
   *@brief Create a command pool for the family of @p queue on @p device
   *
   *@pre @p device is not null and @p queue is not null
   *@param device logical device to create the pool on
   *@param queue queue whose family the pool records command buffers for
   */
  explicit CommandPool(const LogicalDevice& device, Queue queue)
    : CommandPool(device, queue_family_of_(queue)) {}

  /**
   *@brief Destroy the pool on destruction
   */
  ~CommandPool() {
    if (m_pool != VK_NULL_HANDLE) {
      vkDestroyCommandPool(m_device, m_pool, nullptr);
    }
  }

  /**
   *@brief Non-copyable: a Vulkan command pool has a single owner
   */
  CommandPool(const CommandPool&) PF_NOEXCEPT = delete;

  /**
   *@brief Non-copyable: a Vulkan command pool has a single owner
   */
  CommandPool&
  operator=(const CommandPool&) PF_NOEXCEPT = delete;

  /**
   *@brief Move-construct from another pool, leaving it empty
   */
  CommandPool(CommandPool&& other) PF_NOEXCEPT : m_device(other.m_device),
                                                 m_queue_family(other.m_queue_family),
                                                 m_pool(other.m_pool) {
    other.m_queue_family = 0;
    other.m_pool = VK_NULL_HANDLE;
  }

  /**
   *@brief Move-assign from another pool, releasing any pool already held
   */
  CommandPool&
  operator=(CommandPool&& other) PF_NOEXCEPT {
    if (this != &other) {
      if (m_pool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(m_device, m_pool, nullptr);
      }
      m_device = other.m_device;
      m_queue_family = other.m_queue_family;
      m_pool = other.m_pool;
      other.m_queue_family = 0;
      other.m_pool = VK_NULL_HANDLE;
    }
    return *this;
  }

  /**
   *@brief Reclaim every command buffer allocated from this pool
   *
   * The per-frame reset of the arena scheme: all pool command buffers move
   * back to the initial state. Must not overlap device execution that still
   * uses them.
   *
   *@pre the pool is not null
   */
  void
  reset() {
    PF_REQUIRE(!is_null(), "command pool handle is null");
    throw_on_failure(vkResetCommandPool(m_device, m_pool, 0));
  }

  /**
   *@brief Queue family this pool records command buffers for
   *
   * A null (moved-from) pool reports family zero.
   */
  [[nodiscard]] constexpr std::uint32_t
  queue_family() const PF_NOEXCEPT {
    return m_queue_family;
  }

  /**
   *@brief Raw Vulkan command pool handle
   */
  [[nodiscard]] VkCommandPool
  native_handle() const PF_NOEXCEPT {
    return m_pool;
  }

  /**
   *@brief Whether this handle owns no Vulkan command pool
   */
  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return m_pool == VK_NULL_HANDLE;
  }

private:
  [[nodiscard]] static std::uint32_t
  queue_family_of_(Queue queue) PF_NOEXCEPT {
    PF_REQUIRE(!queue.is_null(), "queue handle is null");
    return queue.queue_family();
  }

  VkDevice m_device{VK_NULL_HANDLE};
  std::uint32_t m_queue_family{0};
  VkCommandPool m_pool{VK_NULL_HANDLE};
};

}
