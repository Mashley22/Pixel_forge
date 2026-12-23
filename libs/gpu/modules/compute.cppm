module;

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:compute;

import PixelForge.core;
import :command;
import :device;
import :instance;
import :memory;
import :sync;

export namespace pf::gpu {

/**
 *@brief Owning handle to a compute pipeline and its descriptor pool
 *
 * Owns a VkShaderModule, descriptor set layout, pipeline layout, compute
 * pipeline, and descriptor pool for one SPIR-V entry point with a single
 * storage-buffer binding at binding 0. Descriptor sets are allocated into
 * caller-provided storage. The owner is singular and the handle may be
 * moved; destruction releases the Vulkan objects and must not overlap
 * device execution using them. The kernel must not outlive its logical
 * device.
 */
class Kernel {
public:
  static constexpr std::uint32_t max_entry_point_size = 64;

  struct Desc {
    std::span<const std::uint32_t> spirv;
    std::uint32_t local_size_x{1};
    std::uint32_t max_sets{4};
    std::string_view entry_point{"main"};
  };

  /**
   *@brief Create a compute pipeline on @p device
   *
   *@pre @p device is not null, @p desc.spirv is non-empty, local_size_x
   * matches the SPIR-V module's LocalSize, max_sets is positive, and
   * @p desc.entry_point is non-empty and shorter than max_entry_point_size
   */
  explicit Kernel(const LogicalDevice& device, const Desc& desc)
    : m_device(device.native_handle()), m_local_size_x(desc.local_size_x),
      m_max_sets(desc.max_sets) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!desc.spirv.empty(), "kernel SPIR-V is empty");
    PF_REQUIRE(desc.local_size_x > 0, "kernel local size is zero");
    PF_REQUIRE(desc.max_sets > 0, "kernel descriptor set capacity is zero");
    PF_REQUIRE(!desc.entry_point.empty() &&
                   desc.entry_point.size() < max_entry_point_size,
               "kernel entry point is empty or too long");

    try {
      const VkShaderModuleCreateInfo shader_info{
          VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
          nullptr,
          0,
          desc.spirv.size_bytes(),
          desc.spirv.data()};
      throw_on_failure(vkCreateShaderModule(m_device, &shader_info, nullptr, &m_shader));

      const VkDescriptorSetLayoutBinding binding{
          0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
      const VkDescriptorSetLayoutCreateInfo set_layout_info{
          VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &binding};
      throw_on_failure(vkCreateDescriptorSetLayout(
          m_device, &set_layout_info, nullptr, &m_set_layout));

      const VkPipelineLayoutCreateInfo layout_info{
          VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
          nullptr,
          0,
          1,
          &m_set_layout,
          0,
          nullptr};
      throw_on_failure(
          vkCreatePipelineLayout(m_device, &layout_info, nullptr, &m_pipeline_layout));

      std::array<char, max_entry_point_size> entry_point{};
      std::copy(desc.entry_point.begin(), desc.entry_point.end(), entry_point.begin());
      const VkPipelineShaderStageCreateInfo stage_info{
          VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          nullptr,
          0,
          VK_SHADER_STAGE_COMPUTE_BIT,
          m_shader,
          entry_point.data(),
          nullptr};
      const VkComputePipelineCreateInfo pipeline_info{
          VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
          nullptr,
          0,
          stage_info,
          m_pipeline_layout,
          VK_NULL_HANDLE,
          0};
      throw_on_failure(vkCreateComputePipelines(
          m_device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &m_pipeline));

      const VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                           desc.max_sets};
      const VkDescriptorPoolCreateInfo pool_info{
          VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
          nullptr,
          0,
          desc.max_sets,
          1,
          &pool_size};
      throw_on_failure(vkCreateDescriptorPool(m_device, &pool_info, nullptr, &m_pool));
    } catch (...) {
      destroy_();
      throw;
    }
  }

  ~Kernel() { destroy_(); }

  Kernel(const Kernel&) PF_NOEXCEPT = delete;
  Kernel&
  operator=(const Kernel&) PF_NOEXCEPT = delete;

  Kernel(Kernel&& other) PF_NOEXCEPT : m_device(other.m_device),
                                       m_shader(other.m_shader),
                                       m_set_layout(other.m_set_layout),
                                       m_pipeline_layout(other.m_pipeline_layout),
                                       m_pipeline(other.m_pipeline),
                                       m_pool(other.m_pool),
                                       m_local_size_x(other.m_local_size_x),
                                       m_max_sets(other.m_max_sets) {
    other.reset_();
  }

  Kernel&
  operator=(Kernel&& other) PF_NOEXCEPT {
    if (this != &other) {
      destroy_();
      m_device = other.m_device;
      m_shader = other.m_shader;
      m_set_layout = other.m_set_layout;
      m_pipeline_layout = other.m_pipeline_layout;
      m_pipeline = other.m_pipeline;
      m_pool = other.m_pool;
      m_local_size_x = other.m_local_size_x;
      m_max_sets = other.m_max_sets;
      other.reset_();
    }
    return *this;
  }

  /**
   *@brief Allocate descriptor sets from the kernel's pool
   *
   * All sets share the kernel's descriptor set layout.
   *
   *@pre @p out is non-empty and @p out.size() does not exceed the kernel's
   * max_sets capacity or UINT32_MAX
   */
  void
  allocate_descriptor_sets(std::span<VkDescriptorSet> out) const {
    PF_REQUIRE(!out.empty(), "descriptor set storage is empty");
    PF_REQUIRE(m_pool != VK_NULL_HANDLE, "kernel handle is null");
    PF_REQUIRE(out.size() <= m_max_sets && out.size() <= UINT32_MAX,
               "too many descriptor sets requested");
    const VkDescriptorSetAllocateInfo allocate_info{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        nullptr,
        m_pool,
        static_cast<std::uint32_t>(out.size()),
        &m_set_layout};
    throw_on_failure(vkAllocateDescriptorSets(m_device, &allocate_info, out.data()));
  }

  /**
   *@brief Bind @p buffer to binding 0 of @p set
   *
   *@pre @p set was allocated from this kernel, @p buffer is not null, is
   * bound to memory, and has StorageBuffer usage
   */
  void
  bind_storage_buffer(VkDescriptorSet set, const Buffer& buffer) const {
    PF_REQUIRE(set != VK_NULL_HANDLE, "descriptor set handle is null");
    PF_REQUIRE(!buffer.is_null(), "buffer handle is null");
    PF_REQUIRE(buffer.is_bound(), "buffer is not bound to memory");
    PF_REQUIRE((buffer.usage() & BufferUsageFlagBits::StorageBuffer).val() != 0,
               "buffer is not created with storage buffer usage");
    const VkDescriptorBufferInfo buffer_info{
        buffer.native_buffer(), 0, buffer.size_bytes()};
    const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                     nullptr,
                                     set,
                                     0,
                                     0,
                                     1,
                                     VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                     nullptr,
                                     &buffer_info,
                                     nullptr};
    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
  }

  [[nodiscard]] constexpr std::uint32_t
  local_size_x() const PF_NOEXCEPT {
    return m_local_size_x;
  }

  [[nodiscard]] constexpr VkPipeline
  native_pipeline() const PF_NOEXCEPT {
    return m_pipeline;
  }

  [[nodiscard]] constexpr VkPipelineLayout
  native_pipeline_layout() const PF_NOEXCEPT {
    return m_pipeline_layout;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_pipeline == VK_NULL_HANDLE;
  }

private:
  void
  destroy_() PF_NOEXCEPT {
    if (m_pool != VK_NULL_HANDLE) {
      vkDestroyDescriptorPool(m_device, m_pool, nullptr);
    }
    if (m_pipeline != VK_NULL_HANDLE) {
      vkDestroyPipeline(m_device, m_pipeline, nullptr);
    }
    if (m_pipeline_layout != VK_NULL_HANDLE) {
      vkDestroyPipelineLayout(m_device, m_pipeline_layout, nullptr);
    }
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
    m_pipeline_layout = VK_NULL_HANDLE;
    m_pipeline = VK_NULL_HANDLE;
    m_pool = VK_NULL_HANDLE;
    m_local_size_x = 1;
    m_max_sets = 0;
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkShaderModule m_shader{VK_NULL_HANDLE};
  VkDescriptorSetLayout m_set_layout{VK_NULL_HANDLE};
  VkPipelineLayout m_pipeline_layout{VK_NULL_HANDLE};
  VkPipeline m_pipeline{VK_NULL_HANDLE};
  VkDescriptorPool m_pool{VK_NULL_HANDLE};
  std::uint32_t m_local_size_x{1};
  std::uint32_t m_max_sets{0};
};

/**
 *@brief Run a compute kernel over @p buffer, waiting for completion
 *
 * Records transfer-to-shader and shader-to-transfer buffer barriers around
 * the dispatch, submits the command buffer through @p dispatcher signaling
 * @p signal, and waits for that ticket before returning. The caller may
 * reset and reuse @p dispatcher immediately after the call returns. The
 * upload/download copies and this dispatch must be submitted on the same
 * queue; cross-queue use requires semaphore waits.
 *
 *@pre @p dispatcher is not null and has no pending commands, @p signal is
 * not null, @p kernel and @p buffer are not null, @p set was allocated from
 * @p kernel and bound to @p buffer, @p group_count_x is positive, and
 * group_count_x * kernel.local_size_x() does not exceed buffer.size_bytes()
 */
[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const Kernel& kernel,
                 VkDescriptorSet set,
                 const Buffer& buffer,
                 std::uint32_t group_count_x);

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const Kernel& kernel,
                 VkDescriptorSet set,
                 const Buffer& buffer,
                 std::uint32_t group_count_x) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
  PF_REQUIRE(!kernel.is_null(), "kernel handle is null");
  PF_REQUIRE(set != VK_NULL_HANDLE, "descriptor set handle is null");
  PF_REQUIRE(!buffer.is_null(), "buffer handle is null");
  PF_REQUIRE(group_count_x > 0, "compute group count is zero");
  PF_REQUIRE(static_cast<std::uint64_t>(group_count_x) * kernel.local_size_x() <=
                 buffer.size_bytes(),
             "compute dispatch exceeds buffer capacity");

  dispatcher.reset();
  dispatcher.record([&](VkCommandBuffer command) {
    const VkBufferMemoryBarrier transfer_to_shader{
        VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        nullptr,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
        VK_QUEUE_FAMILY_IGNORED,
        VK_QUEUE_FAMILY_IGNORED,
        buffer.native_buffer(),
        0,
        VK_WHOLE_SIZE};
    vkCmdPipelineBarrier(command,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0,
                         0,
                         nullptr,
                         1,
                         &transfer_to_shader,
                         0,
                         nullptr);

    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, kernel.native_pipeline());
    vkCmdBindDescriptorSets(command,
                            VK_PIPELINE_BIND_POINT_COMPUTE,
                            kernel.native_pipeline_layout(),
                            0,
                            1,
                            &set,
                            0,
                            nullptr);
    vkCmdDispatch(command, group_count_x, 1, 1);

    const VkBufferMemoryBarrier shader_to_transfer{
        VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        nullptr,
        VK_ACCESS_SHADER_WRITE_BIT,
        VK_ACCESS_TRANSFER_READ_BIT,
        VK_QUEUE_FAMILY_IGNORED,
        VK_QUEUE_FAMILY_IGNORED,
        buffer.native_buffer(),
        0,
        VK_WHOLE_SIZE};
    vkCmdPipelineBarrier(command,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0,
                         0,
                         nullptr,
                         1,
                         &shader_to_transfer,
                         0,
                         nullptr);
  });

  const auto ticket =
      dispatcher.submit(std::span<const TimelineSemaphore, 1>{&signal, 1})[0];
  signal.wait(ticket);
  return ticket;
}

} // namespace pf::gpu
