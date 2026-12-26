module;

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:memory;

import PixelForge.core;
import :device;
import :instance;
import :sync;
import :command;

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
 *@brief Ways the device can use a buffer, mirroring VkBufferUsageFlagBits
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit VkBufferUsageFlags
enum class BufferUsageFlagBits : std::uint32_t {
  None = 0,
  TransferSrc = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
  TransferDst = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
  UniformTexelBuffer = VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT,
  StorageTexelBuffer = VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT,
  UniformBuffer = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
  StorageBuffer = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
  IndexBuffer = VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
  VertexBuffer = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
  IndirectBuffer = VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
  ConditionalRenderingExt = VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT,
  ShaderBindingTableKhr = VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR,
  TransformFeedbackBufferExt = VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT,
  TransformFeedbackCounterBufferExt =
      VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_COUNTER_BUFFER_BIT_EXT,
  VideoDecodeSrcKhr = VK_BUFFER_USAGE_VIDEO_DECODE_SRC_BIT_KHR,
  VideoDecodeDstKhr = VK_BUFFER_USAGE_VIDEO_DECODE_DST_BIT_KHR,
  VideoEncodeDstKhr = VK_BUFFER_USAGE_VIDEO_ENCODE_DST_BIT_KHR,
  VideoEncodeSrcKhr = VK_BUFFER_USAGE_VIDEO_ENCODE_SRC_BIT_KHR,
  AccelerationStructureBuildInputReadOnlyKhr =
      VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
  AccelerationStructureStorageKhr =
      VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR,
  ShaderDeviceAddress = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
  MicromapBuildInputReadOnlyExt = VK_BUFFER_USAGE_MICROMAP_BUILD_INPUT_READ_ONLY_BIT_EXT,
  MicromapStorageExt = VK_BUFFER_USAGE_MICROMAP_STORAGE_BIT_EXT,
  SamplerDescriptorBufferExt = VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT,
  ResourceDescriptorBufferExt = VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT,
  PushDescriptorsDescriptorBufferExt =
      VK_BUFFER_USAGE_PUSH_DESCRIPTORS_DESCRIPTOR_BUFFER_BIT_EXT,
  DescriptorHeapExt = VK_BUFFER_USAGE_DESCRIPTOR_HEAP_BIT_EXT,
  TileMemoryQcom = VK_BUFFER_USAGE_TILE_MEMORY_BIT_QCOM,
};

// NOLINTNEXTLINE(readability-identifier-naming)
using BufferUsageFlags = pf::Flag<BufferUsageFlagBits>;

/**
 *@brief Convert a native Vulkan buffer-usage bit into BufferUsageFlagBits
 */
[[nodiscard]] constexpr BufferUsageFlagBits
from_native(VkBufferUsageFlagBits bit) PF_NOEXCEPT {
  return static_cast<BufferUsageFlagBits>(bit);
}

/**
 *@brief Convert a BufferUsageFlagBits bit into its native Vulkan value
 */
[[nodiscard]] constexpr VkBufferUsageFlagBits
to_native(BufferUsageFlagBits bit) PF_NOEXCEPT {
  return static_cast<VkBufferUsageFlagBits>(bit);
}

/**
 *@brief Convert BufferUsageFlags into a native Vulkan bit pattern
 *
 * No from_native counterpart exists for the whole flag set: VkQueueFlags and
 * VkBufferUsageFlags are both uint32_t, so the overloads would collide;
 * convert through BufferUsageFlagBits instead.
 */
[[nodiscard]] constexpr VkBufferUsageFlags
to_native(BufferUsageFlags flags) PF_NOEXCEPT {
  return to_native(static_cast<BufferUsageFlagBits>(flags.val()));
}

/**
 *@brief Buffer creation parameters
 */
struct BufferDesc {
  std::uint64_t size_bytes{0};
  BufferUsageFlags use{BufferUsageFlagBits::None};
};

/**
 *@brief A memory class: the properties of an allocation placed through it,
 * the heap it allocates from, and its index in the owning device's class
 * list, mirroring VkMemoryType
 *
 * The index is what VkMemoryAllocateInfo::memoryTypeIndex accepts; it is the
 * class's position in the DeviceMemoryProperties list that enumerated it.
 */
class MemoryClass {
public:
  constexpr MemoryClass() PF_NOEXCEPT : m_flags(MemoryPropertyFlagBits::None) {}

  constexpr MemoryClass(MemoryPropertyFlags flags,
                        std::uint32_t heap_index,
                        std::uint32_t index = 0) PF_NOEXCEPT : m_flags(flags),
                                                               m_heap_index(heap_index),
                                                               m_index(index) {}

  [[nodiscard]] constexpr MemoryPropertyFlags
  flags() const PF_NOEXCEPT {
    return m_flags;
  }

  [[nodiscard]] constexpr std::uint32_t
  heap_index() const PF_NOEXCEPT {
    return m_heap_index;
  }

  [[nodiscard]] constexpr std::uint32_t
  index() const PF_NOEXCEPT {
    return m_index;
  }

private:
  MemoryPropertyFlags m_flags;
  std::uint32_t m_heap_index{0};
  std::uint32_t m_index{0};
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
          native.memoryTypes[i].heapIndex,
          i};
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
   * Each class's index is its position in this list.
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
      m_classes[i] = MemoryClass{
          classes[i].flags(), classes[i].heap_index(), static_cast<std::uint32_t>(i)};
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
   *@brief Memory class at @p index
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
 *@brief Set of permitted memory class indices
 */
using memory_class_bits_t = std::bitset<DeviceMemoryProperties::max_classes>;

/**
 *@brief Bit set allowing every memory class index
 */
constexpr memory_class_bits_t all_classes{~std::uint64_t{0}};

/**
 *@brief First memory class whose properties include all of @p required, if any
 *
 * Returns the first class whose flags are a superset of @p required and
 * whose index is set in @p allowed_classes; returns std::nullopt when no
 * class satisfies them.
 *
 *@param properties memory properties to search
 *@param required property bits every candidate class must have
 *@param allowed_classes set of permitted class indices, e.g. from
 * VkMemoryRequirements::memoryTypeBits
 *@return the first matching memory class, or std::nullopt when no class
 * satisfies the constraints
 */
[[nodiscard]] constexpr std::optional<MemoryClass>
find_class(const DeviceMemoryProperties& properties,
           MemoryPropertyFlags required,
           memory_class_bits_t allowed_classes = all_classes) PF_NOEXCEPT;

/**
 *@brief Best memory class for host-to-device staging copies
 *
 * Prefers uncached host-visible coherent memory (write-combined, avoids host
 * cache pollution), then unified coherent+cached memory, then uncached
 * non-coherent memory, then cached non-coherent memory. Returns std::nullopt
 * when no class in @p allowed_classes is host visible.
 *
 *@param properties memory properties to search
 *@param allowed_classes set of permitted class indices, e.g. from
 * VkMemoryRequirements::memoryTypeBits
 */
[[nodiscard]] constexpr std::optional<MemoryClass>
find_upload_staging_class(const DeviceMemoryProperties& properties,
                          memory_class_bits_t allowed_classes = all_classes) PF_NOEXCEPT;

/**
 *@brief Best memory class for device-to-host staging copies
 *
 * Prefers host-visible cached memory for read-back (non-coherent with
 * explicit invalidate(), or unified coherent+cached), then falls back to
 * uncached host-visible coherent memory and any other host-visible class.
 * Returns std::nullopt when no class in @p allowed_classes is host visible.
 *
 *@param properties memory properties to search
 *@param allowed_classes set of permitted class indices, e.g. from
 * VkMemoryRequirements::memoryTypeBits
 */
[[nodiscard]] constexpr std::optional<MemoryClass>
find_download_staging_class(const DeviceMemoryProperties& properties,
                            memory_class_bits_t allowed_classes = all_classes)
    PF_NOEXCEPT;

/**
 *@brief Memory a resource needs: allocation size, permitted memory classes,
 * and binding offset alignment, mirroring the usable parts of
 * VkMemoryRequirements
 */
struct MemoryRequirements {
  std::uint64_t size_bytes{0};
  memory_class_bits_t class_index_bits{};
  std::uint64_t alignment_bytes{1};
};

class Buffer;

/**
 *@brief Owning handle to a Vulkan device memory allocation
 *
 * Reserves memory through the first memory class satisfying the requested
 * properties and class mask, or through a class selected by the caller. The
 * owner is singular and the handle may be moved; destruction frees the memory
 * and must not overlap device execution that still uses it. The reservation
 * must not outlive the logical device it was created on.
 *
 * A host-visible reservation maps its entire allocation once and owns that
 * mapping for its lifetime; bound Buffers expose views into it through map().
 * The reservation must outlive every Buffer bound to it, including any with a
 * live view.
 */
class Reservation {
public:
  /**
   *@brief Reservation parameters
   */
  struct Desc {
    std::uint64_t size_bytes{0};
    MemoryPropertyFlags memory{MemoryPropertyFlagBits::None};
    memory_class_bits_t class_index_bits{all_classes};
  };

  /**
   *@brief Reserve device memory on @p device
   *
   * Throws Exception when no memory class satisfies the requested properties.
   *
   *@pre @p device is not null and the size is positive
   *@param device logical device to reserve memory on
   *@param desc allocation size, required memory properties, and permitted
   * class indices
   */
  explicit Reservation(const LogicalDevice& device, const Desc& desc)
    : m_device(device.native_handle()),
      m_non_coherent_atom_size(
          device.physical().properties().limits().non_coherent_atom_size()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(desc.size_bytes > 0, "reservation size is zero");

    const DeviceMemoryProperties properties{device.physical()};
    const auto found = find_class(properties, desc.memory, desc.class_index_bits);
    if (!found.has_value()) {
      throw Exception("no memory class satisfies the requested properties");
    }
    m_class = *found;
    PF_REQUIRE(
        (m_class.flags() & MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible))
                    .val() == 0 ||
            desc.size_bytes % m_non_coherent_atom_size == 0,
        "host-visible reservation size is not a multiple of "
        "nonCoherentAtomSize");
    allocate_(desc.size_bytes, m_class.index());
  }

  /**
   *@brief Reserve device memory through a caller-selected memory class
   *
   * Skips property matching when the memory class is already known, for
   * example from find_class() using a buffer's permitted class bits.
   *
   *@pre @p device is not null, @p size_bytes is positive, and @p memory_class
   * comes from @p device's DeviceMemoryProperties or find_class()
   *@param device logical device to reserve memory on
   *@param memory_class class to allocate through
   *@param size_bytes allocation size in bytes
   */
  explicit Reservation(const LogicalDevice& device,
                       const MemoryClass& memory_class,
                       std::uint64_t size_bytes)
    : m_device(device.native_handle()), m_class(memory_class),
      m_non_coherent_atom_size(
          device.physical().properties().limits().non_coherent_atom_size()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(size_bytes > 0, "reservation size is zero");
    PF_REQUIRE(
        (memory_class.flags() & MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible))
                    .val() == 0 ||
            size_bytes % m_non_coherent_atom_size == 0,
        "host-visible reservation size is not a multiple of "
        "nonCoherentAtomSize");
    allocate_(size_bytes, memory_class.index());
  }

  /**
   *@brief Unmap host-visible memory and release the allocation on destruction
   */
  ~Reservation() { release_(); }

  /**
   *@brief Non-copyable: a memory allocation has a single owner
   */
  Reservation(const Reservation&) PF_NOEXCEPT = delete;

  /**
   *@brief Non-copyable: a memory allocation has a single owner
   */
  Reservation&
  operator=(const Reservation&) PF_NOEXCEPT = delete;

  /**
   *@brief Move-construct from another reservation, leaving it empty
   */
  Reservation(Reservation&& other) PF_NOEXCEPT
    : m_device(other.m_device),
      m_memory(other.m_memory),
      m_allocation_size(other.m_allocation_size),
      m_mapped_base(other.m_mapped_base),
      m_class(other.m_class),
      m_non_coherent_atom_size(other.m_non_coherent_atom_size) {
    other.reset_();
  }

  /**
   *@brief Move-assign from another reservation, releasing any memory already
   * held
   */
  Reservation&
  operator=(Reservation&& other) PF_NOEXCEPT {
    if (this != &other) {
      release_();
      m_device = other.m_device;
      m_memory = other.m_memory;
      m_allocation_size = other.m_allocation_size;
      m_mapped_base = other.m_mapped_base;
      m_class = other.m_class;
      m_non_coherent_atom_size = other.m_non_coherent_atom_size;
      other.reset_();
    }
    return *this;
  }

  /**
   *@brief Allocation size in bytes
   */
  [[nodiscard]] constexpr std::uint64_t
  allocation_size() const PF_NOEXCEPT {
    return m_allocation_size;
  }

  [[nodiscard]] constexpr std::uint64_t
  non_coherent_atom_size() const PF_NOEXCEPT {
    return m_non_coherent_atom_size;
  }

  /**
   *@brief Raw Vulkan device memory handle
   */
  [[nodiscard]] VkDeviceMemory
  native_memory() const PF_NOEXCEPT {
    return m_memory;
  }

  /**
   *@brief Base of the whole-allocation host mapping
   *
   * Null for a null reservation or a reservation that is not host visible.
   * The pointer is valid until this reservation is destroyed, moved from, or
   * reassigned.
   */
  [[nodiscard]] std::byte*
  mapped_base() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return m_mapped_base;
  }

  /**
   *@brief The memory class the memory is reserved through
   *
   *@pre the reservation is not null
   */
  [[nodiscard]] MemoryClass
  memory_class() const PF_NOEXCEPT {
    PF_REQUIRE(!is_null(), "reservation handle is null");
    return m_class;
  }

  /**
   *@brief Create a buffer bound to a region of this reservation
   *
   *@pre this reservation and @p device are not null, and @p device is the
   * one this reservation was created on
   *@param device logical device that owns this reservation
   *@param desc size and usage of the buffer to create; it must fit in the
   * reservation at @p offset_bytes
   *@param offset_bytes offset into this reservation where the buffer starts
   */
  [[nodiscard]] Buffer
  commit(const LogicalDevice& device,
         const BufferDesc& desc,
         std::uint64_t offset_bytes = 0);

  /**
   *@brief Whether this handle owns no memory allocation
   */
  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return m_memory == VK_NULL_HANDLE;
  }

private:
  void
  allocate_(std::uint64_t size_bytes, std::uint32_t class_index) {
    VkMemoryAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocate_info.allocationSize = size_bytes;
    allocate_info.memoryTypeIndex = class_index;
    throw_on_failure(vkAllocateMemory(m_device, &allocate_info, nullptr, &m_memory));
    m_allocation_size = size_bytes;

    if ((m_class.flags() & MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible))
            .val() != 0) {
      void* address = nullptr;
      const VkResult result =
          vkMapMemory(m_device, m_memory, 0, VK_WHOLE_SIZE, 0, &address);
      if (result != VK_SUCCESS) {
        release_();
        throw_on_failure(result);
      }
      m_mapped_base = static_cast<std::byte*>(address);
    }
  }

  void
  release_() PF_NOEXCEPT {
    if (m_memory != VK_NULL_HANDLE) {
      if (m_mapped_base != nullptr) {
        vkUnmapMemory(m_device, m_memory);
      }
      vkFreeMemory(m_device, m_memory, nullptr);
    }
    reset_();
  }

  void
  reset_() PF_NOEXCEPT {
    m_memory = VK_NULL_HANDLE;
    m_allocation_size = 0;
    m_mapped_base = nullptr;
    m_class = MemoryClass{};
    m_non_coherent_atom_size = 1;
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkDeviceMemory m_memory{VK_NULL_HANDLE};
  std::uint64_t m_allocation_size{0};
  std::byte* m_mapped_base{nullptr};
  MemoryClass m_class{};
  std::uint64_t m_non_coherent_atom_size{1};
};

/**
 *@brief Owning handle to a Vulkan buffer
 *
 * Creates a buffer with the requested usage and no backing memory; bind() a
 * Reservation before the device uses it. bind() records the device memory
 * handle and its host mapping base for is_bound() and map(), but ownership of
 * both the memory and its mapping stays with the Reservation, which must
 * outlive the buffer. The owner is singular and the handle may be moved,
 * carrying a live host view to the new owner; destruction destroys the buffer
 * and must not overlap device execution that still uses it. The buffer must
 * not outlive the logical device it was created on.
 */
class Buffer {
public:
  // NOLINTNEXTLINE(readability-identifier-naming) — preserves Buffer::Desc
  using Desc = BufferDesc;

  /**
   *@brief Create a buffer on @p device
   *
   *@pre @p device is not null, the size is positive, and the usage is
   * non-empty
   *@param device logical device to create the buffer on
   *@param desc buffer size and device usage
   */
  explicit Buffer(const LogicalDevice& device, const Desc& desc)
    : m_device(device.native_handle()), m_size_bytes(desc.size_bytes), m_use(desc.use) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(desc.size_bytes > 0, "buffer size is zero");
    PF_REQUIRE(desc.use.val() != 0, "buffer usage is empty");

    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = desc.size_bytes;
    buffer_info.usage = to_native(desc.use);
    throw_on_failure(vkCreateBuffer(m_device, &buffer_info, nullptr, &m_buffer));

    VkMemoryRequirements native_requirements{};
    vkGetBufferMemoryRequirements(m_device, m_buffer, &native_requirements);
    m_requirements =
        MemoryRequirements{native_requirements.size,
                           memory_class_bits_t{native_requirements.memoryTypeBits},
                           native_requirements.alignment};
  }

  /**
   *@brief Destroy the buffer on destruction
   */
  ~Buffer() {
    if (m_buffer != VK_NULL_HANDLE) {
      vkDestroyBuffer(m_device, m_buffer, nullptr);
    }
  }

  /**
   *@brief Non-copyable: a Vulkan buffer has a single owner
   */
  Buffer(const Buffer&) PF_NOEXCEPT = delete;

  /**
   *@brief Non-copyable: a Vulkan buffer has a single owner
   */
  Buffer&
  operator=(const Buffer&) PF_NOEXCEPT = delete;

  /**
   *@brief Move-construct from another buffer, leaving it empty
   */
  Buffer(Buffer&& other) PF_NOEXCEPT : m_device(other.m_device),
                                       m_buffer(other.m_buffer),
                                       m_memory(other.m_memory),
                                       m_mapped_base(other.m_mapped_base),
                                       m_mapped(other.m_mapped),
                                       m_offset(other.m_offset),
                                       m_memory_class(other.m_memory_class),
                                       m_size_bytes(other.m_size_bytes),
                                       m_use(other.m_use),
                                       m_requirements(other.m_requirements) {
    other.m_buffer = VK_NULL_HANDLE;
    other.m_memory = VK_NULL_HANDLE;
    other.m_mapped_base = nullptr;
    other.m_mapped = nullptr;
    other.m_offset = 0;
    other.m_memory_class = MemoryClass{};
    other.m_size_bytes = 0;
    other.m_use = BufferUsageFlags(BufferUsageFlagBits::None);
    other.m_requirements = MemoryRequirements{};
  }

  /**
   *@brief Move-assign from another buffer, releasing any buffer already held
   */
  Buffer&
  operator=(Buffer&& other) PF_NOEXCEPT {
    if (this != &other) {
      if (m_buffer != VK_NULL_HANDLE) {
        vkDestroyBuffer(m_device, m_buffer, nullptr);
      }
      m_device = other.m_device;
      m_buffer = other.m_buffer;
      m_memory = other.m_memory;
      m_mapped_base = other.m_mapped_base;
      m_mapped = other.m_mapped;
      m_offset = other.m_offset;
      m_memory_class = other.m_memory_class;
      m_size_bytes = other.m_size_bytes;
      m_use = other.m_use;
      m_requirements = other.m_requirements;
      other.m_buffer = VK_NULL_HANDLE;
      other.m_memory = VK_NULL_HANDLE;
      other.m_mapped_base = nullptr;
      other.m_mapped = nullptr;
      other.m_offset = 0;
      other.m_memory_class = MemoryClass{};
      other.m_size_bytes = 0;
      other.m_use = BufferUsageFlags(BufferUsageFlagBits::None);
      other.m_requirements = MemoryRequirements{};
    }
    return *this;
  }

  /**
   *@brief Bind a region of a reservation as this buffer's backing memory
   *
   * A Vulkan buffer can be bound only once; is_bound() reports whether this
   * buffer has already been bound. bind() records the reservation's mapping
   * base, and map() covers this region only.
   *
   *@pre the buffer is not already bound, the buffer and reservation are not
   * null, @p offset_bytes is aligned to the buffer's memory requirements,
   * the region fits in the reservation, the reservation's memory class
   * is permitted for this buffer, and for host-visible reservations both
   * @p offset_bytes and the buffer size are multiples of nonCoherentAtomSize
   *@param reservation reservation to bind
   *@param offset_bytes offset into the reservation where the buffer starts
   */
  void
  bind(const Reservation& reservation, std::uint64_t offset_bytes = 0) {
    PF_REQUIRE(!is_bound(), "buffer is already bound to memory");
    PF_REQUIRE(!is_null(), "buffer handle is null");
    PF_REQUIRE(!reservation.is_null(), "reservation handle is null");
    PF_REQUIRE(offset_bytes <= reservation.allocation_size(),
               "buffer offset exceeds the reservation");
    PF_REQUIRE(m_requirements.size_bytes <= reservation.allocation_size() - offset_bytes,
               "buffer does not fit in the reservation at this offset");
    PF_REQUIRE(offset_bytes % m_requirements.alignment_bytes == 0,
               "buffer offset is not aligned to its memory requirements");
    const MemoryClass memory_class = reservation.memory_class();
    PF_REQUIRE(m_requirements.class_index_bits[memory_class.index()],
               "reservation memory class is not permitted for this buffer");
    if ((memory_class.flags() & MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible))
            .val() != 0) {
      const auto atom = reservation.non_coherent_atom_size();
      PF_REQUIRE(offset_bytes % atom == 0,
                 "host-visible buffer offset is not a multiple of "
                 "nonCoherentAtomSize");
      PF_REQUIRE(m_size_bytes % atom == 0 ||
                     offset_bytes + m_size_bytes == reservation.allocation_size(),
                 "host-visible buffer size is not a multiple of "
                 "nonCoherentAtomSize");
    }
    throw_on_failure(vkBindBufferMemory(
        m_device, m_buffer, reservation.native_memory(), offset_bytes));
    m_memory = reservation.native_memory();
    m_mapped_base = reservation.mapped_base();
    m_offset = offset_bytes;
    m_memory_class = memory_class;
  }

  /**
   *@brief Whether bind() has attached device memory to this buffer
   *
   * The recorded handle and mapping base are non-owning; the Reservation that
   * supplied them must outlive this buffer, which also holds its view state.
   */
  [[nodiscard]] bool
  is_bound() const PF_NOEXCEPT {
    return m_memory != VK_NULL_HANDLE;
  }

  /**
   *@brief Activate a host view over the buffer's region of the bound memory
   *
   * Returns a view over just the buffer's bytes inside the Reservation's
   * mapping, excluding any padding in the reservation. Sibling buffers bound
   * to the same reservation can hold views simultaneously. For memory without
   * HostCoherent, make writes device-visible with flush() and host-visible
   * device writes with invalidate().
   *
   *@pre the buffer is bound, its memory is host visible, and it is not
   * already mapped
   */
  [[nodiscard]] pf::Buffer
  map() PF_LIFETIMEBOUND {
    PF_REQUIRE(is_bound(), "buffer is not bound to memory");
    PF_REQUIRE((m_memory_class.flags() &
                MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible))
                       .val() != 0,
               "bound memory is not host visible");
    PF_REQUIRE(m_mapped == nullptr, "buffer memory is already mapped");

    PF_REQUIRE(m_mapped_base != nullptr, "reservation mapping is unavailable");
    m_mapped = m_mapped_base + m_offset;
    return pf::Buffer{.data = m_mapped, .size = static_cast<std::size_t>(m_size_bytes)};
  }

  /**
   *@brief Release this buffer's host view
   *
   * The Reservation owns the underlying Vulkan mapping and remains mapped.
   *
   *@pre the buffer is bound and its memory is mapped
   */
  void
  unmap() PF_NOEXCEPT {
    PF_REQUIRE(is_bound(), "buffer is not bound to memory");
    PF_REQUIRE(m_mapped != nullptr, "buffer memory is not mapped");
    m_mapped = nullptr;
  }

  /**
   *@brief Whether this buffer has a live host mapping
   */
  [[nodiscard]] bool
  is_host_mapped() const PF_NOEXCEPT {
    return m_mapped != nullptr;
  }

  /**
   *@brief The live host mapping of this buffer
   *
   *@pre the buffer is host mapped
   */
  [[nodiscard]] pf::Buffer
  host_mapping() const {
    PF_REQUIRE(is_host_mapped(), "buffer is not host mapped");
    return pf::Buffer{.data = m_mapped, .size = static_cast<std::size_t>(m_size_bytes)};
  }

  /**
   *@brief Make mapped host writes available to the device
   *
   * Necessary for memory without HostCoherent; unnecessary for host-coherent memory.
   *
   *@pre the buffer memory is mapped
   */
  void
  flush() {
    PF_REQUIRE(m_mapped != nullptr, "buffer memory is not mapped");

    if ((m_memory_class.flags() &
         MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent))
            .val() == 0) {
      const VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                                      nullptr,
                                      m_memory,
                                      m_offset,
                                      m_size_bytes};
      throw_on_failure(vkFlushMappedMemoryRanges(m_device, 1, &range));
    }
  }

  /**
   *@brief Make device writes visible to the mapped host range
   *
   * Necessary for memory without HostCoherent; unnecessary but legal for
   * host-coherent memory.
   *
   *@pre the buffer memory is mapped
   */
  void
  invalidate() {
    PF_REQUIRE(m_mapped != nullptr, "buffer memory is not mapped");

    if ((m_memory_class.flags() &
         MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent))
            .val() == 0) {
      const VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                                      nullptr,
                                      m_memory,
                                      m_offset,
                                      m_size_bytes};
      throw_on_failure(vkInvalidateMappedMemoryRanges(m_device, 1, &range));
    }
  }

  /**
   *@brief Buffer size in bytes
   */
  [[nodiscard]] constexpr std::uint64_t
  size_bytes() const PF_NOEXCEPT {
    return m_size_bytes;
  }

  /**
   *@brief Device usage this buffer was created with
   */
  [[nodiscard]] constexpr BufferUsageFlags
  usage() const PF_NOEXCEPT {
    return m_use;
  }

  /**
   *@brief Raw Vulkan buffer handle
   */
  [[nodiscard]] VkBuffer
  native_buffer() const PF_NOEXCEPT {
    return m_buffer;
  }

  /**
   *@brief Memory the buffer needs: allocation size and permitted classes
   */
  [[nodiscard]] constexpr MemoryRequirements
  memory_requirements() const PF_NOEXCEPT {
    return m_requirements;
  }

  /**
   *@brief Whether this handle owns no Vulkan buffer
   */
  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return m_buffer == VK_NULL_HANDLE;
  }

private:
  VkDevice m_device{VK_NULL_HANDLE};
  VkBuffer m_buffer{VK_NULL_HANDLE};
  VkDeviceMemory m_memory{VK_NULL_HANDLE};
  std::byte* m_mapped_base{nullptr};
  std::byte* m_mapped{nullptr};
  std::uint64_t m_offset{0};
  MemoryClass m_memory_class{};
  std::uint64_t m_size_bytes{0};
  BufferUsageFlags m_use{BufferUsageFlagBits::None};
  MemoryRequirements m_requirements{};
};

/**
 *@brief Record and submit a one-shot copy from @p source into @p destination
 *
 * Signals @p signal when the copy completes and returns the issued value
 * without waiting for it.
 *
 *@pre @p dispatcher is not null and no command buffer in it is pending
 * execution, @p signal is not null, @p source was created with TransferSrc
 * usage, @p destination was created with TransferDst usage, and @p size_bytes
 * fits within both buffers
 *@param dispatcher command dispatcher to record and submit the copy with
 *@param signal timeline semaphore the copy signals on completion
 *@param source buffer to read from
 *@param destination buffer to write into
 *@param size_bytes number of bytes to copy from offset zero in both buffers
 *@return value @p signal reaches when the copy completes
 */
[[nodiscard]] TimelineSemaphore::ticket_t
copy_buffer(CommandDispatcher<1>& dispatcher,
            const TimelineSemaphore& signal,
            const Buffer& source,
            const Buffer& destination,
            std::uint64_t size_bytes);

/**
 *@brief Copy @p bytes into a device buffer through @p staging
 *
 * Writes @p bytes into the staging buffer's mapping, then submits one
 * one-shot command buffer from @p dispatcher that copies the staging buffer
 * into @p destination, signaling @p signal at a value issued from it when
 * the copy completes and waiting for that value before returning. Only this
 * submission is waited on, not everything else the queue is running, and
 * the caller may reuse or unmap @p staging as soon as the call returns.
 * The caller owns @p staging and its backing memory and may reuse them
 * across calls.
 *
 *@pre @p dispatcher is not null and no command buffer in it is pending
 * execution, @p signal is not null, @p staging is not null, is host mapped,
 * was created with TransferSrc usage, and is at least as large as @p bytes,
 * @p destination is not null, has bound memory covering its size, and was
 * created with TransferDst usage, and @p bytes is non-empty and no larger
 * than the destination buffer
 *@param dispatcher command dispatcher to record and submit the staging copy
 * with
 *@param signal timeline semaphore the copy signals on completion
 *@param staging caller-owned, host-mapped staging buffer to write @p bytes
 * into
 *@param destination device buffer to write into
 *@param bytes payload to copy into @p destination
 *@return value @p signal reached when the copy completed; it is already
 *         reached when the call returns, and waiting on it again is
 *         immediate
 */
[[nodiscard]] TimelineSemaphore::ticket_t
upload(CommandDispatcher<1>& dispatcher,
       const TimelineSemaphore& signal,
       Buffer& staging,
       const Buffer& destination,
       pf::BufferView bytes);

/**
 *@brief Copy bytes out of a device buffer through @p staging
 *
 * Submits one one-shot command buffer from @p dispatcher that copies
 * @p source into the staging buffer, signaling @p signal at a value issued
 * from it when the copy completes and waiting for that value before copying
 * @p out.size() of the staging mapping into @p out. Only this submission
 * is waited on, not everything else the queue is running, and the caller
 * may reuse or unmap @p staging as soon as the call returns. The caller
 * owns @p staging and its backing memory and may reuse them across
 * calls.
 *
 *@pre @p dispatcher is not null and no command buffer in it is pending
 * execution, @p signal is not null, @p staging is not null, is host mapped,
 * was created with TransferDst usage, and is at least as large as @p out,
 * @p source is not null, has bound memory covering its size, and was created
 * with TransferSrc usage, and @p out is non-empty and no larger than the
 * source buffer
 *@param dispatcher command dispatcher to record and submit the staging copy
 * with
 *@param signal timeline semaphore the copy signals on completion
 *@param staging caller-owned, host-mapped staging buffer to read @p out
 * from
 *@param source device buffer to read from
 *@param out storage filled with the buffer's bytes
 *@return value @p signal reached when the copy completed; it is already
 *         reached when the call returns, and waiting on it again is
 *         immediate
 */
[[nodiscard]] std::uint64_t
download(CommandDispatcher<1>& dispatcher,
         const TimelineSemaphore& signal,
         Buffer& staging,
         const Buffer& source,
         pf::Buffer out);

} // namespace pf::gpu

namespace pf::gpu {

Buffer
Reservation::commit(const LogicalDevice& device,
                    const BufferDesc& desc,
                    std::uint64_t offset_bytes) {
  PF_REQUIRE(!is_null(), "reservation handle is null");
  PF_REQUIRE(!device.is_null(), "logical device handle is null");
  PF_REQUIRE(device.native_handle() == m_device,
             "logical device does not own this reservation");
  Buffer buffer{device, desc};
  buffer.bind(*this, offset_bytes);
  return buffer;
}

[[nodiscard]] constexpr std::optional<MemoryClass>
find_class(const DeviceMemoryProperties& properties,
           MemoryPropertyFlags required,
           memory_class_bits_t allowed_classes) PF_NOEXCEPT {
  for (std::uint32_t i = 0; i < properties.class_count(); ++i) {
    if (!allowed_classes[i]) {
      continue;
    }
    const auto flags = properties.memory_class(i).flags() & required;
    if (flags == required) {
      return properties.memory_class(i);
    }
  }
  return std::nullopt;
}

[[nodiscard]] constexpr std::optional<MemoryClass>
find_class_excluding(const DeviceMemoryProperties& properties,
                     MemoryPropertyFlags required,
                     MemoryPropertyFlags excluded,
                     memory_class_bits_t allowed_classes) PF_NOEXCEPT {
  for (std::uint32_t i = 0; i < properties.class_count(); ++i) {
    if (!allowed_classes[i]) {
      continue;
    }
    const auto flags = properties.memory_class(i).flags();
    if ((flags & required) == required && (flags & excluded).val() == 0u) {
      return properties.memory_class(i);
    }
  }
  return std::nullopt;
}

[[nodiscard]] constexpr std::optional<MemoryClass>
find_upload_staging_class(const DeviceMemoryProperties& properties,
                          memory_class_bits_t allowed_classes) PF_NOEXCEPT {
  constexpr MemoryPropertyFlags visible{MemoryPropertyFlagBits::HostVisible};
  constexpr MemoryPropertyFlags coherent{MemoryPropertyFlagBits::HostCoherent};
  constexpr MemoryPropertyFlags cached{MemoryPropertyFlagBits::HostCached};

  if (const auto found =
          find_class_excluding(properties, visible | coherent, cached, allowed_classes)) {
    return found;
  }
  if (const auto found =
          find_class(properties, visible | coherent | cached, allowed_classes)) {
    return found;
  }
  if (const auto found =
          find_class_excluding(properties, visible, cached, allowed_classes)) {
    return found;
  }
  return find_class(properties, visible | cached, allowed_classes);
}

[[nodiscard]] constexpr std::optional<MemoryClass>
find_download_staging_class(const DeviceMemoryProperties& properties,
                            memory_class_bits_t allowed_classes) PF_NOEXCEPT {
  constexpr MemoryPropertyFlags visible{MemoryPropertyFlagBits::HostVisible};
  constexpr MemoryPropertyFlags coherent{MemoryPropertyFlagBits::HostCoherent};
  constexpr MemoryPropertyFlags cached{MemoryPropertyFlagBits::HostCached};

  if (const auto found =
          find_class_excluding(properties, visible | cached, coherent, allowed_classes)) {
    return found;
  }
  if (const auto found =
          find_class(properties, visible | coherent | cached, allowed_classes)) {
    return found;
  }
  if (const auto found =
          find_class_excluding(properties, visible | coherent, cached, allowed_classes)) {
    return found;
  }
  return find_class(properties, visible, allowed_classes);
}

[[nodiscard]] TimelineSemaphore::ticket_t
copy_buffer(CommandDispatcher<1>& dispatcher,
            const TimelineSemaphore& signal,
            const Buffer& source,
            const Buffer& destination,
            std::uint64_t size_bytes) {
  PF_REQUIRE((destination.usage() & BufferUsageFlagBits::TransferDst).val() != 0);

  PF_REQUIRE((source.usage() & BufferUsageFlagBits::TransferSrc).val() != 0);

  dispatcher.reset();
  dispatcher.record([&](VkCommandBuffer command) {
    const VkBufferCopy region{0, 0, size_bytes};
    vkCmdCopyBuffer(
        command, source.native_buffer(), destination.native_buffer(), 1, &region);
  });

  const auto tickets =
      dispatcher.submit(std::span<const TimelineSemaphore, 1>{&signal, 1});

  return tickets[0];
}

[[nodiscard]] TimelineSemaphore::ticket_t
upload(CommandDispatcher<1>& dispatcher,
       const TimelineSemaphore& signal,
       Buffer& staging,
       const Buffer& destination,
       pf::BufferView bytes) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
  PF_REQUIRE(!destination.is_null(), "destination buffer handle is null");
  PF_REQUIRE(destination.is_bound(), "destination buffer is not bound to memory");
  PF_REQUIRE(bytes.size != 0, "upload payload is empty");
  PF_REQUIRE(static_cast<std::uint64_t>(bytes.size) <= destination.size_bytes(),
             "upload payload is larger than the destination buffer");
  PF_REQUIRE((destination.usage() & BufferUsageFlagBits::TransferDst).val() != 0,
             "destination buffer is not created with transfer destination usage");
  PF_REQUIRE(!staging.is_null(), "staging buffer handle is null");
  PF_REQUIRE(staging.is_host_mapped(), "staging buffer is not host mapped");
  PF_REQUIRE((staging.usage() & BufferUsageFlagBits::TransferSrc).val() != 0,
             "staging buffer is not created with transfer source usage");
  PF_REQUIRE(static_cast<std::uint64_t>(bytes.size) <= staging.size_bytes(),
             "upload payload is larger than the staging buffer");

  std::memcpy(staging.host_mapping().data, bytes.data, bytes.size);
  staging.flush();

  const TimelineSemaphore::ticket_t signal_value =
      copy_buffer(dispatcher, signal, staging, destination, bytes.size);

  signal.wait(signal_value);

  return signal_value;
}

[[nodiscard]] TimelineSemaphore::ticket_t
download(CommandDispatcher<1>& dispatcher,
         const TimelineSemaphore& signal,
         Buffer& staging,
         const Buffer& source,
         pf::Buffer out) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
  PF_REQUIRE(!source.is_null(), "source buffer handle is null");
  PF_REQUIRE(source.is_bound(), "source buffer is not bound to memory");
  PF_REQUIRE(out.size != 0, "download storage is empty");
  PF_REQUIRE(static_cast<std::uint64_t>(out.size) <= source.size_bytes(),
             "download storage is larger than the source buffer");
  PF_REQUIRE(
      (source.usage() & BufferUsageFlags(BufferUsageFlagBits::TransferSrc)).val() != 0,
      "source buffer is not created with transfer source usage");
  PF_REQUIRE(!staging.is_null(), "staging buffer handle is null");
  PF_REQUIRE(staging.is_host_mapped(), "staging buffer is not host mapped");
  PF_REQUIRE(
      (staging.usage() & BufferUsageFlags(BufferUsageFlagBits::TransferDst)).val() != 0,
      "staging buffer is not created with transfer destination usage");
  PF_REQUIRE(static_cast<std::uint64_t>(out.size) <= staging.size_bytes(),
             "download storage is larger than the staging buffer");

  const TimelineSemaphore::ticket_t signal_value =
      copy_buffer(dispatcher, signal, source, staging, out.size);

  signal.wait(signal_value);

  staging.invalidate();
  std::memcpy(out.data, staging.host_mapping().data, out.size);
  return signal_value;
}

} // namespace pf::gpu
