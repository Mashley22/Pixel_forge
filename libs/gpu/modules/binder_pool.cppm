module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:binder_pool;

import PixelForge.core;
import :bindings;
import :device;
import :instance;
import :shader;

export namespace pf::gpu {

/**
 *@brief Owning handle to a descriptor pool and its fixed set of descriptor sets
 *
 * Mirrors CommandDispatcher: allocates N descriptor sets from one pool using
 * the shaders' descriptor set layouts and reclaims them all with reset().
 * Individual sets are borrowed as Binder instances. The pool must not outlive
 * the logical device or the shaders whose layouts it stores.
 */
template <std::size_t N = 1>
class BinderPool {
  static_assert(N > 0 && N <= std::numeric_limits<std::uint32_t>::max());

public:
  /**
   *@brief Create a descriptor pool and allocate N sets using @p shader's layout
   *
   *@pre @p device is not null and @p shader is not null
   */
  template <ShaderBindings_c auto Bindings>
  explicit BinderPool(const LogicalDevice& device, const Shader<Bindings>& shader)
    : m_device(device.native_handle()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!shader.is_null(), "shader handle is null");
    m_layouts.fill(shader.native_descriptor_layout());
    create_(static_cast<std::uint32_t>(N) * shader.storage_bindings());
  }

  /**
   *@brief Create a descriptor pool and allocate one set per shader in @p shaders
   *
   *@pre @p device is not null and every shader in @p shaders is not null
   */
  template <ShaderBindings_c auto Bindings>
  explicit BinderPool(const LogicalDevice& device,
                      std::span<const Shader<Bindings>, N> shaders)
    : m_device(device.native_handle()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    std::uint32_t descriptors = 0;
    for (std::size_t i = 0; i < N; ++i) {
      PF_REQUIRE(!shaders[i].is_null(), "shader handle is null");
      m_layouts[i] = shaders[i].native_descriptor_layout();
      descriptors += shaders[i].storage_bindings();
    }
    create_(descriptors);
  }

  ~BinderPool() { destroy_(); }

  BinderPool(const BinderPool&) PF_NOEXCEPT = delete;
  BinderPool&
  operator=(const BinderPool&) PF_NOEXCEPT = delete;

  BinderPool(BinderPool&& other) PF_NOEXCEPT : m_device(other.m_device),
                                               m_pool(other.m_pool),
                                               m_layouts(other.m_layouts),
                                               m_sets(other.m_sets) {
    other.reset_();
  }

  BinderPool&
  operator=(BinderPool&& other) PF_NOEXCEPT {
    if (this != &other) {
      destroy_();
      m_device = other.m_device;
      m_pool = other.m_pool;
      m_layouts = other.m_layouts;
      m_sets = other.m_sets;
      other.reset_();
    }
    return *this;
  }

  /**
   *@brief Reclaim and reallocate every descriptor set in this binder pool
   *
   * Invalidates every Binder carved from this pool; carve a new Binder
   * before binding or dispatching again.
   *
   *@pre the binder pool is not null
   */
  void
  reset() {
    PF_REQUIRE(!is_null(), "binder pool is null");
    throw_on_failure(vkResetDescriptorPool(m_device, m_pool, 0));
    allocate_();
  }

  [[nodiscard]] constexpr VkDevice
  native_device() const PF_NOEXCEPT {
    return m_device;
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
  create_(std::uint32_t descriptors) {
    try {
      const VkDescriptorPoolSize pool_size{.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                           .descriptorCount = descriptors};
      const VkDescriptorPoolCreateInfo pool_info{
          .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
          .pNext = nullptr,
          .flags = 0,
          .maxSets = static_cast<std::uint32_t>(N),
          .poolSizeCount = 1,
          .pPoolSizes = &pool_size};
      throw_on_failure(vkCreateDescriptorPool(m_device, &pool_info, nullptr, &m_pool));
      allocate_();
    } catch (...) {
      destroy_();
      throw;
    }
  }

  void
  allocate_() {
    const VkDescriptorSetAllocateInfo allocate_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .pNext = nullptr,
        .descriptorPool = m_pool,
        .descriptorSetCount = static_cast<std::uint32_t>(N),
        .pSetLayouts = m_layouts.data()};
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
    m_layouts.fill(VK_NULL_HANDLE);
    m_sets.fill(VK_NULL_HANDLE);
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkDescriptorPool m_pool{VK_NULL_HANDLE};
  std::array<VkDescriptorSetLayout, N> m_layouts{};
  std::array<VkDescriptorSet, N> m_sets{};
};

} // namespace pf::gpu
