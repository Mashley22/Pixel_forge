module;

#include <atomic>
#include <cstdint>
#include <limits>

#include <volk.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.gpu:sync;

import PixelForge.core;
import :device;
import :instance;

export namespace pf::gpu {

/**
 *@brief Owning handle to a Vulkan timeline semaphore
 *
 * The counter starts at zero and only moves forward. Both the host and
 * submitted device work can signal and wait on values, making this the
 * cross-domain synchronization primitive the future Signal abstraction
 * builds on. The object also hands out strictly increasing signal values
 * (issue), so callers never track monotonicity themselves. The owner is
 * singular and the handle may be moved; destruction destroys the
 * semaphore and must not overlap device execution that still signals or
 * waits on it. The semaphore must not outlive the logical device it was
 * created on, and requires that device to have been created with timeline
 * semaphores enabled (LogicalDevice enables the feature when supported).
 */
class TimelineSemaphore {
public:
  using ticket_t = std::uint64_t;

  /**
   *@brief Create a timeline semaphore on @p device
   *
   *@pre @p device is not null and supports timeline semaphores (see
   *      LogicalDevice)
   *@param device logical device to create the semaphore on
   */
  explicit TimelineSemaphore(const LogicalDevice& device)
    : m_device(device.native_handle()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");

    VkSemaphoreTypeCreateInfo type_info{};
    type_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
    type_info.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    type_info.initialValue = 0;

    VkSemaphoreCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    create_info.pNext = &type_info;
    throw_on_failure(vkCreateSemaphore(m_device, &create_info, nullptr, &m_semaphore));
  }

  /**
   *@brief Destroy the semaphore on destruction
   */
  ~TimelineSemaphore() {
    if (m_semaphore != VK_NULL_HANDLE) {
      vkDestroySemaphore(m_device, m_semaphore, nullptr);
    }
  }

  /**
   *@brief Non-copyable: a Vulkan semaphore has a single owner
   */
  TimelineSemaphore(const TimelineSemaphore&) PF_NOEXCEPT = delete;

  /**
   *@brief Non-copyable: a Vulkan semaphore has a single owner
   */
  TimelineSemaphore&
  operator=(const TimelineSemaphore&) PF_NOEXCEPT = delete;

  /**
   *@brief Move-construct from another semaphore, leaving it empty
   */
  TimelineSemaphore(TimelineSemaphore&& other) PF_NOEXCEPT
    : m_device(other.m_device),
      m_semaphore(other.m_semaphore),
      m_next_issued(other.m_next_issued.load(std::memory_order_relaxed)) {
    other.m_device = VK_NULL_HANDLE;
    other.m_semaphore = VK_NULL_HANDLE;
    other.m_next_issued.store(0, std::memory_order_relaxed);
  }

  /**
   *@brief Move-assign from another semaphore, releasing any semaphore
   *       already held
   */
  TimelineSemaphore&
  operator=(TimelineSemaphore&& other) PF_NOEXCEPT {
    if (this != &other) {
      if (m_semaphore != VK_NULL_HANDLE) {
        vkDestroySemaphore(m_device, m_semaphore, nullptr);
      }
      m_device = other.m_device;
      m_semaphore = other.m_semaphore;
      m_next_issued.store(other.m_next_issued.load(std::memory_order_relaxed),
                          std::memory_order_relaxed);
      other.m_device = VK_NULL_HANDLE;
      other.m_semaphore = VK_NULL_HANDLE;
      other.m_next_issued.store(0, std::memory_order_relaxed);
    }
    return *this;
  }

  /**
   *@brief Reserve the next unused signal value
   *
   * Each call returns a value strictly greater than every previously
   * issued one, concurrent calls never collide, and no external
   * bookkeeping is needed. Whoever issues a value must eventually signal
   * it, from the host or by submitted device work; waiting on a value that
   * is never signaled waits forever.
   *
   *@pre the semaphore handle is not null
   */
  [[nodiscard]] ticket_t
  issue() const {
    PF_REQUIRE(!is_null(), "timeline semaphore handle is null");
    return m_next_issued.fetch_add(1, std::memory_order_relaxed) + 1;
  }

  /**
   *@brief Signal @p value from the host
   *
   * Unblocks device- and host-side waits on @p value and on any smaller
   * value. Usually called with an issued value; a manually chosen value
   * must exceed the current counter and every value issue() has handed
   * out, or later issued signals would move the counter backwards.
   *
   *@param value counter value to signal
   */
  void
  signal(std::uint64_t value) {
    PF_REQUIRE(!is_null(), "timeline semaphore handle is null");

    VkSemaphoreSignalInfo signal_info{};
    signal_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
    signal_info.semaphore = m_semaphore;
    signal_info.value = value;
    throw_on_failure(vkSignalSemaphore(m_device, &signal_info));
  }

  /**
   *@brief Block the host until @p value has been signaled
   *
   * Returns once the counter reaches @p value, whether it was signaled
   * from the host or by completed device work. There is no timeout: a
   * value nothing ever signals waits forever.
   *
   *@param value counter value to wait for
   */
  void
  wait(std::uint64_t value) const {
    PF_REQUIRE(!is_null(), "timeline semaphore handle is null");

    VkSemaphoreWaitInfo wait_info{};
    wait_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
    wait_info.semaphoreCount = 1;
    wait_info.pSemaphores = &m_semaphore;
    wait_info.pValues = &value;
    throw_on_failure(vkWaitSemaphores(m_device, &wait_info, wait_forever));
  }

  /**
   *@brief Current counter value
   *
   * Only reflects signaled values; device work that will signal a value
   * later is not counted yet.
   */
  [[nodiscard]] std::uint64_t
  counter_value() const {
    PF_REQUIRE(!is_null(), "timeline semaphore handle is null");

    std::uint64_t value = 0;
    throw_on_failure(vkGetSemaphoreCounterValue(m_device, m_semaphore, &value));
    return value;
  }

  /**
   *@brief Raw Vulkan semaphore handle
   */
  [[nodiscard]] VkSemaphore
  native_handle() const PF_NOEXCEPT {
    return m_semaphore;
  }

  /**
   *@brief Whether this object owns no Vulkan semaphore
   */
  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return m_semaphore == VK_NULL_HANDLE;
  }

private:
  static constexpr std::uint64_t wait_forever = std::numeric_limits<std::uint64_t>::max();

  VkDevice m_device{VK_NULL_HANDLE};
  VkSemaphore m_semaphore{VK_NULL_HANDLE};
  // mutable: issue() only allocates values, it does not touch the handle;
  // relaxed: the atomic hands out unique values, Vulkan provides the
  // synchronization
  mutable std::atomic<std::uint64_t> m_next_issued{0};
};

} // namespace pf::gpu
