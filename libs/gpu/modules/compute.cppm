module;

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <utility>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:compute;

import PixelForge.core;
import :command;
import :device;
import :instance;
import :memory;
import :pipeline;
import :shader;
import :sync;

export namespace pf::gpu {

/**
 *@brief Local workgroup dimensions of a compute shader
 */
struct GroupSize {
  std::uint32_t x{1};
  std::uint32_t y{1};
  std::uint32_t z{1};
};

/**
 *@brief Number of workgroups dispatched along each axis
 */
struct GroupCount {
  std::uint32_t x{1};
  std::uint32_t y{1};
  std::uint32_t z{1};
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
                            .entry_point = desc.entry_point}) {}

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

/**
 *@brief Compute pipeline composed with its local workgroup dimensions
 *
 * Holds a Pipeline created from a ComputeShader and the local size declared
 * by the SPIR-V module. Moves with the underlying pipeline.
 */
class ComputePipeline {
public:
  /**
   *@brief Create a compute pipeline on @p device from @p shader
   *
   *@pre @p device is not null, @p shader is not null
   */
  explicit ComputePipeline(const LogicalDevice& device, const ComputeShader& shader)
    : m_local_size(shader.local_size()), m_pipeline(make_pipeline_(device, shader)) {}

  ~ComputePipeline() = default;

  ComputePipeline(const ComputePipeline&) PF_NOEXCEPT = delete;
  ComputePipeline&
  operator=(const ComputePipeline&) PF_NOEXCEPT = delete;

  ComputePipeline(ComputePipeline&& other) PF_NOEXCEPT
    : m_local_size(other.m_local_size),
      m_pipeline(std::move(other.m_pipeline)) {
    other.m_local_size = {};
  }

  ComputePipeline&
  operator=(ComputePipeline&& other) PF_NOEXCEPT {
    if (this != &other) {
      m_local_size = other.m_local_size;
      m_pipeline = std::move(other.m_pipeline);
      other.m_local_size = {};
    }
    return *this;
  }

  [[nodiscard]] constexpr const Pipeline&
  pipeline() const PF_NOEXCEPT {
    return m_pipeline;
  }

  [[nodiscard]] constexpr VkPipelineLayout
  native_pipeline_layout() const PF_NOEXCEPT {
    return m_pipeline.native_pipeline_layout();
  }

  [[nodiscard]] constexpr VkPipeline
  native_pipeline() const PF_NOEXCEPT {
    return m_pipeline.native_pipeline();
  }

  [[nodiscard]] constexpr GroupSize
  local_size() const PF_NOEXCEPT {
    return m_local_size;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_pipeline.is_null();
  }

private:
  [[nodiscard]] static Pipeline
  make_pipeline_(const LogicalDevice& device, const ComputeShader& shader) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!shader.is_null(), "shader handle is null");

    VkDescriptorSetLayout descriptor_layout = shader.native_descriptor_layout();
    const VkPipelineLayoutCreateInfo layout_info{
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        nullptr,
        0,
        1,
        &descriptor_layout,
        0,
        nullptr};
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    throw_on_failure(vkCreatePipelineLayout(
        device.native_handle(), &layout_info, nullptr, &pipeline_layout));

    VkPipeline pipeline = VK_NULL_HANDLE;
    try {
      const VkPipelineShaderStageCreateInfo stage_info{
          VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          nullptr,
          0,
          to_native(shader.type()),
          shader.native_module(),
          shader.entry_point(),
          nullptr};
      const VkComputePipelineCreateInfo pipeline_info{
          VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
          nullptr,
          0,
          stage_info,
          pipeline_layout,
          VK_NULL_HANDLE,
          0};
      throw_on_failure(vkCreateComputePipelines(
          device.native_handle(), VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline));
      return Pipeline{device, pipeline_layout, pipeline};
    } catch (...) {
      if (pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(device.native_handle(), pipeline, nullptr);
      }
      vkDestroyPipelineLayout(device.native_handle(), pipeline_layout, nullptr);
      throw;
    }
  }

  GroupSize m_local_size{};
  Pipeline m_pipeline;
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

  explicit DescriptorDispatcher(const LogicalDevice& device, const ComputeShader& shader)
    : DescriptorDispatcher(device, shader.shader()) {}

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
 * was bound to @p buffer, and group_count components are positive
 */
[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const ComputePipeline& pipeline,
                 const DescriptorDispatcher<1>& descriptors,
                 const Buffer& buffer,
                 GroupCount group_count);

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const ComputePipeline& pipeline,
                 const DescriptorDispatcher<1>& descriptors,
                 const Buffer& buffer,
                 GroupCount group_count) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
  PF_REQUIRE(!pipeline.is_null(), "pipeline handle is null");
  PF_REQUIRE(!descriptors.is_null(), "descriptor dispatcher is null");
  VkDescriptorSet set = descriptors.native_set(0);
  PF_REQUIRE(set != VK_NULL_HANDLE, "descriptor set handle is null");
  PF_REQUIRE(!buffer.is_null(), "buffer handle is null");
  PF_REQUIRE(group_count.x > 0 && group_count.y > 0 && group_count.z > 0,
             "compute group count is zero");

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
    vkCmdDispatch(command, group_count.x, group_count.y, group_count.z);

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
