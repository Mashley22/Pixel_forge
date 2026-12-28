module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:shader;

import PixelForge.core;
import :device;
import :instance;

export namespace pf::gpu {

/**
 *@brief Owning handle to a SPIR-V compute shader module and its descriptor layout
 *
 * Owns the VkShaderModule created from SPIR-V words and the
 * VkDescriptorSetLayout matching the shader's declared storage-buffer
 * bindings, and remembers its entry point. The owner is singular and the
 * handle may be moved; destruction releases both Vulkan objects and must not
 * overlap device execution using them. The shader must not outlive its
 * logical device.
 */
class Shader {
public:
  static constexpr std::size_t max_entry_point_size = 64;
  static constexpr std::uint32_t max_storage_bindings = 8;

  struct Desc {
    std::span<const std::uint32_t> spirv;
    std::uint32_t storage_bindings{1};
    std::string_view entry_point{"main"};
  };

  /**
   *@brief Create a shader module and its descriptor layout on @p device
   *
   * Storage-buffer bindings are indexed contiguously from 0 up to
   * storage_bindings - 1 and are visible to the compute stage.
   *
   *@pre @p device is not null, @p desc.spirv is non-empty, storage_bindings
   * is positive and at most max_storage_bindings and matches the SPIR-V
   * module's bindings, and @p desc.entry_point is non-empty and shorter than
   * max_entry_point_size
   */
  explicit Shader(const LogicalDevice& device, const Desc& desc)
    : m_device(device.native_handle()), m_storage_bindings(desc.storage_bindings) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!desc.spirv.empty(), "shader SPIR-V is empty");
    PF_REQUIRE(desc.storage_bindings > 0 && desc.storage_bindings <= max_storage_bindings,
               "shader storage binding count is out of range");
    PF_REQUIRE(!desc.entry_point.empty() &&
                   desc.entry_point.size() < max_entry_point_size,
               "shader entry point is empty or too long");

    try {
      std::copy(desc.entry_point.begin(), desc.entry_point.end(), m_entry_point.begin());
      const VkShaderModuleCreateInfo create_info{
          VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
          nullptr,
          0,
          desc.spirv.size_bytes(),
          desc.spirv.data()};
      throw_on_failure(vkCreateShaderModule(m_device, &create_info, nullptr, &m_shader));

      std::array<VkDescriptorSetLayoutBinding, max_storage_bindings> bindings{};
      for (std::uint32_t i = 0; i < desc.storage_bindings; ++i) {
        bindings[i] = {i,
                       VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                       1,
                       VK_SHADER_STAGE_COMPUTE_BIT,
                       nullptr};
      }
      const VkDescriptorSetLayoutCreateInfo layout_info{
          VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
          nullptr,
          0,
          desc.storage_bindings,
          bindings.data()};
      throw_on_failure(
          vkCreateDescriptorSetLayout(m_device, &layout_info, nullptr, &m_set_layout));
    } catch (...) {
      destroy_();
      throw;
    }
  }

  ~Shader() { destroy_(); }

  Shader(const Shader&) PF_NOEXCEPT = delete;
  Shader&
  operator=(const Shader&) PF_NOEXCEPT = delete;

  Shader(Shader&& other) PF_NOEXCEPT : m_device(other.m_device),
                                       m_shader(other.m_shader),
                                       m_set_layout(other.m_set_layout),
                                       m_entry_point(other.m_entry_point),
                                       m_storage_bindings(other.m_storage_bindings) {
    other.reset_();
  }

  Shader&
  operator=(Shader&& other) PF_NOEXCEPT {
    if (this != &other) {
      destroy_();
      m_device = other.m_device;
      m_shader = other.m_shader;
      m_set_layout = other.m_set_layout;
      m_entry_point = other.m_entry_point;
      m_storage_bindings = other.m_storage_bindings;
      other.reset_();
    }
    return *this;
  }

  [[nodiscard]] constexpr VkShaderModule
  native_module() const PF_NOEXCEPT {
    return m_shader;
  }

  [[nodiscard]] constexpr VkDescriptorSetLayout
  native_descriptor_layout() const PF_NOEXCEPT {
    return m_set_layout;
  }

  [[nodiscard]] constexpr const char*
  entry_point() const PF_NOEXCEPT {
    return m_entry_point.data();
  }

  [[nodiscard]] constexpr std::uint32_t
  storage_bindings() const PF_NOEXCEPT {
    return m_storage_bindings;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_shader == VK_NULL_HANDLE;
  }

private:
  void
  destroy_() PF_NOEXCEPT {
    if (m_set_layout != VK_NULL_HANDLE) {
      vkDestroyDescriptorSetLayout(m_device, m_set_layout, nullptr);
    }
    if (m_shader != VK_NULL_HANDLE) {
      vkDestroyShaderModule(m_device, m_shader, nullptr);
    }
    reset_();
  }

  void
  reset_() PF_NOEXCEPT {
    m_device = VK_NULL_HANDLE;
    m_shader = VK_NULL_HANDLE;
    m_set_layout = VK_NULL_HANDLE;
    m_entry_point = {};
    m_storage_bindings = 1;
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkShaderModule m_shader{VK_NULL_HANDLE};
  VkDescriptorSetLayout m_set_layout{VK_NULL_HANDLE};
  std::array<char, max_entry_point_size> m_entry_point{};
  std::uint32_t m_storage_bindings{1};
};

} // namespace pf::gpu
