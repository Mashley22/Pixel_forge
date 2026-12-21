module;

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <volk.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.gpu:compute;

import PixelForge.core;
import :device;
import :memory;
import :queue;
import :sync;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
static constexpr unsigned char compute_fill_spv_bytes[] = { // NOLINT(cppcoreguidelines-avoid-c-arrays)
#embed "compute_fill.spv"
};
#pragma clang diagnostic pop

export namespace pf::gpu {

class ComputePipeline {
public:
  explicit ComputePipeline(const LogicalDevice& device) : m_device(device.native_handle()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");

    VkShaderModuleCreateInfo shader_info{};
    shader_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    shader_info.codeSize = sizeof(compute_fill_spv_bytes);
    shader_info.pCode = reinterpret_cast<const std::uint32_t*>(compute_fill_spv_bytes);
    throw_on_failure(vkCreateShaderModule(m_device, &shader_info, nullptr, &m_shader));

    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = 1;
    layout_info.pBindings = &binding;
    throw_on_failure(
        vkCreateDescriptorSetLayout(m_device, &layout_info, nullptr, &m_set_layout));

    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(std::uint32_t);

    VkPipelineLayoutCreateInfo pipeline_layout_info{};
    pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout_info.setLayoutCount = 1;
    pipeline_layout_info.pSetLayouts = &m_set_layout;
    pipeline_layout_info.pushConstantRangeCount = 1;
    pipeline_layout_info.pPushConstantRanges = &push_range;
    throw_on_failure(vkCreatePipelineLayout(
        m_device, &pipeline_layout_info, nullptr, &m_pipeline_layout));

    VkPipelineShaderStageCreateInfo stage_info{}; // NOLINT(bugprone-invalid-enum-default-initialization)
    stage_info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage_info.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stage_info.module = m_shader;
    stage_info.pName = "main";

    VkComputePipelineCreateInfo pipeline_info{}; // NOLINT(bugprone-invalid-enum-default-initialization)
    pipeline_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeline_info.stage = stage_info;
    pipeline_info.layout = m_pipeline_layout;
    throw_on_failure(vkCreateComputePipelines(
        m_device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &m_pipeline));

    VkDescriptorPoolSize pool_size{};
    pool_size.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    pool_size.descriptorCount = 1;

    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = 4;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    throw_on_failure(
        vkCreateDescriptorPool(m_device, &pool_info, nullptr, &m_descriptor_pool));
  }

  ~ComputePipeline() {
    if (m_descriptor_pool != VK_NULL_HANDLE) {
      vkDestroyDescriptorPool(m_device, m_descriptor_pool, nullptr);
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
  }

  ComputePipeline(const ComputePipeline&) = delete;
  ComputePipeline&
  operator=(const ComputePipeline&) = delete;

  ComputePipeline(ComputePipeline&& other) noexcept
    : m_device(other.m_device), m_shader(other.m_shader),
      m_set_layout(other.m_set_layout), m_pipeline_layout(other.m_pipeline_layout),
      m_pipeline(other.m_pipeline), m_descriptor_pool(other.m_descriptor_pool) {
    other.m_device = VK_NULL_HANDLE;
    other.m_shader = VK_NULL_HANDLE;
    other.m_set_layout = VK_NULL_HANDLE;
    other.m_pipeline_layout = VK_NULL_HANDLE;
    other.m_pipeline = VK_NULL_HANDLE;
    other.m_descriptor_pool = VK_NULL_HANDLE;
  }

  ComputePipeline&
  operator=(ComputePipeline&& other) noexcept {
    if (this != &other) {
      if (m_descriptor_pool != VK_NULL_HANDLE)
        vkDestroyDescriptorPool(m_device, m_descriptor_pool, nullptr);
      if (m_pipeline != VK_NULL_HANDLE) vkDestroyPipeline(m_device, m_pipeline, nullptr);
      if (m_pipeline_layout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(m_device, m_pipeline_layout, nullptr);
      if (m_set_layout != VK_NULL_HANDLE)
        vkDestroyDescriptorSetLayout(m_device, m_set_layout, nullptr);
      if (m_shader != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, m_shader, nullptr);
      m_device = other.m_device;
      m_shader = other.m_shader;
      m_set_layout = other.m_set_layout;
      m_pipeline_layout = other.m_pipeline_layout;
      m_pipeline = other.m_pipeline;
      m_descriptor_pool = other.m_descriptor_pool;
      other.m_device = VK_NULL_HANDLE;
      other.m_shader = VK_NULL_HANDLE;
      other.m_set_layout = VK_NULL_HANDLE;
      other.m_pipeline_layout = VK_NULL_HANDLE;
      other.m_pipeline = VK_NULL_HANDLE;
      other.m_descriptor_pool = VK_NULL_HANDLE;
    }
    return *this;
  }

  void
  dispatch(const LogicalDevice& device,
           const CommandPool& pool,
           const TimelineSemaphore& signal,
           Buffer& buffer,
           std::uint32_t element_count) const {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!pool.is_null(), "command pool handle is null");
    PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
    PF_REQUIRE(!buffer.is_null(), "buffer handle is null");
    PF_REQUIRE(buffer.is_bound(), "buffer is not bound to memory");
    PF_REQUIRE(element_count != 0, "element count is zero");

    throw_on_failure(vkResetDescriptorPool(m_device, m_descriptor_pool, 0));

    VkDescriptorSetAllocateInfo set_alloc{};
    set_alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    set_alloc.descriptorPool = m_descriptor_pool;
    set_alloc.descriptorSetCount = 1;
    set_alloc.pSetLayouts = &m_set_layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    throw_on_failure(vkAllocateDescriptorSets(m_device, &set_alloc, &set));

    VkDescriptorBufferInfo buffer_info{};
    buffer_info.buffer = buffer.native_buffer();
    buffer_info.offset = 0;
    buffer_info.range = buffer.size_bytes();

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &buffer_info;
    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);

    VkCommandBufferAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc_info.commandPool = pool.native_handle();
    alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc_info.commandBufferCount = 1;
    VkCommandBuffer command = VK_NULL_HANDLE;
    throw_on_failure(vkAllocateCommandBuffers(m_device, &alloc_info, &command));

    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    throw_on_failure(vkBeginCommandBuffer(command, &begin_info));

    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);
    vkCmdBindDescriptorSets(command,
                            VK_PIPELINE_BIND_POINT_COMPUTE,
                            m_pipeline_layout,
                            0,
                            1,
                            &set,
                            0,
                            nullptr);
    vkCmdPushConstants(command,
                       m_pipeline_layout,
                       VK_SHADER_STAGE_COMPUTE_BIT,
                       0,
                       sizeof(std::uint32_t),
                       &element_count);
    const std::uint32_t group_count = (element_count + 63u) / 64u;
    vkCmdDispatch(command, group_count, 1, 1);
    throw_on_failure(vkEndCommandBuffer(command));

    const std::uint64_t signal_value = signal.issue();
    const Queue queue = device.queue(pool.queue_family());
    VkSemaphore semaphore = signal.native_handle();

    VkTimelineSemaphoreSubmitInfo timeline_info{};
    timeline_info.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timeline_info.signalSemaphoreValueCount = 1;
    timeline_info.pSignalSemaphoreValues = &signal_value;

    VkSubmitInfo submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.pNext = &timeline_info;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &command;
    submit_info.signalSemaphoreCount = 1;
    submit_info.pSignalSemaphores = &semaphore;
    throw_on_failure(
        vkQueueSubmit(queue.native_handle(), 1, &submit_info, VK_NULL_HANDLE));

    signal.wait(signal_value);
    vkFreeCommandBuffers(m_device, pool.native_handle(), 1, &command);
  }

private:
  VkDevice m_device{VK_NULL_HANDLE};
  VkShaderModule m_shader{VK_NULL_HANDLE};
  VkDescriptorSetLayout m_set_layout{VK_NULL_HANDLE};
  VkPipelineLayout m_pipeline_layout{VK_NULL_HANDLE};
  VkPipeline m_pipeline{VK_NULL_HANDLE};
  VkDescriptorPool m_descriptor_pool{VK_NULL_HANDLE};
};

} // namespace pf::gpu
