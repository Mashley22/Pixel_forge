module;

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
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
 *@brief Owning handle to a SPIR-V shader module and its descriptor layout
 *
 * Owns the VkShaderModule created from SPIR-V words and the
 * VkDescriptorSetLayout matching the shader's declared storage-buffer
 * bindings, and remembers its entry point, local workgroup size, and push
 * constant block size. The owner is singular and the handle may be moved;
 * destruction releases both Vulkan objects and must not overlap device
 * execution using them. The shader must not outlive its logical device.
 */
class Shader {
public:
  static constexpr std::size_t max_entry_point_size = 64;
  static constexpr std::uint32_t max_storage_bindings = 8;

  struct Desc {
    std::span<const std::uint32_t> spirv;
    std::uint32_t local_size_x{1};
    std::uint32_t storage_bindings{1};
    std::string_view entry_point{"main"};
    std::uint32_t push_constant_size{0};
  };

  /**
   *@brief Create a shader module and its descriptor layout on @p device
   *
   * Storage-buffer bindings are indexed contiguously from 0 up to
   * storage_bindings - 1. A non-zero push_constant_size declares the byte size
   * of the shader's push constant block starting at offset zero; it must be a
   * multiple of four and no larger than the device's maxPushConstantsSize.
   *
   *@pre @p device is not null, @p desc.spirv is non-empty, local_size_x
   * matches the SPIR-V module's LocalSize, storage_bindings is positive and
   * at most max_storage_bindings and matches the SPIR-V module's bindings,
   * @p desc.entry_point is non-empty and shorter than max_entry_point_size,
   * and push_constant_size matches the SPIR-V module's push constant block
   */
  explicit Shader(const LogicalDevice& device, const Desc& desc)
    : m_device(device.native_handle()), m_local_size_x(desc.local_size_x),
      m_storage_bindings(desc.storage_bindings),
      m_push_constant_size(desc.push_constant_size) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!desc.spirv.empty(), "shader SPIR-V is empty");
    PF_REQUIRE(desc.local_size_x > 0, "shader local size is zero");
    PF_REQUIRE(desc.storage_bindings > 0 && desc.storage_bindings <= max_storage_bindings,
               "shader storage binding count is out of range");
    PF_REQUIRE(!desc.entry_point.empty() &&
                   desc.entry_point.size() < max_entry_point_size,
               "shader entry point is empty or too long");
    PF_REQUIRE(desc.push_constant_size % 4 == 0,
               "shader push constant size is not a multiple of four");
    PF_REQUIRE(desc.push_constant_size <=
                   device.physical().properties().limits().max_push_constants_size(),
               "shader push constant size exceeds the device limit");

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
                                       m_local_size_x(other.m_local_size_x),
                                       m_storage_bindings(other.m_storage_bindings),
                                       m_push_constant_size(other.m_push_constant_size) {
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
      m_local_size_x = other.m_local_size_x;
      m_storage_bindings = other.m_storage_bindings;
      m_push_constant_size = other.m_push_constant_size;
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
  local_size_x() const PF_NOEXCEPT {
    return m_local_size_x;
  }

  [[nodiscard]] constexpr std::uint32_t
  storage_bindings() const PF_NOEXCEPT {
    return m_storage_bindings;
  }

  [[nodiscard]] constexpr std::uint32_t
  push_constant_size() const PF_NOEXCEPT {
    return m_push_constant_size;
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
    m_local_size_x = 1;
    m_storage_bindings = 1;
    m_push_constant_size = 0;
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkShaderModule m_shader{VK_NULL_HANDLE};
  VkDescriptorSetLayout m_set_layout{VK_NULL_HANDLE};
  std::array<char, max_entry_point_size> m_entry_point{};
  std::uint32_t m_local_size_x{1};
  std::uint32_t m_storage_bindings{1};
  std::uint32_t m_push_constant_size{0};
};

/**
 *@brief Owning handle to a compute pipeline built from a shader
 *
 * Uses the shader's descriptor set layout and push constant block size to
 * create a VkPipelineLayout and VkComputePipeline. The owner is singular and
 * the handle may be moved; destruction releases the Vulkan objects and must
 * not overlap device execution using them. The pipeline must not outlive
 * @p shader or its logical device.
 */
class Pipeline {
public:
  explicit Pipeline(const LogicalDevice& device, const Shader& shader)
    : m_device(device.native_handle()), m_local_size_x(shader.local_size_x()),
      m_push_constant_size(shader.push_constant_size()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!shader.is_null(), "shader handle is null");

    try {
      VkDescriptorSetLayout layout = shader.native_descriptor_layout();
      const VkPushConstantRange push_range{
          VK_SHADER_STAGE_COMPUTE_BIT, 0, m_push_constant_size};
      const VkPipelineLayoutCreateInfo layout_info{
          VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
          nullptr,
          0,
          1,
          &layout,
          m_push_constant_size != 0 ? 1u : 0u,
          m_push_constant_size != 0 ? &push_range : nullptr};
      throw_on_failure(
          vkCreatePipelineLayout(m_device, &layout_info, nullptr, &m_pipeline_layout));

      const VkPipelineShaderStageCreateInfo stage_info{
          VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          nullptr,
          0,
          VK_SHADER_STAGE_COMPUTE_BIT,
          shader.native_module(),
          shader.entry_point(),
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
    } catch (...) {
      destroy_();
      throw;
    }
  }

  ~Pipeline() { destroy_(); }

  Pipeline(const Pipeline&) PF_NOEXCEPT = delete;
  Pipeline&
  operator=(const Pipeline&) PF_NOEXCEPT = delete;

  Pipeline(Pipeline&& other) PF_NOEXCEPT
    : m_device(other.m_device),
      m_pipeline_layout(other.m_pipeline_layout),
      m_pipeline(other.m_pipeline),
      m_local_size_x(other.m_local_size_x),
      m_push_constant_size(other.m_push_constant_size) {
    other.reset_();
  }

  Pipeline&
  operator=(Pipeline&& other) PF_NOEXCEPT {
    if (this != &other) {
      destroy_();
      m_device = other.m_device;
      m_pipeline_layout = other.m_pipeline_layout;
      m_pipeline = other.m_pipeline;
      m_local_size_x = other.m_local_size_x;
      m_push_constant_size = other.m_push_constant_size;
      other.reset_();
    }
    return *this;
  }

  /**
   *@brief Record the pipeline's push constant bytes into @p command
   *
   * Sets the entire push constant block declared by this pipeline's layout at
   * offset zero for the compute stage.
   *
   *@pre this pipeline is not null, @p command is not null and is recording,
   * and @p bytes.size() equals push_constant_size()
   */
  void
  push_constants(VkCommandBuffer command, pf::BufferView bytes) const {
    PF_REQUIRE(!is_null(), "pipeline handle is null");
    PF_REQUIRE(command != VK_NULL_HANDLE, "command buffer handle is null");
    PF_REQUIRE(bytes.size == m_push_constant_size,
               "push constant size does not match pipeline layout");
    PF_REQUIRE(bytes.data != nullptr || bytes.size == 0, "push constant data is null");

    if (bytes.size != 0) {
      vkCmdPushConstants(command,
                         m_pipeline_layout,
                         VK_SHADER_STAGE_COMPUTE_BIT,
                         0,
                         static_cast<std::uint32_t>(bytes.size),
                         bytes.data);
    }
  }

  [[nodiscard]] constexpr VkPipelineLayout
  native_pipeline_layout() const PF_NOEXCEPT {
    return m_pipeline_layout;
  }

  [[nodiscard]] constexpr VkPipeline
  native_pipeline() const PF_NOEXCEPT {
    return m_pipeline;
  }

  [[nodiscard]] constexpr std::uint32_t
  local_size_x() const PF_NOEXCEPT {
    return m_local_size_x;
  }

  [[nodiscard]] constexpr std::uint32_t
  push_constant_size() const PF_NOEXCEPT {
    return m_push_constant_size;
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
    m_local_size_x = 1;
    m_push_constant_size = 0;
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkPipelineLayout m_pipeline_layout{VK_NULL_HANDLE};
  VkPipeline m_pipeline{VK_NULL_HANDLE};
  std::uint32_t m_local_size_x{1};
  std::uint32_t m_push_constant_size{0};
};

/**
 *@brief Owning handle to a descriptor pool and its fixed set of descriptor sets
 *
 * Mirrors CommandDispatcher: allocates N descriptor sets from one pool using
 * @p shader's descriptor set layout, reclaims them all with reset(), and
 * updates individual sets with update(). The dispatcher must not outlive the
 * logical device or @p shader.
 */
template <std::size_t N = 1>
class DescriptorDispatcher {
  static_assert(N > 0 && N <= std::numeric_limits<std::uint32_t>::max());

public:
  /**
   *@brief Create a descriptor pool and allocate N descriptor sets
   *
   *@pre @p device is not null and @p shader is not null
   */
  explicit DescriptorDispatcher(const LogicalDevice& device, const Shader& shader)
    : m_device(device.native_handle()), m_layout(shader.native_descriptor_layout()),
      m_storage_bindings(shader.storage_bindings()) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!shader.is_null(), "shader handle is null");

    try {
      const VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                           static_cast<std::uint32_t>(N) *
                                               m_storage_bindings};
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

  ~DescriptorDispatcher() { destroy_(); }

  DescriptorDispatcher(const DescriptorDispatcher&) PF_NOEXCEPT = delete;
  DescriptorDispatcher&
  operator=(const DescriptorDispatcher&) PF_NOEXCEPT = delete;

  DescriptorDispatcher(DescriptorDispatcher&& other) PF_NOEXCEPT
    : m_device(other.m_device),
      m_pool(other.m_pool),
      m_layout(other.m_layout),
      m_storage_bindings(other.m_storage_bindings),
      m_sets(other.m_sets) {
    other.reset_();
  }

  DescriptorDispatcher&
  operator=(DescriptorDispatcher&& other) PF_NOEXCEPT {
    if (this != &other) {
      destroy_();
      m_device = other.m_device;
      m_pool = other.m_pool;
      m_layout = other.m_layout;
      m_storage_bindings = other.m_storage_bindings;
      m_sets = other.m_sets;
      other.reset_();
    }
    return *this;
  }

  /**
   *@brief Reclaim and reallocate every descriptor set in this dispatcher
   *
   *@pre the dispatcher is not null
   */
  void
  reset() {
    PF_REQUIRE(!is_null(), "descriptor dispatcher is null");
    throw_on_failure(vkResetDescriptorPool(m_device, m_pool, 0));
    allocate_();
  }

  /**
   *@brief Bind @p buffer to @p binding in the descriptor set at @p index
   *
   *@pre @p buffer is not null, is bound to memory, and has StorageBuffer
   * usage, @p binding is less than the shader's storage binding count, and
   * @p index is less than N
   */
  void
  update(const Buffer& buffer, std::uint32_t binding, std::size_t index) const {
    PF_REQUIRE(index < N, "descriptor set index is out of range");
    PF_REQUIRE(m_sets[index] != VK_NULL_HANDLE, "descriptor set handle is null");
    PF_REQUIRE(binding < m_storage_bindings, "descriptor binding is out of range");
    PF_REQUIRE(!buffer.is_null(), "buffer handle is null");
    PF_REQUIRE(buffer.is_bound(), "buffer is not bound to memory");
    PF_REQUIRE((buffer.usage() & BufferUsageFlagBits::StorageBuffer).val() != 0,
               "buffer is not created with storage buffer usage");

    const VkDescriptorBufferInfo buffer_info{
        buffer.native_buffer(), 0, buffer.size_bytes()};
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
    m_storage_bindings = 1;
    m_sets.fill(VK_NULL_HANDLE);
  }

  VkDevice m_device{VK_NULL_HANDLE};
  VkDescriptorPool m_pool{VK_NULL_HANDLE};
  VkDescriptorSetLayout m_layout{VK_NULL_HANDLE};
  std::uint32_t m_storage_bindings{1};
  std::array<VkDescriptorSet, N> m_sets{};
};

/**
 *@brief Run a compute pipeline over @p buffer, waiting for completion
 *
 * Records transfer-to-shader and shader-to-transfer buffer barriers around
 * the dispatch, submits the command buffer through @p dispatcher signaling
 * @p signal, and waits for that ticket before returning. The caller may
 * reset and reuse @p dispatcher immediately after the call returns. The
 * upload/download copies and this dispatch must be submitted on the same
 * queue; cross-queue use requires semaphore waits.
 *
 *@pre @p dispatcher is not null and has no pending commands, @p signal is
 * not null, @p pipeline, @p descriptors and @p buffer are not null,
 * @p descriptors was created from the same shader as @p pipeline and its set
 * was bound to @p buffer, @p push_constants.size() equals
 * pipeline.push_constant_size() and its data is non-null when non-empty,
 * @p group_count_x is positive, and group_count_x * pipeline.local_size_x()
 * does not exceed buffer.size_bytes()
 */
[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const Pipeline& pipeline,
                 const DescriptorDispatcher<1>& descriptors,
                 const Buffer& buffer,
                 std::uint32_t group_count_x,
                 pf::BufferView push_constants = {});

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const Pipeline& pipeline,
                 const DescriptorDispatcher<1>& descriptors,
                 const Buffer& buffer,
                 std::uint32_t group_count_x,
                 pf::BufferView push_constants) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
  PF_REQUIRE(!pipeline.is_null(), "pipeline handle is null");
  PF_REQUIRE(!descriptors.is_null(), "descriptor dispatcher is null");
  VkDescriptorSet set = descriptors.native_set(0);
  PF_REQUIRE(set != VK_NULL_HANDLE, "descriptor set handle is null");
  PF_REQUIRE(!buffer.is_null(), "buffer handle is null");
  PF_REQUIRE(push_constants.size == pipeline.push_constant_size(),
             "push constant size does not match pipeline layout");
  PF_REQUIRE(push_constants.data != nullptr || push_constants.size == 0,
             "push constant data is null");
  PF_REQUIRE(group_count_x > 0, "compute group count is zero");
  PF_REQUIRE(static_cast<std::uint64_t>(group_count_x) * pipeline.local_size_x() <=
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

    vkCmdBindPipeline(
        command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.native_pipeline());
    vkCmdBindDescriptorSets(command,
                            VK_PIPELINE_BIND_POINT_COMPUTE,
                            pipeline.native_pipeline_layout(),
                            0,
                            1,
                            &set,
                            0,
                            nullptr);
    pipeline.push_constants(command, push_constants);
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
