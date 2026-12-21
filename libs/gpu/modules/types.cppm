module;

#include <cstddef>
#include <cstdint>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:types;

import PixelForge.core;

export namespace pf::gpu {

/**
 *@brief Queue capabilities used for family selection
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit VkQueueFlags
enum class QueueFlagBits : std::uint32_t {
  None = 0,
  Graphics = VK_QUEUE_GRAPHICS_BIT,
  Compute = VK_QUEUE_COMPUTE_BIT,
  Transfer = VK_QUEUE_TRANSFER_BIT,
  SparseBinding = VK_QUEUE_SPARSE_BINDING_BIT,
  Protected = VK_QUEUE_PROTECTED_BIT,
  VideoDecode = VK_QUEUE_VIDEO_DECODE_BIT_KHR,
  VideoEncode = VK_QUEUE_VIDEO_ENCODE_BIT_KHR,
  OpticalFlow = VK_QUEUE_OPTICAL_FLOW_BIT_NV,
  DataGraph = VK_QUEUE_DATA_GRAPH_BIT_ARM,
};

using QueueFlags = pf::Flag<QueueFlagBits>; // NOLINT(readability-identifier-naming)

/**
 *@brief Convert a native Vulkan queue flag bit into QueueFlagBits
 */
[[nodiscard]] constexpr QueueFlagBits
from_native(VkQueueFlagBits bit) PF_NOEXCEPT {
  return static_cast<QueueFlagBits>(bit);
}

/**
 *@brief Convert a QueueFlagBits bit into its native Vulkan value
 */
[[nodiscard]] constexpr VkQueueFlagBits
to_native(QueueFlagBits bit) PF_NOEXCEPT {
  return static_cast<VkQueueFlagBits>(bit);
}

/**
 *@brief Convert a native Vulkan queue-flag bit pattern into QueueFlags
 */
[[nodiscard]] constexpr QueueFlags
from_native(VkQueueFlags flags) PF_NOEXCEPT {
  return QueueFlags(from_native(static_cast<VkQueueFlagBits>(flags)));
}

/**
 *@brief Convert QueueFlags into a native Vulkan queue-flag bit pattern
 */
[[nodiscard]] constexpr VkQueueFlags
to_native(QueueFlags flags) PF_NOEXCEPT {
  return to_native(static_cast<QueueFlagBits>(flags.val()));
}

/**
 *@brief Queue family properties, mirroring VkQueueFamilyProperties
 */
class QueueFamilyProperties {
public:
  static constexpr std::size_t max_count = 32;

  constexpr QueueFamilyProperties() PF_NOEXCEPT : m_queue_flags(QueueFlagBits::None) {}

  constexpr QueueFamilyProperties(QueueFlags flags, std::uint32_t count) PF_NOEXCEPT
    : m_queue_flags(flags),
      m_queue_count(count) {}

  [[nodiscard]] constexpr QueueFlags
  queue_flags() const PF_NOEXCEPT {
    return m_queue_flags;
  }

  [[nodiscard]] constexpr std::uint32_t
  queue_count() const PF_NOEXCEPT {
    return m_queue_count;
  }

private:
  QueueFlags m_queue_flags;
  std::uint32_t m_queue_count{0};
};

/**
 *@brief Non-owning handle to a device queue and the family it belongs to
 */
class Queue {
public:
  constexpr Queue() PF_NOEXCEPT = default;
  constexpr Queue(VkQueue handle, std::uint32_t queue_family) PF_NOEXCEPT
    : m_handle(handle),
      m_queue_family(queue_family) {}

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
  queue_family() const PF_NOEXCEPT {
    return m_queue_family;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_handle == VK_NULL_HANDLE;
  }

private:
  VkQueue m_handle{VK_NULL_HANDLE};
  std::uint32_t m_queue_family{0};
};

} // namespace pf::gpu

namespace pf::gpu::detail {

[[nodiscard]] constexpr QueueFamilyProperties
from_native(const VkQueueFamilyProperties& properties) PF_NOEXCEPT {
  return QueueFamilyProperties{pf::gpu::from_native(properties.queueFlags),
                               properties.queueCount};
}

} // namespace pf::gpu::detail
