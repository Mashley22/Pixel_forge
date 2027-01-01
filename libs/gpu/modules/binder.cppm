module;

#include <array>
#include <cstddef>
#include <cstdint>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:binder;

import PixelForge.core;
import :bindings;
import :binder_pool;
import :memory;
import :storage_buffer;

export namespace pf::gpu {

/**
 *@brief Borrowed handle to one descriptor set carved out of a BinderPool
 *
 * Records the StorageBuffer bound to each binding of @p Bindings; binding
 * access flags are available at compile time from @p Bindings. Must not
 * outlive the pool or the buffers bound into it.
 */
template <ShaderBindings_c auto Bindings = default_storage_bindings>
class Binder {
  static constexpr std::size_t binding_count = Bindings.size();

public:
  /**
   *@brief Borrow the descriptor set at @p index from @p pool
   */
  template <std::size_t N>
  explicit Binder(const BinderPool<N>& pool, std::size_t index = 0) PF_NOEXCEPT
    : m_device(pool.native_device()),
      m_set(pool.native_set(index)) {}

  /**
   *@brief Bind @p buffer to @p binding in this set
   */
  void
  update(const Buffer& buffer, std::uint32_t binding) PF_NOEXCEPT {
    update(StorageBuffer{&buffer}, binding);
  }

  /**
   *@brief Bind the region described by @p storage to @p binding in this set
   */
  void
  update(const StorageBuffer& storage, std::uint32_t binding) PF_NOEXCEPT {
    const VkDescriptorBufferInfo buffer_info{.buffer = storage.buffer()->native_buffer(),
                                             .offset = storage.offset_bytes(),
                                             .range = storage.size_bytes()};
    const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                     .pNext = nullptr,
                                     .dstSet = m_set,
                                     .dstBinding = binding,
                                     .dstArrayElement = 0,
                                     .descriptorCount = 1,
                                     .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                     .pImageInfo = nullptr,
                                     .pBufferInfo = &buffer_info,
                                     .pTexelBufferView = nullptr};
    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
    record_(storage, binding);
  }

  [[nodiscard]] constexpr bool
  is_bound(std::uint32_t binding) const PF_NOEXCEPT {
    for (std::size_t i = 0; i < binding_count; ++i) {
      if (Bindings[i].binding == binding) {
        return !m_storage[i].is_null();
      }
    }
    return false;
  }

  [[nodiscard]] constexpr StorageBuffer
  storage(std::uint32_t binding) const PF_NOEXCEPT {
    for (std::size_t i = 0; i < binding_count; ++i) {
      if (Bindings[i].binding == binding) {
        return m_storage[i];
      }
    }
    return StorageBuffer{};
  }

  [[nodiscard]] constexpr VkDescriptorSet
  native_set() const PF_NOEXCEPT {
    return m_set;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_set == VK_NULL_HANDLE;
  }

private:
  void
  record_(const StorageBuffer& storage, std::uint32_t binding) PF_NOEXCEPT {
    for (std::size_t i = 0; i < binding_count; ++i) {
      if (Bindings[i].binding == binding) {
        m_storage[i] = storage;
        return;
      }
    }
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkDescriptorSet m_set{VK_NULL_HANDLE};
  std::array<StorageBuffer, binding_count> m_storage{};
};

} // namespace pf::gpu
