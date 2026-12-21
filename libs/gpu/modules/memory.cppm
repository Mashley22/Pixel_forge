module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:memory;

import PixelForge.core;
import :instance;
import :types;

export namespace pf::gpu {

/**
 *@brief Memory location and caching properties of a memory class
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit VkMemoryPropertyFlags
enum class MemoryPropertyFlagBits : std::uint32_t {
  None = 0,
  DeviceLocal = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
  HostVisible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
  HostCoherent = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
  HostCached = VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
  LazilyAllocated = VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT,
  Protected = VK_MEMORY_PROPERTY_PROTECTED_BIT,
  DeviceCoherentAmd = VK_MEMORY_PROPERTY_DEVICE_COHERENT_BIT_AMD,
  DeviceUncachedAmd = VK_MEMORY_PROPERTY_DEVICE_UNCACHED_BIT_AMD,
  RdmaCapableNv = VK_MEMORY_PROPERTY_RDMA_CAPABLE_BIT_NV,
};

// NOLINTNEXTLINE(readability-identifier-naming)
using MemoryPropertyFlags = pf::Flag<MemoryPropertyFlagBits>;

/**
 *@brief Convert a native Vulkan memory-property bit into MemoryPropertyFlagBits
 */
[[nodiscard]] constexpr MemoryPropertyFlagBits
from_native(VkMemoryPropertyFlagBits bit) PF_NOEXCEPT {
  return static_cast<MemoryPropertyFlagBits>(bit);
}

/**
 *@brief Convert a MemoryPropertyFlagBits bit into its native Vulkan value
 */
[[nodiscard]] constexpr VkMemoryPropertyFlagBits
to_native(MemoryPropertyFlagBits bit) PF_NOEXCEPT {
  return static_cast<VkMemoryPropertyFlagBits>(bit);
}

/**
 *@brief Convert MemoryPropertyFlags into a native Vulkan bit pattern
 *
 * No from_native counterpart exists for the whole flag set: VkQueueFlags and
 * VkMemoryPropertyFlags are both uint32_t, so the overloads would collide;
 * convert through MemoryPropertyFlagBits instead.
 */
[[nodiscard]] constexpr VkMemoryPropertyFlags
to_native(MemoryPropertyFlags flags) PF_NOEXCEPT {
  return to_native(static_cast<MemoryPropertyFlagBits>(flags.val()));
}

/**
 *@brief Heap placement attributes of a memory heap
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit VkMemoryHeapFlags
enum class MemoryHeapFlagBits : std::uint32_t {
  None = 0,
  DeviceLocal = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT,
  MultiInstance = VK_MEMORY_HEAP_MULTI_INSTANCE_BIT,
  TileMemoryQcom = VK_MEMORY_HEAP_TILE_MEMORY_BIT_QCOM,
};

// NOLINTNEXTLINE(readability-identifier-naming)
using MemoryHeapFlags = pf::Flag<MemoryHeapFlagBits>;

/**
 *@brief Convert a native Vulkan memory-heap bit into MemoryHeapFlagBits
 */
[[nodiscard]] constexpr MemoryHeapFlagBits
from_native(VkMemoryHeapFlagBits bit) PF_NOEXCEPT {
  return static_cast<MemoryHeapFlagBits>(bit);
}

/**
 *@brief Convert a MemoryHeapFlagBits bit into its native Vulkan value
 */
[[nodiscard]] constexpr VkMemoryHeapFlagBits
to_native(MemoryHeapFlagBits bit) PF_NOEXCEPT {
  return static_cast<VkMemoryHeapFlagBits>(bit);
}

/**
 *@brief Convert MemoryHeapFlags into a native Vulkan bit pattern
 *
 * No from_native counterpart exists for the whole flag set: VkQueueFlags and
 * VkMemoryHeapFlags are both uint32_t, so the overloads would collide; convert
 * through MemoryHeapFlagBits instead.
 */
[[nodiscard]] constexpr VkMemoryHeapFlags
to_native(MemoryHeapFlags flags) PF_NOEXCEPT {
  return to_native(static_cast<MemoryHeapFlagBits>(flags.val()));
}

/**
 *@brief A memory class: the properties of an allocation placed through it and
 * the heap it allocates from, mirroring VkMemoryType
 */
class MemoryClass {
public:
  constexpr MemoryClass() PF_NOEXCEPT : m_flags(MemoryPropertyFlagBits::None) {}

  constexpr MemoryClass(MemoryPropertyFlags flags, std::uint32_t heap_index) PF_NOEXCEPT
    : m_flags(flags),
      m_heap_index(heap_index) {}

  [[nodiscard]] constexpr MemoryPropertyFlags
  flags() const PF_NOEXCEPT {
    return m_flags;
  }

  [[nodiscard]] constexpr std::uint32_t
  heap_index() const PF_NOEXCEPT {
    return m_heap_index;
  }

private:
  MemoryPropertyFlags m_flags;
  std::uint32_t m_heap_index{0};
};

/**
 *@brief A memory heap: its size in bytes and placement attributes, mirroring
 * VkMemoryHeap
 */
class MemoryHeap {
public:
  constexpr MemoryHeap() PF_NOEXCEPT : m_flags(MemoryHeapFlagBits::None) {}

  constexpr MemoryHeap(std::uint64_t size_bytes, MemoryHeapFlags flags) PF_NOEXCEPT
    : m_size_bytes(size_bytes),
      m_flags(flags) {}

  [[nodiscard]] constexpr std::uint64_t
  size_bytes() const PF_NOEXCEPT {
    return m_size_bytes;
  }

  [[nodiscard]] constexpr MemoryHeapFlags
  flags() const PF_NOEXCEPT {
    return m_flags;
  }

private:
  std::uint64_t m_size_bytes{0};
  MemoryHeapFlags m_flags;
};

/**
 *@brief Memory classes and heaps of a physical device, mirroring
 * VkPhysicalDeviceMemoryProperties into fixed-capacity caller storage
 */
class DeviceMemoryProperties {
public:
  static constexpr std::size_t max_classes = VK_MAX_MEMORY_TYPES;
  static constexpr std::size_t max_heaps = VK_MAX_MEMORY_HEAPS;

  constexpr DeviceMemoryProperties() PF_NOEXCEPT = default;

  /**
   *@brief Query the memory classes and heaps of a physical device
   *
   *@pre @p physical is not null
   *@param physical physical device to query
   */
  explicit DeviceMemoryProperties(PhysicalDevice physical) PF_NOEXCEPT {
    PF_REQUIRE(!physical.is_null(), "physical device handle is null");

    VkPhysicalDeviceMemoryProperties native{};
    vkGetPhysicalDeviceMemoryProperties(physical.native_handle(), &native);

    const auto class_count =
        std::min(native.memoryTypeCount, static_cast<std::uint32_t>(max_classes));
    const auto heap_count =
        std::min(native.memoryHeapCount, static_cast<std::uint32_t>(max_heaps));

    std::array<MemoryClass, max_classes> classes{};
    for (std::uint32_t i = 0; i < class_count; ++i) {
      classes[i] = MemoryClass{
          MemoryPropertyFlags(from_native(static_cast<VkMemoryPropertyFlagBits>(
              native.memoryTypes[i].propertyFlags))),
          native.memoryTypes[i].heapIndex};
    }
    std::array<MemoryHeap, max_heaps> heaps{};
    for (std::uint32_t i = 0; i < heap_count; ++i) {
      heaps[i] = MemoryHeap{native.memoryHeaps[i].size,
                            MemoryHeapFlags(from_native(static_cast<VkMemoryHeapFlagBits>(
                                native.memoryHeaps[i].flags)))};
    }
    *this =
        DeviceMemoryProperties{std::span<const MemoryClass>{classes.data(), class_count},
                               std::span<const MemoryHeap>{heaps.data(), heap_count}};
  }

  /**
   *@brief Build from the first entries of the given classes and heaps
   *
   *@pre @p classes and @p heaps fit within max_classes and max_heaps
   */
  constexpr DeviceMemoryProperties(std::span<const MemoryClass> classes,
                                   std::span<const MemoryHeap> heaps) PF_NOEXCEPT
    : m_class_count(static_cast<std::uint32_t>(classes.size())),
      m_heap_count(static_cast<std::uint32_t>(heaps.size())) {
    PF_REQUIRE(classes.size() <= max_classes, "too many memory classes");
    PF_REQUIRE(heaps.size() <= max_heaps, "too many memory heaps");
    for (std::size_t i = 0; i < classes.size(); ++i) {
      m_classes[i] = classes[i];
    }
    for (std::size_t i = 0; i < heaps.size(); ++i) {
      m_heaps[i] = heaps[i];
    }
  }

  [[nodiscard]] constexpr std::uint32_t
  class_count() const PF_NOEXCEPT {
    return m_class_count;
  }

  /**
   *@brief Memory type at @p index
   *
   *@pre @p index is less than class_count()
   */
  [[nodiscard]] constexpr MemoryClass
  memory_class(std::uint32_t index) const PF_NOEXCEPT {
    PF_REQUIRE(index < m_class_count, "memory class index out of range");
    return m_classes[index];
  }

  [[nodiscard]] constexpr std::uint32_t
  heap_count() const PF_NOEXCEPT {
    return m_heap_count;
  }

  /**
   *@brief Memory heap at @p index
   *
   *@pre @p index is less than heap_count()
   */
  [[nodiscard]] constexpr MemoryHeap
  heap(std::uint32_t index) const PF_NOEXCEPT {
    PF_REQUIRE(index < m_heap_count, "memory heap index out of range");
    return m_heaps[index];
  }

private:
  std::uint32_t m_class_count{0};
  std::uint32_t m_heap_count{0};
  std::array<MemoryClass, max_classes> m_classes{};
  std::array<MemoryHeap, max_heaps> m_heaps{};
};

/**
 *@brief First memory class whose properties include all of @p required, if any
 *
 * Returns the first index whose class flags are a superset of @p required;
 * returns std::nullopt when no class satisfies them.
 *
 *@param properties memory properties to search
 *@param required property bits every candidate class must have
 *@return index of the first matching memory class, or std::nullopt when no
 * class satisfies @p required
 */
[[nodiscard]] constexpr std::optional<std::uint32_t>
find_class(const DeviceMemoryProperties& properties,
           MemoryPropertyFlags required) PF_NOEXCEPT;

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] constexpr std::optional<std::uint32_t>
find_class(const DeviceMemoryProperties& properties,
           MemoryPropertyFlags required) PF_NOEXCEPT {
  for (std::uint32_t i = 0; i < properties.class_count(); ++i) {
    const auto flags = properties.memory_class(i).flags() & required;
    if (flags == required) {
      return i;
    }
  }
  return std::nullopt;
}

} // namespace pf::gpu
