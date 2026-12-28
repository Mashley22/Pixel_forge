module;

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:pipeline;

import PixelForge.core;
import :device;
import :instance;

export namespace pf::gpu {

/**
 *@brief Owning handle to a Vulkan pipeline and its pipeline layout
 *
 * Creates the VkPipelineLayout from a descriptor set layout; its owner
 * installs the created VkPipeline with install_pipeline(). The
 * owner is singular and the handle may be moved; destruction releases both
 * Vulkan objects and must not overlap device execution using them. The
 * pipeline must not outlive its logical device.
 */
class Pipeline {
public:
  /**
   *@brief Create a pipeline layout on @p device from @p descriptor_layout
   *
   *@pre @p device is not null and @p descriptor_layout is not null
   */
  explicit Pipeline(const LogicalDevice& device, VkDescriptorSetLayout descriptor_layout)
    : m_device(device.native_handle()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(descriptor_layout != VK_NULL_HANDLE,
               "descriptor set layout handle is null");

    try {
      const VkPipelineLayoutCreateInfo layout_info{
          VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
          nullptr,
          0,
          1,
          &descriptor_layout,
          0,
          nullptr};
      throw_on_failure(
          vkCreatePipelineLayout(m_device, &layout_info, nullptr, &m_pipeline_layout));
    } catch (...) {
      destroy_();
      throw;
    }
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

  void
  install_pipeline(VkPipeline pipeline) PF_NOEXCEPT {
    m_pipeline = pipeline;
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
