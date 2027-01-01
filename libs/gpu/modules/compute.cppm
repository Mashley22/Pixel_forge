module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:compute;

import PixelForge.core;
import :binder;
import :bindings;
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
template <ShaderBindings_c auto Bindings = default_storage_bindings>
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

  [[nodiscard]] constexpr const Shader<Bindings>&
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
    return Shader<Bindings>::storage_bindings();
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_shader.is_null();
  }

private:
  using shader_desc = typename Shader<Bindings>::Desc;

  [[nodiscard]] static GroupSize
  checked_local_size_(GroupSize size) {
    PF_REQUIRE(size.x > 0 && size.y > 0 && size.z > 0, "shader local size is zero");
    return size;
  }

  GroupSize m_local_size{};
  Shader<Bindings> m_shader;
};

/**
 *@brief Compute pipeline composed with its local workgroup dimensions
 *
 * Holds a Pipeline created from a ComputeShader and the local size declared
 * by the SPIR-V module. Moves with the underlying pipeline.
 */
template <ShaderBindings_c auto Bindings = default_storage_bindings>
class ComputePipeline {
public:
  /**
   *@brief Create a compute pipeline on @p device from @p shader
   *
   *@pre @p device is not null, @p shader is not null
   */
  explicit ComputePipeline(const LogicalDevice& device,
                           const ComputeShader<Bindings>& shader)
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

  [[nodiscard]] constexpr const Pipeline<Bindings>&
  pipeline() const PF_NOEXCEPT {
    return m_pipeline;
  }

  [[nodiscard]] static constexpr std::array<StorageBufferBinding, Bindings.size()>
  bindings() PF_NOEXCEPT {
    return Pipeline<Bindings>::bindings();
  }

  [[nodiscard]] static constexpr std::uint32_t
  storage_bindings() PF_NOEXCEPT {
    return Pipeline<Bindings>::storage_bindings();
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
  [[nodiscard]] static Pipeline<Bindings>
  make_pipeline_(const LogicalDevice& device, const ComputeShader<Bindings>& shader) {
    PF_REQUIRE(!device.is_null(), "logical device handle is null");
    PF_REQUIRE(!shader.is_null(), "shader handle is null");

    VkPipelineLayout pipeline_layout =
        Pipeline<Bindings>::make_layout(device, shader.shader());

    VkPipeline pipeline = VK_NULL_HANDLE;
    try {
      const VkPipelineShaderStageCreateInfo stage_info{
          .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .pNext = nullptr,
          .flags = 0,
          .stage = VK_SHADER_STAGE_COMPUTE_BIT,
          .module = shader.native_module(),
          .pName = shader.entry_point(),
          .pSpecializationInfo = nullptr};
      const VkComputePipelineCreateInfo pipeline_info{
          .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
          .pNext = nullptr,
          .flags = 0,
          .stage = stage_info,
          .layout = pipeline_layout,
          .basePipelineHandle = VK_NULL_HANDLE,
          .basePipelineIndex = 0};
      throw_on_failure(vkCreateComputePipelines(
          device.native_handle(), VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline));
      return Pipeline<Bindings>{device, pipeline_layout, pipeline};
    } catch (...) {
      if (pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(device.native_handle(), pipeline, nullptr);
      }
      vkDestroyPipelineLayout(device.native_handle(), pipeline_layout, nullptr);
      throw;
    }
  }

  GroupSize m_local_size{};
  Pipeline<Bindings> m_pipeline;
};

/**
 *@brief Shader access flags declared by @p Bindings at @p index
 *
 * Unspecified (None) access implies both read and write.
 */
template <ShaderBindings_c auto Bindings = default_storage_bindings>
[[nodiscard]] constexpr VkAccessFlags
binding_access_flags(std::size_t index) PF_NOEXCEPT {
  PF_REQUIRE(index < Bindings.size(), "binding index is out of range");
  const AccessFlags flags = Bindings[index].flags;
  if (flags == AccessFlagBits::None) {
    return VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
  }
  VkAccessFlags access = VK_ACCESS_NONE;
  if ((flags & AccessFlagBits::Read).val != 0) {
    access |= VK_ACCESS_SHADER_READ_BIT;
  }
  if ((flags & AccessFlagBits::Write).val != 0) {
    access |= VK_ACCESS_SHADER_WRITE_BIT;
  }
  return access;
}

[[nodiscard]] constexpr VkPipelineStageFlags
usage_stage_mask(UsageFlags usage) PF_NOEXCEPT {
  VkPipelineStageFlags stages = VK_PIPELINE_STAGE_NONE;
  if ((usage & UsageFlagBits::Transfer).val != 0) {
    stages |= VK_PIPELINE_STAGE_TRANSFER_BIT;
  }
  if ((usage & UsageFlagBits::Compute).val != 0) {
    stages |= VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
  }
  return stages;
}

[[nodiscard]] constexpr VkAccessFlags
usage_access_mask(UsageFlags usage, VkAccessFlags compute_access) PF_NOEXCEPT {
  VkAccessFlags access = VK_ACCESS_NONE;
  if ((usage & UsageFlagBits::Transfer).val != 0) {
    access |= VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  }
  if ((usage & UsageFlagBits::Compute).val != 0) {
    access |= compute_access;
  }
  return access;
}

/**
 *@brief Run a compute pipeline over the buffers bound in @p binder, waiting
 * for completion
 *
 * Records buffer memory barriers transitioning each bound storage buffer
 * region from @p previous_usage into the compute stage and from the compute
 * stage into @p next_usage, with the compute access mask derived from
 * @p Bindings. Submits the command buffer through @p dispatcher signaling
 * @p signal, and waits for that ticket before returning. The caller may
 * reset and reuse @p dispatcher immediately after the call returns. The
 * upload/download copies and this dispatch must be submitted on the same
 * queue; cross-queue use requires semaphore waits.
 *
 *@pre @p dispatcher is not null and has no pending commands, @p signal is
 * not null, @p pipeline and @p binder are not null, every binding of
 * @p Bindings is bound in @p binder, @p binder was carved from a pool
 * created from the same shader as @p pipeline, group_count components are
 * positive, and @p previous_usage and @p next_usage contain only defined
 * UsageFlagBits
 */
template <ShaderBindings_c auto Bindings = default_storage_bindings>
[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const ComputePipeline<Bindings>& pipeline,
                 const Binder<Bindings>& binder,
                 GroupCount group_count,
                 UsageFlags previous_usage,
                 UsageFlags next_usage);

} // namespace pf::gpu

namespace pf::gpu {

template <ShaderBindings_c auto Bindings>
[[nodiscard]] TimelineSemaphore::ticket_t
dispatch_compute(CommandDispatcher<1>& dispatcher,
                 const TimelineSemaphore& signal,
                 const ComputePipeline<Bindings>& pipeline,
                 const Binder<Bindings>& binder,
                 GroupCount group_count,
                 UsageFlags previous_usage,
                 UsageFlags next_usage) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
  PF_REQUIRE(!pipeline.is_null(), "pipeline handle is null");
  PF_REQUIRE(!binder.is_null(), "binder is null");
  PF_REQUIRE(binder.native_set() != VK_NULL_HANDLE, "descriptor set handle is null");
  for (std::size_t i = 0; i < Bindings.size(); ++i) {
    PF_REQUIRE(!binder.storage(Bindings[i].binding).is_null(),
               "binding has no storage buffer bound");
    PF_REQUIRE(!binder.storage(Bindings[i].binding).buffer()->is_null(),
               "buffer handle is null");
  }
  PF_REQUIRE(group_count.x > 0 && group_count.y > 0 && group_count.z > 0,
             "compute group count is zero");
  constexpr UsageFlags known_usage =
      UsageFlags(UsageFlagBits::Transfer) | UsageFlags(UsageFlagBits::Compute);
  PF_REQUIRE((previous_usage.val & ~known_usage.val) == 0, "unknown previous usage flag");
  PF_REQUIRE((next_usage.val & ~known_usage.val) == 0, "unknown next usage flag");

  constexpr VkAccessFlags compute_access = [] {
    VkAccessFlags access = VK_ACCESS_NONE;
    for (std::size_t i = 0; i < Bindings.size(); ++i) {
      access |= binding_access_flags<Bindings>(i);
    }
    return access;
  }();
  const VkPipelineStageFlags previous_stage = usage_stage_mask(previous_usage);
  const VkAccessFlags previous_access = usage_access_mask(previous_usage, compute_access);
  const VkPipelineStageFlags next_stage = usage_stage_mask(next_usage);
  const VkAccessFlags next_access = usage_access_mask(next_usage, compute_access);

  dispatcher.reset();
  dispatcher.record([&](CommandDispatcher<1>& self) {
    VkCommandBuffer command = self.command_buffers()[0];
    if (previous_stage != VK_PIPELINE_STAGE_NONE) {
      std::array<VkBufferMemoryBarrier, Bindings.size()> to_compute{};
      for (std::size_t i = 0; i < Bindings.size(); ++i) {
        const StorageBuffer& storage = binder.storage(Bindings[i].binding);
        to_compute[i] =
            VkBufferMemoryBarrier{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                                  .pNext = nullptr,
                                  .srcAccessMask = previous_access,
                                  .dstAccessMask = compute_access,
                                  .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                  .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                  .buffer = storage.buffer()->native_buffer(),
                                  .offset = storage.offset_bytes(),
                                  .size = storage.size_bytes()};
      }
      vkCmdPipelineBarrier(command,
                           previous_stage,
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           0,
                           0,
                           nullptr,
                           static_cast<std::uint32_t>(Bindings.size()),
                           to_compute.data(),
                           0,
                           nullptr);
    }

    VkDescriptorSet set = binder.native_set();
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

    if (next_stage != VK_PIPELINE_STAGE_NONE) {
      std::array<VkBufferMemoryBarrier, Bindings.size()> from_compute{};
      for (std::size_t i = 0; i < Bindings.size(); ++i) {
        const StorageBuffer& storage = binder.storage(Bindings[i].binding);
        from_compute[i] =
            VkBufferMemoryBarrier{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                                  .pNext = nullptr,
                                  .srcAccessMask = compute_access,
                                  .dstAccessMask = next_access,
                                  .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                  .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                  .buffer = storage.buffer()->native_buffer(),
                                  .offset = storage.offset_bytes(),
                                  .size = storage.size_bytes()};
      }
      vkCmdPipelineBarrier(command,
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           next_stage,
                           0,
                           0,
                           nullptr,
                           static_cast<std::uint32_t>(Bindings.size()),
                           from_compute.data(),
                           0,
                           nullptr);
    }
  });

  const auto ticket =
      dispatcher.submit(std::span<const TimelineSemaphore, 1>{&signal, 1})[0];
  signal.wait(ticket);
  return ticket;
}

} // namespace pf::gpu
