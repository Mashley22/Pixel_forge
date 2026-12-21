module;

#include <cstddef>
#include <cstdint>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:types;

namespace pf::gpu::detail {
class QueueAccess;
}

export namespace pf::gpu {

/**
 *@brief Queue capabilities used for family selection
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit VkQueueFlags
enum class QueueFlag : std::uint32_t {
  NONE = 0,
  GRAPHICS = VK_QUEUE_GRAPHICS_BIT,
  COMPUTE = VK_QUEUE_COMPUTE_BIT,
};

[[nodiscard]] constexpr QueueFlag
operator|(QueueFlag lhs, QueueFlag rhs) PF_NOEXCEPT {
  return static_cast<QueueFlag>(static_cast<std::uint32_t>(lhs) |
                                static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] constexpr bool
has_flag(QueueFlag flags, QueueFlag flag) PF_NOEXCEPT {
  return (static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(flag)) != 0;
}

/**
 *@brief Queue family properties, mirroring VkQueueFamilyProperties
 */
class QueueFamilyProperties {
public:
  static constexpr std::size_t max_count = 32;

  constexpr QueueFamilyProperties() PF_NOEXCEPT = default;

  constexpr QueueFamilyProperties(QueueFlag flags, std::uint32_t count) PF_NOEXCEPT
    : m_queue_flags(flags),
      m_queue_count(count) {}

  [[nodiscard]] constexpr QueueFlag
  queue_flags() const PF_NOEXCEPT {
    return m_queue_flags;
  }

  [[nodiscard]] constexpr std::uint32_t
  queue_count() const PF_NOEXCEPT {
    return m_queue_count;
  }

private:
  QueueFlag m_queue_flags{QueueFlag::NONE};
  std::uint32_t m_queue_count{0};
};

/**
 *@brief Non-owning handle to a device queue
 */
class Queue {
public:
  constexpr Queue() PF_NOEXCEPT = default;

  [[nodiscard]] constexpr VkQueue
  native_handle() const PF_NOEXCEPT {
    return m_handle;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_handle == VK_NULL_HANDLE;
  }

private:
  friend class detail::QueueAccess;

  explicit constexpr Queue(VkQueue handle) PF_NOEXCEPT : m_handle(handle) {}

  VkQueue m_handle{VK_NULL_HANDLE};
};

} // namespace pf::gpu

namespace pf::gpu::detail {

class QueueAccess {
public:
  [[nodiscard]] static constexpr Queue
  make(VkQueue handle) PF_NOEXCEPT {
    return Queue{handle};
  }
};

[[nodiscard]] constexpr QueueFamilyProperties
from_native(const VkQueueFamilyProperties& properties) PF_NOEXCEPT {
  return QueueFamilyProperties{static_cast<QueueFlag>(properties.queueFlags),
                               properties.queueCount};
}

} // namespace pf::gpu::detail
