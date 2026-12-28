module;

#include <cstdint>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:storage_buffer;

import :memory;

export namespace pf::gpu {

/**
 *@brief Non-owning view of a region of a Buffer
 *
 * The referenced Buffer must outlive this view.
 */
class StorageBuffer {
public:
  constexpr StorageBuffer() PF_NOEXCEPT = default;

  explicit constexpr StorageBuffer(PF_LIFETIMEBOUND const Buffer* buffer,
                                   std::uint64_t size_bytes = VK_WHOLE_SIZE,
                                   std::uint64_t offset_bytes = 0) PF_NOEXCEPT
    : m_buffer(buffer),
      m_size_bytes(size_bytes),
      m_offset_bytes(offset_bytes) {}

  [[nodiscard]] constexpr const Buffer*
  buffer() const PF_NOEXCEPT {
    return m_buffer;
  }

  [[nodiscard]] constexpr std::uint64_t
  size_bytes() const PF_NOEXCEPT {
    return m_size_bytes;
  }

  [[nodiscard]] constexpr std::uint64_t
  offset_bytes() const PF_NOEXCEPT {
    return m_offset_bytes;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_buffer == nullptr;
  }

private:
  const Buffer* m_buffer{nullptr};
  std::uint64_t m_size_bytes{0};
  std::uint64_t m_offset_bytes{0};
};

} // namespace pf::gpu
