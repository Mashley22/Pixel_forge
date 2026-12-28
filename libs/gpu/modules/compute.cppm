module;

#include <concepts>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:compute;

import PixelForge.core;
import :binder;
import :command;
import :device;
import :instance;
import :memory;
import :pipeline;
import :shader;
import :storage_buffer;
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
 * Holds a Shader and the local size declared by the SPIR-V module. Moves
 * with the underlying shader.
 */
template <std::uint32_t StorageBindings = 1>
class ComputeShader {
public:
  struct Desc {
    std::span<const std::uint32_t> spirv;
    GroupSize local_size{};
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
               shader_desc{.spirv = desc.spirv, .entry_point = desc.entry_point}) {}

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

  [[nodiscard]] constexpr const Shader<StorageBindings>&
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

  [[nodiscard]] constexpr GroupSize
  local_size() const PF_NOEXCEPT {
    return m_local_size;
  }

  [[nodiscard]] static constexpr std::uint32_t
  storage_bindings() PF_NOEXCEPT {
    return StorageBindings;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_shader.is_null();
  }

private:
  using shader_desc = typename Shader<StorageBindings>::Desc;

  [[nodiscard]] static GroupSize
  checked_local_size_(GroupSize size) {
    PF_REQUIRE(size.x > 0 && size.y > 0 && size.z > 0, "shader local size is zero");
    return size;
  }

  GroupSize m_local_size{};
  Shader<StorageBindings> m_shader;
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
  template <std::uint32_t StorageBindings>
  explicit ComputePipeline(const LogicalDevice& device,
                           const ComputeShader<StorageBindings>& shader)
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
  template <std::uint32_t StorageBindings>
  [[nodiscard]] static Pipeline
  make_pipeline_(const LogicalDevice& device,
                 const ComputeShader<StorageBindings>& shader) {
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
          VK_SHADER_STAGE_COMPUTE_BIT,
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
 *@brief Run a compute pipeline over @p storage, waiting for completion
 *
 * Records transfer-to-shader and shader-to-transfer buffer barriers over
 * @p storage's region around the dispatch, submits the command buffer
 * through @p dispatcher signaling @p signal, and waits for that ticket before
 * returning. The caller may reset and reuse @p dispatcher immediately after
 * the call returns. The upload/download copies and this dispatch must be
 * submitted on the same queue; cross-queue use requires semaphore waits.
 *
 *@pre @p dispatcher is not null and has no pending commands, @p signal is
 * not null, @p pipeline, @p binder and @p storage are not null, @p storage's
 * buffer is bound and its region lies within it, its offset and size are
 * multiples of 4, @p binder was created from the same shader as @p pipeline
 * and its set was bound to @p storage, and group_count components are positive
 */
[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const ComputePipeline& pipeline,
                 const Binder<1>& binder,
                 const StorageBuffer& storage,
                 GroupCount group_count);

/**
 *@brief Dispatch over a Buffer or a StorageBuffer view
 */
template <typename Storage>
  requires(std::same_as<std::remove_cvref_t<Storage>, Buffer> ||
           std::same_as<std::remove_cvref_t<Storage>, StorageBuffer>)
[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const ComputePipeline& pipeline,
                 const Binder<1>& binder,
                 const Storage& storage,
                 GroupCount group_count) {
  return dispatch_compute(
      dispatcher, signal, pipeline, binder, as_storage_buffer(storage), group_count);
}

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const ComputePipeline& pipeline,
                 const Binder<1>& binder,
                 const StorageBuffer& storage,
                 GroupCount group_count) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
  PF_REQUIRE(!pipeline.is_null(), "pipeline handle is null");
  PF_REQUIRE(!binder.is_null(), "binder is null");
  VkDescriptorSet set = binder.native_set(0);
  PF_REQUIRE(set != VK_NULL_HANDLE, "descriptor set handle is null");
  const std::uint64_t size_bytes = storage.region_size_bytes();
  const Buffer& buffer = *storage.buffer();
  PF_REQUIRE(buffer.is_bound(), "buffer is not bound to memory");
  PF_REQUIRE(storage.offset_bytes() % 4 == 0 && size_bytes % 4 == 0,
             "storage buffer barrier offset and size must be multiples of 4");
  PF_REQUIRE(group_count.x > 0 && group_count.y > 0 && group_count.z > 0,
             "compute group count is zero");

  dispatcher.reset();
  dispatcher.record([&](CommandDispatcher<1>& self) {
    VkCommandBuffer command = self.command_buffers()[0];
    const VkBufferMemoryBarrier transfer_to_shader{
        VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        nullptr,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
        VK_QUEUE_FAMILY_IGNORED,
        VK_QUEUE_FAMILY_IGNORED,
        buffer.native_buffer(),
        storage.offset_bytes(),
        size_bytes};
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
        storage.offset_bytes(),
        size_bytes};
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
