module;

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:queue_families;

import PixelForge.core;
import :instance;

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


[[nodiscard]] constexpr QueueFamilyProperties
from_native(const VkQueueFamilyProperties& properties) PF_NOEXCEPT {
  return QueueFamilyProperties{pf::gpu::from_native(properties.queueFlags),
                               properties.queueCount};
}

/**
 *@brief Number of queue families on a physical device
 *
 * First half of the Vulkan two-call enumeration: query the count used to size
 * the storage passed to queue_families().
 *
 *@param physical physical device to query
 *@pre @p physical is not null
 */
[[nodiscard]] std::uint32_t
count_queue_families(PhysicalDevice physical) PF_NOEXCEPT;

/**
 *@brief Two-call enumeration into caller-provided storage: fill the queue family list
 *
 *@param physical physical device to query
 *@param out storage for queue family properties, sized from
 * count_queue_families()
 *@return number of queue families actually written to @p out, capped at
 * QueueFamilyProperties::max_count
 *@pre @p physical is not null and @p out is non-empty
 */
[[nodiscard]] std::uint32_t
queue_families(PhysicalDevice physical, std::span<QueueFamilyProperties> out) PF_NOEXCEPT;

/**
 *@brief First compute-capable queue family index, if any
 *
 * Returns the first index whose family has QueueFlagBits::Compute set; a family
 * that also supports graphics is eligible. Returns std::nullopt when no family
 * supports compute.
 *
 *@param families queue family properties to search
 */
[[nodiscard]] constexpr std::optional<std::uint32_t>
compute_queue_family(std::span<const QueueFamilyProperties> families) PF_NOEXCEPT;

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] std::uint32_t
count_queue_families(PhysicalDevice physical) PF_NOEXCEPT {
  PF_REQUIRE(!physical.is_null(), "physical device handle is null");
  std::uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(physical.native_handle(), &count, nullptr);
  return count;
}

[[nodiscard]] std::uint32_t
queue_families(PhysicalDevice physical,
               std::span<QueueFamilyProperties> out) PF_NOEXCEPT {
  PF_REQUIRE(!physical.is_null(), "physical device handle is null");
  PF_REQUIRE(!out.empty(), "queue family storage span is empty");

  const auto capacity =
      static_cast<std::uint32_t>(std::min(out.size(), QueueFamilyProperties::max_count));
  std::array<VkQueueFamilyProperties, QueueFamilyProperties::max_count> native{};
  std::uint32_t query_count = capacity;
  vkGetPhysicalDeviceQueueFamilyProperties(
      physical.native_handle(), &query_count, native.data());

  const auto written = std::min(query_count, capacity);
  for (std::uint32_t i = 0; i < written; ++i) {
    out[i] = from_native(native[i]);
  }
  return query_count;
}

[[nodiscard]] constexpr std::optional<std::uint32_t>
compute_queue_family(std::span<const QueueFamilyProperties> families) PF_NOEXCEPT {
  for (std::uint32_t i = 0; i < families.size(); ++i) {
    const auto flags = families[i].queue_flags() & QueueFlags(QueueFlagBits::Compute);
    if (flags.val() != 0) {
      return i;
    }
  }
  return std::nullopt;
}

} // namespace pf::gpu
