#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <volk.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;
import PixelForge.gpu_test_helpers;

using pf::RequireFail;
using pf::gpu::AccessFlagBits;
using pf::gpu::AccessFlags;
using pf::gpu::Binder;
using pf::gpu::BinderPool;
using pf::gpu::Buffer;
using pf::gpu::BufferUsageFlagBits;
using pf::gpu::BufferUsageFlags;
using pf::gpu::CommandDispatcher;
using pf::gpu::ComputePipeline;
using pf::gpu::ComputeShader;
using pf::gpu::default_storage_bindings;
using pf::gpu::download;
using pf::gpu::GroupCount;
using pf::gpu::GroupSize;
using pf::gpu::Pipeline;
using pf::gpu::Shader;
using pf::gpu::StorageBuffer;
using pf::gpu::StorageBufferBinding;
using pf::gpu::TimelineSemaphore;
using pf::gpu::upload;
using pf::gpu::UsageFlagBits;
using pf::gpu::UsageFlags;
using pf::gpu_test_helpers::atom_align_up;
using pf::gpu_test_helpers::loader_available;
using pf::gpu_test_helpers::make_instance;
using pf::gpu_test_helpers::make_logical_device;

namespace {

[[nodiscard]] std::vector<std::uint32_t>
load_spirv(const char* path = PF_GPU_COMPUTE_SHADER_PATH) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    FAIL("cannot open compute shader: " << path);
  }
  file.seekg(0, std::ios::end);
  const auto size = file.tellg();
  REQUIRE(size > 0);
  REQUIRE(size % 4 == 0);
  file.seekg(0, std::ios::beg);
  std::vector<std::uint32_t> spirv(static_cast<std::size_t>(size) / 4);
  file.read(reinterpret_cast<char*>(spirv.data()), size);
  return spirv;
}

inline constexpr std::array<StorageBufferBinding, 2> two_bindings{
    StorageBufferBinding{.set = 0, .binding = 0},
    StorageBufferBinding{.set = 0, .binding = 1}};

inline constexpr std::array<StorageBufferBinding, 2> sparse_bindings{
    StorageBufferBinding{.set = 0, .binding = 0},
    StorageBufferBinding{.set = 0,
                         .binding = 3,
                         .flags = AccessFlags(AccessFlagBits::Read) |
                                  AccessFlags(AccessFlagBits::Write)}};

inline constexpr std::array<StorageBufferBinding, 1> read_write_bindings{
    StorageBufferBinding{.set = 0,
                         .binding = 0,
                         .flags = AccessFlags(AccessFlagBits::Read) |
                                  AccessFlags(AccessFlagBits::Write)}};

inline constexpr std::array<StorageBufferBinding, 2> mixed_access_bindings{
    StorageBufferBinding{
        .set = 0, .binding = 0, .flags = AccessFlags(AccessFlagBits::Read)},
    StorageBufferBinding{
        .set = 0, .binding = 1, .flags = AccessFlags(AccessFlagBits::Write)}};

static_assert(pf::gpu::ShaderBindings_c<decltype(two_bindings)>);
static_assert(pf::gpu::binding_access_flags<default_storage_bindings>(0) ==
              (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT));
static_assert(pf::gpu::binding_access_flags<read_write_bindings>(0) ==
              (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT));
static_assert(pf::gpu::binding_access_flags<sparse_bindings>(0) ==
              (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT));
static_assert(pf::gpu::binding_access_flags<sparse_bindings>(1) ==
              (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT));
static_assert(pf::gpu::binding_access_flags<mixed_access_bindings>(0) ==
              VK_ACCESS_SHADER_READ_BIT);
static_assert(pf::gpu::binding_access_flags<mixed_access_bindings>(1) ==
              VK_ACCESS_SHADER_WRITE_BIT);
static_assert(pf::gpu::binding_access_flags<std::array<StorageBufferBinding, 1>{
                  StorageBufferBinding{.flags = AccessFlags(AccessFlagBits::Read)}}>(0) ==
              VK_ACCESS_SHADER_READ_BIT);
static_assert(pf::gpu::binding_access_flags<std::array<StorageBufferBinding, 1>{
                  StorageBufferBinding{.flags = AccessFlags(AccessFlagBits::Write)}}>(
                  0) == VK_ACCESS_SHADER_WRITE_BIT);
static_assert(pf::gpu::usage_stage_mask(UsageFlags(UsageFlagBits::None)) ==
              VK_PIPELINE_STAGE_NONE);
static_assert(pf::gpu::usage_stage_mask(UsageFlags(UsageFlagBits::Transfer)) ==
              VK_PIPELINE_STAGE_TRANSFER_BIT);
static_assert(pf::gpu::usage_stage_mask(UsageFlags(UsageFlagBits::Compute)) ==
              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
static_assert(pf::gpu::usage_stage_mask(UsageFlags(UsageFlagBits::Transfer) |
                                        UsageFlags(UsageFlagBits::Compute)) ==
              (VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT));
static_assert(pf::gpu::usage_access_mask(UsageFlags(UsageFlagBits::None),
                                         VK_ACCESS_NONE) == VK_ACCESS_NONE);
static_assert(pf::gpu::usage_access_mask(UsageFlags(UsageFlagBits::Transfer),
                                         VK_ACCESS_NONE) ==
              (VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT));
static_assert(pf::gpu::usage_access_mask(UsageFlags(UsageFlagBits::Compute),
                                         VK_ACCESS_SHADER_READ_BIT) ==
              VK_ACCESS_SHADER_READ_BIT);
static_assert(pf::gpu::usage_access_mask(UsageFlags(UsageFlagBits::Transfer) |
                                             UsageFlags(UsageFlagBits::Compute),
                                         VK_ACCESS_SHADER_WRITE_BIT) ==
              (VkAccessFlags{VK_ACCESS_TRANSFER_READ_BIT} |
               VkAccessFlags{VK_ACCESS_TRANSFER_WRITE_BIT} |
               VkAccessFlags{VK_ACCESS_SHADER_WRITE_BIT}));
static_assert(!pf::gpu::ShaderBindings_c<std::uint32_t>);

struct BoundBuffer {
  pf::gpu::Reservation memory;
  Buffer buffer;
};

[[nodiscard]] BoundBuffer
make_bound_buffer(const pf::gpu::LogicalDevice& device,
                  std::uint64_t size_bytes,
                  BufferUsageFlags usage,
                  pf::gpu::MemoryPropertyFlags required) {
  Buffer buffer{device, Buffer::Desc{.size_bytes = size_bytes, .use = usage}};
  const auto requirements = buffer.memory_requirements();
  const auto atom = device.physical().properties().limits().non_coherent_atom_size();
  const pf::gpu::DeviceMemoryProperties properties{device.physical()};
  const auto staging_class =
      pf::gpu::find_class(properties, required, requirements.class_index_bits);
  REQUIRE(staging_class.has_value());
  pf::gpu::Reservation memory{
      device, *staging_class, atom_align_up(requirements.size_bytes, atom)};
  buffer.bind(memory);
  return {.memory = std::move(memory), .buffer = std::move(buffer)};
}

} // namespace

PF_TEST_CASE("compute kernel doubles a storage buffer", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  constexpr std::size_t element_count = 64;
  constexpr std::uint64_t data_size = element_count * sizeof(std::uint32_t);
  const auto spirv = load_spirv();
  const ComputeShader shader{
      result->device,
      ComputeShader<>::Desc{.spirv = spirv, .local_size = GroupSize{.x = 64}}};
  CHECK_FALSE(shader.is_null());
  CHECK(shader.local_size().x == 64u);
  CHECK(shader.local_size().y == 1u);
  CHECK(shader.local_size().z == 1u);
  const ComputePipeline pipeline{result->device, shader};
  CHECK_FALSE(pipeline.is_null());
  CHECK(pipeline.native_pipeline() != VK_NULL_HANDLE);
  CHECK(pipeline.native_pipeline_layout() != VK_NULL_HANDLE);
  CHECK(pipeline.local_size().x == 64u);
  CHECK(pipeline.local_size().y == 1u);
  CHECK(pipeline.local_size().z == 1u);

  constexpr BufferUsageFlags storage_usage =
      BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
      BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
      BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  BoundBuffer data = make_bound_buffer(
      result->device,
      data_size,
      storage_usage,
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal));

  constexpr auto host_visible =
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostVisible) |
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostCoherent);
  BoundBuffer upload_staging =
      make_bound_buffer(result->device,
                        data_size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferSrc),
                        host_visible);
  BoundBuffer download_staging =
      make_bound_buffer(result->device,
                        data_size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferDst),
                        host_visible);

  std::array<std::uint32_t, element_count> input{};
  std::array<std::uint32_t, element_count> output{};
  for (std::size_t i = 0; i < input.size(); ++i) {
    input[i] = static_cast<std::uint32_t>(i + 1);
  }

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};

  (void) upload_staging.buffer.map();
  const auto upload_ticket =
      upload(dispatcher,
             signal,
             upload_staging.buffer,
             data.buffer,
             pf::BufferView::from(std::as_bytes(std::span{input})));
  CHECK(upload_ticket == 1);
  upload_staging.buffer.unmap();

  BinderPool<1> binder_pool{result->device, shader.shader()};
  Binder binder{binder_pool};
  binder.update(StorageBuffer{&data.buffer}, 0);

  const auto dispatch_ticket =
      pf::gpu::dispatch_compute(dispatcher,
                                signal,
                                pipeline,
                                binder,
                                GroupCount{},
                                UsageFlags(UsageFlagBits::Transfer),
                                UsageFlags(UsageFlagBits::Transfer));
  CHECK(dispatch_ticket == 2);

  (void) download_staging.buffer.map();
  const auto download_ticket =
      download(dispatcher,
               signal,
               download_staging.buffer,
               data.buffer,
               pf::Buffer::from(std::as_writable_bytes(std::span{output})));
  CHECK(download_ticket == 3);
  download_staging.buffer.unmap();

  for (std::size_t i = 0; i < output.size(); ++i) {
    CHECK(output[i] == input[i] * 2u);
  }

  binder_pool.reset();
  Binder rebound{binder_pool};
  rebound.update(StorageBuffer{&data.buffer}, 0);
  const auto repeat_ticket =
      pf::gpu::dispatch_compute(dispatcher,
                                signal,
                                pipeline,
                                rebound,
                                GroupCount{},
                                UsageFlags(UsageFlagBits::Transfer),
                                UsageFlags(UsageFlagBits::Transfer));
  CHECK(repeat_ticket == 4);
  (void) download_staging.buffer.map();
  const auto readback_ticket =
      download(dispatcher,
               signal,
               download_staging.buffer,
               data.buffer,
               pf::Buffer::from(std::as_writable_bytes(std::span{output})));
  CHECK(readback_ticket == 5);
  download_staging.buffer.unmap();
  for (std::size_t i = 0; i < output.size(); ++i) {
    CHECK(output[i] == input[i] * 4u);
  }
}

PF_TEST_CASE("3D compute dispatch doubles a storage buffer", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  constexpr std::size_t element_count = 192;
  constexpr std::uint64_t data_size = element_count * sizeof(std::uint32_t);
  const auto spirv = load_spirv(PF_GPU_COMPUTE_SHADER_3D_PATH);
  const ComputeShader shader{
      result->device,
      ComputeShader<>::Desc{.spirv = spirv,
                            .local_size = GroupSize{.x = 4, .y = 2, .z = 2}}};
  CHECK(shader.local_size().x == 4u);
  CHECK(shader.local_size().y == 2u);
  CHECK(shader.local_size().z == 2u);
  const ComputePipeline pipeline{result->device, shader};
  CHECK(pipeline.local_size().x == 4u);
  CHECK(pipeline.local_size().y == 2u);
  CHECK(pipeline.local_size().z == 2u);

  constexpr BufferUsageFlags storage_usage =
      BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
      BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
      BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  BoundBuffer data = make_bound_buffer(
      result->device,
      data_size,
      storage_usage,
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal));

  constexpr auto host_visible =
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostVisible) |
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostCoherent);
  BoundBuffer upload_staging =
      make_bound_buffer(result->device,
                        data_size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferSrc),
                        host_visible);
  BoundBuffer download_staging =
      make_bound_buffer(result->device,
                        data_size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferDst),
                        host_visible);

  std::array<std::uint32_t, element_count> input{};
  std::array<std::uint32_t, element_count> output{};
  for (std::size_t i = 0; i < input.size(); ++i) {
    input[i] = static_cast<std::uint32_t>(i + 1);
  }

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};

  (void) upload_staging.buffer.map();
  (void) upload(dispatcher,
                signal,
                upload_staging.buffer,
                data.buffer,
                pf::BufferView::from(std::as_bytes(std::span{input})));
  upload_staging.buffer.unmap();

  BinderPool<1> binder_pool{result->device, shader.shader()};
  Binder binder{binder_pool};
  binder.update(StorageBuffer{&data.buffer}, 0);
  (void) pf::gpu::dispatch_compute(dispatcher,
                                   signal,
                                   pipeline,
                                   binder,
                                   GroupCount{.x = 2, .y = 3, .z = 2},
                                   UsageFlags(UsageFlagBits::Transfer),
                                   UsageFlags(UsageFlagBits::Transfer));

  (void) download_staging.buffer.map();
  (void) download(dispatcher,
                  signal,
                  download_staging.buffer,
                  data.buffer,
                  pf::Buffer::from(std::as_writable_bytes(std::span{output})));
  download_staging.buffer.unmap();

  for (std::size_t i = 0; i < output.size(); ++i) {
    CHECK(output[i] == input[i] * 2u);
  }
}

PF_TEST_CASE("dispatch_compute deduces barriers from explicit usages", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  constexpr std::size_t element_count = 64;
  constexpr std::uint64_t data_size = element_count * sizeof(std::uint32_t);
  const auto spirv = load_spirv();
  const ComputeShader<read_write_bindings> shader{
      result->device,
      ComputeShader<read_write_bindings>::Desc{.spirv = spirv,
                                               .local_size = GroupSize{.x = 64}}};
  const ComputePipeline<read_write_bindings> pipeline{result->device, shader};

  constexpr BufferUsageFlags storage_usage =
      BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
      BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
      BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  BoundBuffer data = make_bound_buffer(
      result->device,
      data_size,
      storage_usage,
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal));

  constexpr auto host_visible =
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostVisible) |
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostCoherent);
  BoundBuffer upload_staging =
      make_bound_buffer(result->device,
                        data_size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferSrc),
                        host_visible);
  BoundBuffer download_staging =
      make_bound_buffer(result->device,
                        data_size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferDst),
                        host_visible);

  std::array<std::uint32_t, element_count> input{};
  std::array<std::uint32_t, element_count> output{};
  for (std::size_t i = 0; i < input.size(); ++i) {
    input[i] = static_cast<std::uint32_t>(i + 1);
  }

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};

  (void) upload_staging.buffer.map();
  (void) upload(dispatcher,
                signal,
                upload_staging.buffer,
                data.buffer,
                pf::BufferView::from(std::as_bytes(std::span{input})));
  upload_staging.buffer.unmap();

  BinderPool<1> binder_pool{result->device, shader.shader()};
  Binder<read_write_bindings> binder{binder_pool};
  binder.update(StorageBuffer{&data.buffer}, 0);

  (void) pf::gpu::dispatch_compute(dispatcher,
                                   signal,
                                   pipeline,
                                   binder,
                                   GroupCount{},
                                   UsageFlags(UsageFlagBits::Transfer),
                                   UsageFlags(UsageFlagBits::Compute));
  (void) pf::gpu::dispatch_compute(dispatcher,
                                   signal,
                                   pipeline,
                                   binder,
                                   GroupCount{},
                                   UsageFlags(UsageFlagBits::Compute),
                                   UsageFlags(UsageFlagBits::Compute));
  (void) pf::gpu::dispatch_compute(dispatcher,
                                   signal,
                                   pipeline,
                                   binder,
                                   GroupCount{},
                                   UsageFlags(UsageFlagBits::Compute),
                                   UsageFlags(UsageFlagBits::Transfer));

  (void) download_staging.buffer.map();
  (void) download(dispatcher,
                  signal,
                  download_staging.buffer,
                  data.buffer,
                  pf::Buffer::from(std::as_writable_bytes(std::span{output})));
  download_staging.buffer.unmap();

  for (std::size_t i = 0; i < output.size(); ++i) {
    CHECK(output[i] == input[i] * 8u);
  }
}

PF_TEST_CASE("compute dispatch over a partial storage buffer view", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  VkPhysicalDeviceProperties native_properties{};
  vkGetPhysicalDeviceProperties(result->device.physical().native_handle(),
                                &native_properties);
  const std::uint64_t descriptor_alignment = std::max<std::uint64_t>(
      4u, native_properties.limits.minStorageBufferOffsetAlignment);

  constexpr std::uint32_t region_elements = 64;
  const std::uint64_t offset_bytes =
      atom_align_up(37u * sizeof(std::uint32_t), descriptor_alignment);
  const auto region_start =
      static_cast<std::size_t>(offset_bytes / sizeof(std::uint32_t));
  constexpr std::size_t suffix_elements = 25;
  const std::size_t element_count = region_start + region_elements + suffix_elements;
  const std::uint64_t region_bytes = region_elements * sizeof(std::uint32_t);
  const std::uint64_t atom =
      result->device.physical().properties().limits().non_coherent_atom_size();
  const std::uint64_t data_size =
      atom_align_up(element_count * sizeof(std::uint32_t), atom);

  const auto spirv = load_spirv();
  const ComputeShader shader{
      result->device,
      ComputeShader<>::Desc{.spirv = spirv, .local_size = GroupSize{.x = 64}}};
  const ComputePipeline pipeline{result->device, shader};

  constexpr BufferUsageFlags storage_usage =
      BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
      BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
      BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  BoundBuffer data = make_bound_buffer(
      result->device,
      data_size,
      storage_usage,
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal));

  constexpr auto host_visible =
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostVisible) |
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostCoherent);
  BoundBuffer upload_staging =
      make_bound_buffer(result->device,
                        data_size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferSrc),
                        host_visible);
  BoundBuffer download_staging =
      make_bound_buffer(result->device,
                        data_size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferDst),
                        host_visible);

  std::vector<std::uint32_t> input(element_count);
  std::vector<std::uint32_t> output(element_count, 0u);
  for (std::size_t i = 0; i < input.size(); ++i) {
    input[i] = static_cast<std::uint32_t>(i + 1u);
  }

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};

  (void) upload_staging.buffer.map();
  (void) upload(dispatcher,
                signal,
                upload_staging.buffer,
                data.buffer,
                pf::BufferView::from(std::as_bytes(std::span{input})));
  upload_staging.buffer.unmap();

  BinderPool<1> binder_pool{result->device, shader.shader()};
  Binder binder{binder_pool};
  binder.update(StorageBuffer{&data.buffer, region_bytes, offset_bytes}, 0);
  CHECK(binder.storage(0).size_bytes() == region_bytes);
  CHECK(binder.storage(0).offset_bytes() == offset_bytes);

  (void) pf::gpu::dispatch_compute(dispatcher,
                                   signal,
                                   pipeline,
                                   binder,
                                   GroupCount{.x = region_elements / 64u},
                                   UsageFlags(UsageFlagBits::Transfer),
                                   UsageFlags(UsageFlagBits::Transfer));

  (void) download_staging.buffer.map();
  (void) download(dispatcher,
                  signal,
                  download_staging.buffer,
                  data.buffer,
                  pf::Buffer::from(std::as_writable_bytes(std::span{output})));
  download_staging.buffer.unmap();

  for (std::size_t i = 0; i < element_count; ++i) {
    const bool in_region = i >= region_start && i < region_start + region_elements;
    CHECK(output[i] == (in_region ? input[i] * 2u : input[i]));
  }
}

PF_TEST_CASE("basic shader carries storage bindings without local size", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  const auto spirv = load_spirv();
  Shader<two_bindings> shader{result->device, Shader<two_bindings>::Desc{.spirv = spirv}};
  static_assert(Shader<two_bindings>::storage_bindings() == 2u);
  static_assert(ComputeShader<two_bindings>::storage_bindings() == 2u);
  static_assert(Pipeline<two_bindings>::storage_bindings() == 2u);
  static_assert(ComputePipeline<two_bindings>::storage_bindings() == 2u);
  static_assert(Shader<two_bindings>::bindings() == two_bindings);
  static_assert(Pipeline<two_bindings>::bindings() == two_bindings);
  static_assert(ComputePipeline<two_bindings>::bindings() == two_bindings);
  CHECK_FALSE(shader.is_null());
  CHECK(shader.storage_bindings() == 2u);
  CHECK(std::string_view{shader.entry_point()} == "main");
  CHECK(shader.native_module() != VK_NULL_HANDLE);
  CHECK(shader.native_descriptor_layout() != VK_NULL_HANDLE);

  Shader<two_bindings> moved{std::move(shader)};
  CHECK(shader.is_null());
  CHECK(moved.storage_bindings() == 2u);

  BinderPool<1> binder_pool{result->device, moved};
  CHECK_FALSE(binder_pool.is_null());
}

PF_TEST_CASE("shader binds sparse storage bindings declared by its array", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  const auto spirv = load_spirv();
  const Shader<sparse_bindings> shader{result->device,
                                       Shader<sparse_bindings>::Desc{.spirv = spirv}};
  static_assert(Shader<sparse_bindings>::bindings() == sparse_bindings);
  CHECK(shader.storage_bindings() == 2u);

  BinderPool<1> binder_pool{result->device, shader};
  BoundBuffer data = make_bound_buffer(
      result->device,
      256,
      BufferUsageFlags(BufferUsageFlagBits::StorageBuffer),
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal));
  Binder<sparse_bindings> binder{binder_pool};
  binder.update(data.buffer, 1);
}

PF_TEST_CASE("compute pipeline carries local size and moves", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  const auto spirv = load_spirv();
  const ComputeShader shader{
      result->device,
      ComputeShader<>::Desc{.spirv = spirv,
                            .local_size = GroupSize{.x = 4, .y = 2, .z = 3}}};
  ComputePipeline pipeline{result->device, shader};
  CHECK_FALSE(pipeline.is_null());
  CHECK(pipeline.native_pipeline() != VK_NULL_HANDLE);
  CHECK(pipeline.native_pipeline_layout() != VK_NULL_HANDLE);
  CHECK(pipeline.local_size().x == 4u);
  CHECK(pipeline.local_size().y == 2u);
  CHECK(pipeline.local_size().z == 3u);

  const Pipeline<>& base = pipeline.pipeline();
  CHECK_FALSE(base.is_null());
  CHECK(base.native_pipeline() == pipeline.native_pipeline());
  CHECK(base.native_pipeline_layout() == pipeline.native_pipeline_layout());

  ComputePipeline moved{std::move(pipeline)};
  CHECK(pipeline.is_null());
  CHECK(pipeline.native_pipeline() == VK_NULL_HANDLE);
  CHECK(pipeline.native_pipeline_layout() == VK_NULL_HANDLE);
  CHECK(pipeline.local_size().x == 1u);
  CHECK_FALSE(moved.is_null());
  CHECK(moved.native_pipeline() != VK_NULL_HANDLE);
  CHECK(moved.local_size().x == 4u);
  CHECK(moved.local_size().y == 2u);
  CHECK(moved.local_size().z == 3u);

  ComputePipeline assigned{result->device, shader};
  CHECK_FALSE(assigned.is_null());
  assigned = std::move(moved);
  CHECK(moved.is_null());
  CHECK_FALSE(assigned.is_null());
  CHECK(assigned.native_pipeline() != VK_NULL_HANDLE);
  CHECK(assigned.local_size().x == 4u);
  CHECK(assigned.local_size().y == 2u);
  CHECK(assigned.local_size().z == 3u);
}

PF_TEST_CASE("binder pool allocates one descriptor set per shader layout", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  const auto spirv = load_spirv();
  const Shader<>::Desc desc{.spirv = spirv};
  std::array<Shader<>, 2> shaders{Shader<>{result->device, desc},
                                  Shader<>{result->device, desc}};
  CHECK(shaders[0].native_descriptor_layout() != shaders[1].native_descriptor_layout());

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  Shader<> moved_shader{std::move(shaders[1])};
  CHECK(shaders[1].is_null());
  CHECK_FALSE(moved_shader.is_null());
  REQUIRE_PF_REQUIRE_FAIL(
      (BinderPool<2>{result->device, std::span<const Shader<>, 2>{shaders}}));
  shaders[1] = std::move(moved_shader);
#endif

  BinderPool<2> pool{result->device, std::span<const Shader<>, 2>{shaders}};
  CHECK_FALSE(pool.is_null());
  CHECK(pool.count() == 2u);
  CHECK(pool.native_set(0) != VK_NULL_HANDLE);
  CHECK(pool.native_set(1) != VK_NULL_HANDLE);
  CHECK(pool.native_set(0) != pool.native_set(1));

  constexpr auto usage = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer);
  constexpr auto device_local =
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal);
  BoundBuffer a = make_bound_buffer(result->device, 256, usage, device_local);
  BoundBuffer b = make_bound_buffer(result->device, 256, usage, device_local);
  Binder<> first{pool, 0};
  Binder<> second{pool, 1};
  CHECK(first.native_set() == pool.native_set(0));
  CHECK(second.native_set() == pool.native_set(1));
  first.update(StorageBuffer{&a.buffer}, 0);
  second.update(StorageBuffer{&b.buffer}, 0);
  CHECK(first.storage(0).buffer() == &a.buffer);
  CHECK(second.storage(0).buffer() == &b.buffer);

  pool.reset();
  Binder<> rebound{pool, 1};
  CHECK(rebound.native_set() == pool.native_set(1));
  CHECK_FALSE(rebound.is_bound(0));

  BinderPool<2> moved{std::move(pool)};
  CHECK(pool.is_null());
  Binder<> from_moved{moved, 0};
  CHECK(from_moved.native_set() == moved.native_set(0));

  BinderPool<2> assigned{result->device, shaders[0]};
  const auto expected_set = moved.native_set(0);
  assigned = std::move(moved);
  CHECK(moved.is_null());
  CHECK(assigned.native_set(0) == expected_set);
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("compute kernel and dispatch validate their arguments", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  const auto spirv = load_spirv();
  REQUIRE_PF_REQUIRE_FAIL((Shader{result->device, Shader<>::Desc{.spirv = {}}}));
  REQUIRE_PF_REQUIRE_FAIL(
      (Shader{result->device, Shader<>::Desc{.spirv = spirv, .entry_point = ""}}));
  REQUIRE_PF_REQUIRE_FAIL((ComputeShader{
      result->device,
      ComputeShader<>::Desc{.spirv = {}, .local_size = GroupSize{.x = 64}}}));
  REQUIRE_PF_REQUIRE_FAIL((ComputeShader{
      result->device,
      ComputeShader<>::Desc{.spirv = spirv, .local_size = GroupSize{.x = 0}}}));
  REQUIRE_PF_REQUIRE_FAIL((ComputeShader{
      result->device,
      ComputeShader<>::Desc{.spirv = spirv, .local_size = GroupSize{.y = 0}}}));
  REQUIRE_PF_REQUIRE_FAIL((ComputeShader{
      result->device,
      ComputeShader<>::Desc{.spirv = spirv, .local_size = GroupSize{.z = 0}}}));
  REQUIRE_PF_REQUIRE_FAIL((ComputeShader{
      result->device, ComputeShader<>::Desc{.spirv = spirv, .entry_point = ""}}));

  ComputeShader shader{
      result->device,
      ComputeShader<>::Desc{.spirv = spirv, .local_size = GroupSize{.x = 64}}};
  const ComputePipeline pipeline{result->device, shader};
  ComputeShader moved_shader{std::move(shader)};
  CHECK(moved_shader.local_size().x == 64u);
  CHECK(moved_shader.local_size().y == 1u);
  CHECK(moved_shader.local_size().z == 1u);
  CHECK(shader.is_null());
  CHECK(shader.local_size().x == 1u);
  CHECK(shader.local_size().y == 1u);
  CHECK(shader.local_size().z == 1u);
  REQUIRE_PF_REQUIRE_FAIL((ComputePipeline{result->device, shader}));
  REQUIRE_PF_REQUIRE_FAIL((BinderPool<1>{result->device, shader.shader()}));

  constexpr auto usage = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
                         BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                         BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  BoundBuffer data = make_bound_buffer(
      result->device,
      256,
      usage,
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal));
  BinderPool<1> binder_pool{result->device, moved_shader.shader()};
  REQUIRE_PF_REQUIRE_FAIL((Binder{binder_pool, 1}));
  Binder binder{binder_pool};
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::binding_access_flags<default_storage_bindings>(1));
  binder.update(StorageBuffer{&data.buffer}, 0);
  REQUIRE_PF_REQUIRE_FAIL(binder.update(StorageBuffer{&data.buffer}, 1));

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};

  constexpr auto transfer = UsageFlags(UsageFlagBits::Transfer);
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, binder, GroupCount{.x = 0}, transfer, transfer));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(dispatcher,
                                                    signal,
                                                    pipeline,
                                                    binder,
                                                    GroupCount{.x = 1, .y = 0},
                                                    transfer,
                                                    transfer));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(dispatcher,
                                                    signal,
                                                    pipeline,
                                                    binder,
                                                    GroupCount{.x = 1, .y = 1, .z = 0},
                                                    transfer,
                                                    transfer));
  REQUIRE_PF_REQUIRE_FAIL(
      pf::gpu::dispatch_compute(dispatcher,
                                signal,
                                pipeline,
                                binder,
                                GroupCount{},
                                UsageFlags(static_cast<UsageFlagBits>(1u << 8u)),
                                transfer));
  REQUIRE_PF_REQUIRE_FAIL(
      pf::gpu::dispatch_compute(dispatcher,
                                signal,
                                pipeline,
                                binder,
                                GroupCount{},
                                transfer,
                                UsageFlags(static_cast<UsageFlagBits>(1u << 8u))));
}

#endif
