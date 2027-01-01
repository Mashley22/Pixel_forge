module;

#include <cstddef>
#include <cstdint>
#include <tuple>
#include <type_traits>
#include <utility>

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
 * Records one input_type per entry of @p Bindings; binding numbers and
 * access flags are available at compile time from @p Bindings.
 * Must not outlive the pool or the buffers bound into it. A pool reset()
 * invalidates every carved Binder; carve a new one before binding or
 * dispatching again.
 */
template <ShaderBindings_c auto Bindings = default_storage_bindings>
class Binder {
  static constexpr std::size_t binding_count = Bindings.size();
  using storage_types = typename std::remove_cvref_t<decltype(Bindings)>::input_types;

public:
  /**
   *@brief Borrow the descriptor set at @p index from @p pool
   *
   *@pre @p index is less than the pool's set count
   */
  template <std::size_t N>
  explicit Binder(const BinderPool<N>& pool, std::size_t index = 0) {
    PF_REQUIRE(index < pool.count(), "descriptor set index is out of range");
    m_device = pool.native_device();
    m_set = pool.native_set(index);
  }

  ~Binder() PF_NOEXCEPT = default;

  Binder(const Binder&) PF_NOEXCEPT = delete;
  Binder&
  operator=(const Binder&) PF_NOEXCEPT = delete;

  Binder(Binder&& other) PF_NOEXCEPT : m_device(other.m_device),
                                       m_set(other.m_set),
                                       m_storage(std::move(other.m_storage)) {
    other.reset_();
  }

  Binder&
  operator=(Binder&& other) PF_NOEXCEPT {
    if (this != &other) {
      m_device = other.m_device;
      m_set = other.m_set;
      m_storage = std::move(other.m_storage);
      other.reset_();
    }
    return *this;
  }

  /**
   *@brief Bind @p buffer to the binding at @p index in @p Bindings
   *
   *@pre @p index is less than the Bindings size
   */
  void
  update(const Buffer& buffer, std::size_t index) {
    update(StorageBuffer{&buffer}, index);
  }

  /**
   *@brief Bind the region described by @p storage to the binding at @p index
   * in @p Bindings
   *
   *@pre @p index is less than the Bindings size
   */
  void
  update(const StorageBuffer& storage, std::size_t index) {
    PF_REQUIRE(index < binding_count, "binding index is out of range");
    std::uint32_t dst_binding = 0;
    Bindings.visit(index, [&](const auto& desc) { dst_binding = desc.binding; });
    const VkDescriptorBufferInfo buffer_info{.buffer = storage.buffer()->native_buffer(),
                                             .offset = storage.offset_bytes(),
                                             .range = storage.size_bytes()};
    const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                     .pNext = nullptr,
                                     .dstSet = m_set,
                                     .dstBinding = dst_binding,
                                     .dstArrayElement = 0,
                                     .descriptorCount = 1,
                                     .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                     .pImageInfo = nullptr,
                                     .pBufferInfo = &buffer_info,
                                     .pTexelBufferView = nullptr};
    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
    store_input_<0>(index, storage);
  }

  [[nodiscard]] constexpr bool
  is_bound(std::size_t index) const PF_NOEXCEPT {
    return is_bound_at<0>(index);
  }

  template <std::size_t I>
  [[nodiscard]] constexpr const auto&
  storage() const PF_NOEXCEPT {
    static_assert(I < binding_count, "binding index is out of range");
    return std::get<I>(m_storage);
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
  template <std::size_t I>
  void
  store_input_(std::size_t index, const StorageBuffer& storage) {
    if constexpr (I < binding_count) {
      if (index == I) {
        using input_type = std::tuple_element_t<I, storage_types>;
        if constexpr (std::is_assignable_v<input_type&, const StorageBuffer&>) {
          std::get<I>(m_storage) = storage;
        }
        return;
      }
      store_input_<I + 1>(index, storage);
    }
  }

  template <std::size_t I>
  [[nodiscard]] constexpr bool
  is_bound_at(std::size_t index) const PF_NOEXCEPT {
    if constexpr (I < binding_count) {
      if (index == I) {
        return !std::get<I>(m_storage).is_null();
      }
      return is_bound_at<I + 1>(index);
    }
    return false;
  }

  void
  reset_() PF_NOEXCEPT {
    m_device = VK_NULL_HANDLE;
    m_set = VK_NULL_HANDLE;
    m_storage = storage_types{};
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkDescriptorSet m_set{VK_NULL_HANDLE};
  storage_types m_storage{};
};

} // namespace pf::gpu
