module;

#include <array>
#include <cstdint>

#include <volk.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.gpu:pipeline;

import PixelForge.core;
import :bindings;
import :device;
import :shader;

export namespace pf::gpu {

enum class UsageFlagBits : std::uint32_t {
  None = 0,
  Transfer = 1u << 0,
  Compute = 1u << 1,
};

// NOLINTNEXTLINE
using UsageFlags = Flag<UsageFlagBits>;

/**
 *@brief Owning handle to a Vulkan pipeline and its pipeline layout
 *
 * The owner is singular and the handle may be moved; destruction releases
 * both Vulkan objects and must not overlap device execution using them. The
 * pipeline must not outlive its logical device.
 */
template <ShaderBindings_c auto Bindings = default_storage_bindings>
class Pipeline {
public:
  [[nodiscard]] static constexpr std::array<StorageBufferBinding, Bindings.size()>
  bindings() PF_NOEXCEPT {
    return Shader<Bindings>::bindings();
  }

  [[nodiscard]] static constexpr std::uint32_t
  storage_bindings() PF_NOEXCEPT {
    return Shader<Bindings>::storage_bindings();
  }

  /**
   *@brief Create a pipeline layout for @p shader's descriptor set
   *
   *@pre @p device is not null, @p shader is not null
   */
  [[nodiscard]] static VkPipelineLayout
  make_layout(const LogicalDevice& device, const Shader<Bindings>& shader) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!shader.is_null(), "shader handle is null");

    VkDescriptorSetLayout descriptor_layout = shader.native_descriptor_layout();
    const VkPipelineLayoutCreateInfo layout_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .setLayoutCount = 1,
        .pSetLayouts = &descriptor_layout,
        .pushConstantRangeCount = 0,
        .pPushConstantRanges = nullptr};
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    throw_on_failure(vkCreatePipelineLayout(
        device.native_handle(), &layout_info, nullptr, &pipeline_layout));
    return pipeline_layout;
  }

  /**
   *@brief Take ownership of @p pipeline and @p pipeline_layout on @p device
   *
   *@pre @p device is not null, @p pipeline_layout is not null, @p pipeline is
   * not null
   */
  explicit Pipeline(const LogicalDevice& device,
                    VkPipelineLayout pipeline_layout,
                    VkPipeline pipeline)
    : m_device(device.native_handle()), m_pipeline_layout(pipeline_layout),
      m_pipeline(pipeline) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(pipeline_layout != VK_NULL_HANDLE, "pipeline layout handle is null");
    PF_REQUIRE(pipeline != VK_NULL_HANDLE, "pipeline handle is null");
  }

  ~Pipeline() { destroy_(); }

  Pipeline(const Pipeline&) PF_NOEXCEPT = delete;
  Pipeline&
  operator=(const Pipeline&) PF_NOEXCEPT = delete;

  Pipeline(Pipeline&& other) PF_NOEXCEPT : m_device(other.m_device),
                                           m_pipeline_layout(other.m_pipeline_layout),
                                           m_pipeline(other.m_pipeline) {
    other.reset_();
  }

  Pipeline&
  operator=(Pipeline&& other) PF_NOEXCEPT {
    if (this != &other) {
      destroy_();
      m_device = other.m_device;
      m_pipeline_layout = other.m_pipeline_layout;
      m_pipeline = other.m_pipeline;
      other.reset_();
    }
    return *this;
  }

  [[nodiscard]] constexpr VkPipelineLayout
  native_pipeline_layout() const PF_NOEXCEPT {
    return m_pipeline_layout;
  }

  [[nodiscard]] constexpr VkPipeline
  native_pipeline() const PF_NOEXCEPT {
    return m_pipeline;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_pipeline == VK_NULL_HANDLE;
  }

private:
  void
  destroy_() PF_NOEXCEPT {
    if (m_pipeline != VK_NULL_HANDLE) {
      vkDestroyPipeline(m_device, m_pipeline, nullptr);
    }
    if (m_pipeline_layout != VK_NULL_HANDLE) {
      vkDestroyPipelineLayout(m_device, m_pipeline_layout, nullptr);
    }
    reset_();
  }

  void
  reset_() PF_NOEXCEPT {
    m_device = VK_NULL_HANDLE;
    m_pipeline_layout = VK_NULL_HANDLE;
    m_pipeline = VK_NULL_HANDLE;
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkPipelineLayout m_pipeline_layout{VK_NULL_HANDLE};
  VkPipeline m_pipeline{VK_NULL_HANDLE};
};

} // namespace pf::gpu
