module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:shader;

import PixelForge.core;
import :device;
import :instance;

export namespace pf::gpu {

/**
 *@brief Shader stage bit, mirroring VkShaderStageFlagBits
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit VkShaderStageFlagBits
enum class ShaderTypeBits : std::uint32_t {
  Vertex = VK_SHADER_STAGE_VERTEX_BIT,
  TessellationControl = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
  TessellationEvaluation = VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
  Geometry = VK_SHADER_STAGE_GEOMETRY_BIT,
  Fragment = VK_SHADER_STAGE_FRAGMENT_BIT,
  Compute = VK_SHADER_STAGE_COMPUTE_BIT,
  Task = VK_SHADER_STAGE_TASK_BIT_EXT,
  Mesh = VK_SHADER_STAGE_MESH_BIT_EXT,
  Raygen = VK_SHADER_STAGE_RAYGEN_BIT_KHR,
  AnyHit = VK_SHADER_STAGE_ANY_HIT_BIT_KHR,
  ClosestHit = VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR,
  Miss = VK_SHADER_STAGE_MISS_BIT_KHR,
  Intersection = VK_SHADER_STAGE_INTERSECTION_BIT_KHR,
  Callable = VK_SHADER_STAGE_CALLABLE_BIT_KHR,
};

using ShaderType = ShaderTypeBits; // NOLINT(readability-identifier-naming)

[[nodiscard]] constexpr ShaderTypeBits
from_native(VkShaderStageFlagBits stage) PF_NOEXCEPT {
  return static_cast<ShaderTypeBits>(stage);
}

[[nodiscard]] constexpr VkShaderStageFlagBits
to_native(ShaderTypeBits type) PF_NOEXCEPT {
  return static_cast<VkShaderStageFlagBits>(type);
}

/**
 *@brief Descriptor binding type, mirroring VkDescriptorType
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit VkDescriptorType
enum class Binding : std::uint32_t {
  Sampler = VK_DESCRIPTOR_TYPE_SAMPLER,
  CombinedImageSampler = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
  SampledImage = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
  StorageImage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
  UniformTexelBuffer = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
  StorageTexelBuffer = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,
  UniformBuffer = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
  StorageBuffer = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
  UniformBufferDynamic = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
  StorageBufferDynamic = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC,
  InputAttachment = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT,
  InlineUniformBlock = VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK,
  AccelerationStructureKhr = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
  AccelerationStructureNv = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_NV,
  SampleWeightImageQcom = VK_DESCRIPTOR_TYPE_SAMPLE_WEIGHT_IMAGE_QCOM,
  BlockMatchImageQcom = VK_DESCRIPTOR_TYPE_BLOCK_MATCH_IMAGE_QCOM,
  TensorArm = VK_DESCRIPTOR_TYPE_TENSOR_ARM,
  MutableExt = VK_DESCRIPTOR_TYPE_MUTABLE_EXT,
  PartitionedAccelerationStructureNv =
      VK_DESCRIPTOR_TYPE_PARTITIONED_ACCELERATION_STRUCTURE_NV,
};

[[nodiscard]] constexpr Binding
from_native(VkDescriptorType type) PF_NOEXCEPT {
  return static_cast<Binding>(type);
}

[[nodiscard]] constexpr VkDescriptorType
to_native(Binding binding) PF_NOEXCEPT {
  return static_cast<VkDescriptorType>(binding);
}

/**
 *@brief Local workgroup dimensions of a compute shader
 */
struct GroupSize {
  std::uint32_t x{1};
  std::uint32_t y{1};
  std::uint32_t z{1};
};

/**
 *@brief Owning handle to a SPIR-V shader module and its descriptor layout
 *
 * Owns the VkShaderModule created from SPIR-V words and the
 * VkDescriptorSetLayout matching the shader's declared storage-buffer
 * bindings, and remembers its entry point and stage. The owner is singular
 * and the handle may be moved; destruction releases both Vulkan objects and
 * must not overlap device execution using them. The shader must not outlive
 * its logical device.
 */
class Shader {
public:
  static constexpr std::size_t max_entry_point_size = 64;
  static constexpr std::uint32_t max_storage_bindings = 8;

  struct Desc {
    std::span<const std::uint32_t> spirv;
    ShaderTypeBits type{ShaderTypeBits::Compute};
    std::uint32_t storage_bindings{1};
    std::string_view entry_point{"main"};
  };

  /**
   *@brief Create a shader module and its descriptor layout on @p device
   *
   * Storage-buffer bindings are indexed contiguously from 0 up to
   * storage_bindings - 1 and are visible to desc.type. Compute shaders must
   * be created through ComputeShader.
   *
   *@pre @p device is not null, @p desc.spirv is non-empty, desc.type is not
   * ShaderTypeBits::Compute, storage_bindings is positive and at most
   * max_storage_bindings and matches the SPIR-V module's bindings, and
   * @p desc.entry_point is non-empty and shorter than max_entry_point_size
   */
  explicit Shader(const LogicalDevice& device, const Desc& desc)
    : Shader(device, require_non_compute_(desc), ComputeShaderTag{}) {}

  ~Shader() { destroy_(); }

  Shader(const Shader&) PF_NOEXCEPT = delete;
  Shader&
  operator=(const Shader&) PF_NOEXCEPT = delete;

  Shader(Shader&& other) PF_NOEXCEPT : m_device(other.m_device),
                                       m_shader(other.m_shader),
                                       m_set_layout(other.m_set_layout),
                                       m_entry_point(other.m_entry_point),
                                       m_type(other.m_type),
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
      m_type = other.m_type;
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

  [[nodiscard]] constexpr ShaderTypeBits
  type() const PF_NOEXCEPT {
    return m_type;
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
  struct ComputeShaderTag {};

  [[nodiscard]] static Desc
  require_non_compute_(const Desc& desc) {
    PF_REQUIRE(desc.type != ShaderTypeBits::Compute,
               "compute shaders must be created via ComputeShader");
    return desc;
  }

  Shader(const LogicalDevice& device, const Desc& desc, ComputeShaderTag)
    : m_device(device.native_handle()), m_type(desc.type),
      m_storage_bindings(desc.storage_bindings) {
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

      const VkShaderStageFlagBits stage = to_native(desc.type);
      std::array<VkDescriptorSetLayoutBinding, max_storage_bindings> bindings{};
      for (std::uint32_t i = 0; i < desc.storage_bindings; ++i) {
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stage, nullptr};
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

  friend class ComputeShader;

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
    m_type = ShaderTypeBits::Compute;
    m_storage_bindings = 1;
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkShaderModule m_shader{VK_NULL_HANDLE};
  VkDescriptorSetLayout m_set_layout{VK_NULL_HANDLE};
  std::array<char, max_entry_point_size> m_entry_point{};
  ShaderTypeBits m_type{ShaderTypeBits::Compute};
  std::uint32_t m_storage_bindings{1};
};

/**
 *@brief Compute shader composed with its local workgroup dimensions
 *
 * Holds a Shader whose stage is ShaderTypeBits::Compute and the local size
 * declared by the SPIR-V module. Moves with the underlying shader.
 */
class ComputeShader {
public:
  struct Desc {
    std::span<const std::uint32_t> spirv;
    GroupSize local_size{};
    std::uint32_t storage_bindings{1};
    std::string_view entry_point{"main"};
  };

  /**
   *@brief Create a compute shader on @p device
   *
   *@pre desc.local_size components are positive, and @p desc satisfies the
   * remaining Shader::Desc preconditions
   */
  explicit ComputeShader(const LogicalDevice& device, const Desc& desc)
    : m_local_size(checked_local_size_(desc.local_size)),
      m_shader(device,
               Shader::Desc{.spirv = desc.spirv,
                            .type = ShaderTypeBits::Compute,
                            .storage_bindings = desc.storage_bindings,
                            .entry_point = desc.entry_point},
               Shader::ComputeShaderTag{}) {}

  ~ComputeShader() = default;

  ComputeShader(const ComputeShader&) PF_NOEXCEPT = delete;
  ComputeShader&
  operator=(const ComputeShader&) PF_NOEXCEPT = delete;

  ComputeShader(ComputeShader&& other) PF_NOEXCEPT : m_local_size(other.m_local_size),
                                                     m_shader(std::move(other.m_shader)) {
    other.m_local_size = {};
  }

  ComputeShader&
  operator=(ComputeShader&& other) PF_NOEXCEPT {
    if (this != &other) {
      m_local_size = other.m_local_size;
      m_shader = std::move(other.m_shader);
      other.m_local_size = {};
    }
    return *this;
  }

  [[nodiscard]] constexpr const Shader&
  shader() const PF_NOEXCEPT {
    return m_shader;
  }

  [[nodiscard]] constexpr VkShaderModule
  native_module() const PF_NOEXCEPT {
    return m_shader.native_module();
  }

  [[nodiscard]] constexpr VkDescriptorSetLayout
  native_descriptor_layout() const PF_NOEXCEPT {
    return m_shader.native_descriptor_layout();
  }

  [[nodiscard]] constexpr const char*
  entry_point() const PF_NOEXCEPT {
    return m_shader.entry_point();
  }

  [[nodiscard]] constexpr ShaderTypeBits
  type() const PF_NOEXCEPT {
    return m_shader.type();
  }

  [[nodiscard]] constexpr GroupSize
  local_size() const PF_NOEXCEPT {
    return m_local_size;
  }

  [[nodiscard]] constexpr std::uint32_t
  storage_bindings() const PF_NOEXCEPT {
    return m_shader.storage_bindings();
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_shader.is_null();
  }

private:
  [[nodiscard]] static GroupSize
  checked_local_size_(GroupSize size) {
    PF_REQUIRE(size.x > 0 && size.y > 0 && size.z > 0, "shader local size is zero");
    return size;
  }

  GroupSize m_local_size{};
  Shader m_shader;
};

} // namespace pf::gpu
