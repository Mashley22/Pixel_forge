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
import :bindings;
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
template <ShaderBindings_c auto Bindings = default_storage_bindings>
class Shader {
public:
  static constexpr std::size_t max_entry_point_size = 64;
  static_assert(!Bindings.empty(), "shader must declare at least one storage binding");
  static_assert(
      [] {
        for (std::size_t i = 0; i < Bindings.size(); ++i) {
          if (Bindings[i].set != 0) {
            return false;
          }
          for (std::size_t j = 0; j < i; ++j) {
            if (Bindings[i].binding == Bindings[j].binding) {
              return false;
            }
          }
        }
        return true;
      }(),
      "storage bindings must be unique and in set 0");

  struct Desc {
    std::span<const std::uint32_t> spirv;
    std::string_view entry_point{"main"};
  };

  /**
   *@brief Create a shader module and its descriptor layout on @p device
   *
   * Storage-buffer bindings are declared by @p Bindings in descriptor set 0
   * and are visible to the compute stage.
   *
   *@pre @p device is not null, @p desc.spirv is non-empty, Bindings
   * matches the SPIR-V module's bindings, and @p desc.entry_point is non-empty
   * and shorter than max_entry_point_size
   */
  explicit Shader(const LogicalDevice& device, const Desc& desc)
    : m_device(device.native_handle()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!desc.spirv.empty(), "shader SPIR-V is empty");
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

      std::array<VkDescriptorSetLayoutBinding, Bindings.size()> layout_bindings{};
      for (std::size_t i = 0; i < Bindings.size(); ++i) {
        layout_bindings[i] = {Bindings[i].binding,
                              VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                              1,
                              VK_SHADER_STAGE_COMPUTE_BIT,
                              nullptr};
      }
      const VkDescriptorSetLayoutCreateInfo layout_info{
          VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
          nullptr,
          0,
          static_cast<std::uint32_t>(Bindings.size()),
          layout_bindings.data()};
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
                                       m_entry_point(other.m_entry_point) {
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

  [[nodiscard]] static constexpr std::array<StorageBufferBinding, Bindings.size()>
  bindings() PF_NOEXCEPT {
    return Bindings;
  }

  [[nodiscard]] static constexpr bool
  declares_binding(std::uint32_t binding) PF_NOEXCEPT {
    for (const auto& entry : Bindings) {
      if (entry.binding == binding) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] static constexpr std::uint32_t
  storage_bindings() PF_NOEXCEPT {
    return static_cast<std::uint32_t>(Bindings.size());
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
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkShaderModule m_shader{VK_NULL_HANDLE};
  VkDescriptorSetLayout m_set_layout{VK_NULL_HANDLE};
  std::array<char, max_entry_point_size> m_entry_point{};
};

} // namespace pf::gpu
