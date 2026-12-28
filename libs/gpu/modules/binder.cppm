module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:binder;

import PixelForge.core;
import :bindings;
import :device;
import :instance;
import :memory;
import :shader;
import :storage_buffer;

export namespace pf::gpu {

/**
 *@brief Owning handle to a descriptor pool and its fixed set of descriptor sets
 *
 * Mirrors CommandDispatcher: allocates N descriptor sets from one pool using
 * @p shader's descriptor set layout, reclaims them all with reset(), and
 * updates individual sets with update(). The binder must not outlive the
 * logical device or @p shader.
 */
template <std::size_t N = 1>
class Binder {
  static_assert(N > 0 && N <= std::numeric_limits<std::uint32_t>::max());

public:
  /**
   *@brief Create a descriptor pool and allocate N descriptor sets
   *
   *@pre @p device is not null and @p shader is not null
   */
  template <ShaderBindings_c auto Bindings>
  explicit Binder(const LogicalDevice& device, const Shader<Bindings>& shader)
    : m_device(device.native_handle()), m_layout(shader.native_descriptor_layout()),
      m_declares_binding(&Shader<Bindings>::declares_binding) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!shader.is_null(), "shader handle is null");

    try {
      const VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                           static_cast<std::uint32_t>(N) *
                                               shader.storage_bindings()};
      const VkDescriptorPoolCreateInfo pool_info{
          VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
          nullptr,
          0,
          static_cast<std::uint32_t>(N),
          1,
          &pool_size};
      throw_on_failure(vkCreateDescriptorPool(m_device, &pool_info, nullptr, &m_pool));
      allocate_();
    } catch (...) {
      destroy_();
      throw;
    }
  }

  ~Binder() { destroy_(); }

  Binder(const Binder&) PF_NOEXCEPT = delete;
  Binder&
  operator=(const Binder&) PF_NOEXCEPT = delete;

  Binder(Binder&& other) PF_NOEXCEPT : m_device(other.m_device),
                                       m_pool(other.m_pool),
                                       m_layout(other.m_layout),
                                       m_declares_binding(other.m_declares_binding),
                                       m_sets(other.m_sets) {
    other.reset_();
  }

  Binder&
  operator=(Binder&& other) PF_NOEXCEPT {
    if (this != &other) {
      destroy_();
      m_device = other.m_device;
      m_pool = other.m_pool;
      m_layout = other.m_layout;
      m_declares_binding = other.m_declares_binding;
      m_sets = other.m_sets;
      other.reset_();
    }
    return *this;
  }

  /**
   *@brief Reclaim and reallocate every descriptor set in this binder
   *
   *@pre the binder is not null
   */
  void
  reset() {
    PF_REQUIRE(!is_null(), "binder is null");
    throw_on_failure(vkResetDescriptorPool(m_device, m_pool, 0));
    allocate_();
  }

  /**
   *@brief Bind @p buffer to @p binding in the descriptor set at @p index
   *
   *@pre @p buffer is not null, is bound to memory, and has StorageBuffer
   * usage, @p binding is declared by the shader, and @p index is less than N
   */
  void
  update(const Buffer& buffer, std::uint32_t binding, std::size_t index) const {
    update(StorageBuffer{&buffer}, binding, index);
  }

  /**
   *@brief Bind the region described by @p storage to @p binding in the set
   * at @p index
   *
   *@pre @p storage is not null and its buffer is bound to memory with
   * StorageBuffer usage, @p storage's offset and size lie within its buffer,
   * @p binding is declared by the shader, and @p index is less than N
   */
  void
  update(const StorageBuffer& storage, std::uint32_t binding, std::size_t index) const {
    PF_REQUIRE(index < N, "descriptor set index is out of range");
    PF_REQUIRE(m_sets[index] != VK_NULL_HANDLE, "descriptor set handle is null");
    PF_REQUIRE(m_declares_binding != nullptr && m_declares_binding(binding),
               "descriptor binding is not declared by the shader");
    PF_REQUIRE(!storage.is_null(), "storage buffer handle is null");

    const Buffer& buffer = *storage.buffer();
    PF_REQUIRE(!buffer.is_null(), "buffer handle is null");
    PF_REQUIRE(buffer.is_bound(), "buffer is not bound to memory");
    PF_REQUIRE((buffer.usage() & BufferUsageFlagBits::StorageBuffer).val() != 0,
               "buffer is not created with storage buffer usage");
    PF_REQUIRE(storage.offset_bytes() < buffer.size_bytes(),
               "storage buffer offset is out of range");
    if (storage.size_bytes() != VK_WHOLE_SIZE) {
      PF_REQUIRE(storage.size_bytes() > 0 &&
                     storage.offset_bytes() + storage.size_bytes() <= buffer.size_bytes(),
                 "storage buffer size is out of range");
    }

    const VkDescriptorBufferInfo buffer_info{
        storage.buffer()->native_buffer(), storage.offset_bytes(), storage.size_bytes()};
    const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                     nullptr,
                                     m_sets[index],
                                     binding,
                                     0,
                                     1,
                                     VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                     nullptr,
                                     &buffer_info,
                                     nullptr};
    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
  }

  [[nodiscard]] constexpr VkDescriptorSet
  native_set(std::size_t index) const PF_NOEXCEPT {
    return m_sets[index];
  }

  [[nodiscard]] constexpr std::size_t
  count() const PF_NOEXCEPT {
    return N;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_pool == VK_NULL_HANDLE;
  }

private:
  void
  allocate_() {
    std::array<VkDescriptorSetLayout, N> layouts{};
    layouts.fill(m_layout);
    const VkDescriptorSetAllocateInfo allocate_info{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        nullptr,
        m_pool,
        static_cast<std::uint32_t>(N),
        layouts.data()};
    throw_on_failure(vkAllocateDescriptorSets(m_device, &allocate_info, m_sets.data()));
  }

  void
  destroy_() PF_NOEXCEPT {
    if (m_pool != VK_NULL_HANDLE) {
      vkDestroyDescriptorPool(m_device, m_pool, nullptr);
    }
    reset_();
  }

  void
  reset_() PF_NOEXCEPT {
    m_device = VK_NULL_HANDLE;
    m_pool = VK_NULL_HANDLE;
    m_layout = VK_NULL_HANDLE;
    m_declares_binding = nullptr;
    m_sets.fill(VK_NULL_HANDLE);
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkDescriptorPool m_pool{VK_NULL_HANDLE};
  VkDescriptorSetLayout m_layout{VK_NULL_HANDLE};
  bool (*m_declares_binding)(std::uint32_t){nullptr};
  std::array<VkDescriptorSet, N> m_sets{};
};

} // namespace pf::gpu
