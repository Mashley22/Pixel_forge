#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;
import PixelForge.gpu_test_helpers;

using pf::RequireFail;
using pf::gpu::Buffer;
using pf::gpu::BufferUsageFlagBits;
using pf::gpu::BufferUsageFlags;
using pf::gpu::CommandDispatcher;
using pf::gpu::ComputePipeline;
using pf::gpu::ComputeShader;
using pf::gpu::DescriptorDispatcher;
using pf::gpu::download;
using pf::gpu::GroupCount;
using pf::gpu::GroupSize;
using pf::gpu::Pipeline;
using pf::gpu::Shader;
using pf::gpu::ShaderType;
using pf::gpu::ShaderTypeBits;
using pf::gpu::TimelineSemaphore;
using pf::gpu::upload;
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
  return {std::move(memory), std::move(buffer)};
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
      ComputeShader::Desc{.spirv = spirv, .local_size = GroupSize{.x = 64}}};
  CHECK_FALSE(shader.is_null());
  CHECK(shader.type() == ShaderTypeBits::Compute);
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

  DescriptorDispatcher<1> descriptors{result->device, shader};
  descriptors.update(data.buffer, 0, 0);

  const auto dispatch_ticket = pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, descriptors, data.buffer, GroupCount{});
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

  descriptors.reset();
  descriptors.update(data.buffer, 0, 0);
  const auto repeat_ticket = pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, descriptors, data.buffer, GroupCount{});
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
      ComputeShader::Desc{.spirv = spirv,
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

  DescriptorDispatcher<1> descriptors{result->device, shader};
  descriptors.update(data.buffer, 0, 0);
  (void) pf::gpu::dispatch_compute(dispatcher,
                                   signal,
                                   pipeline,
                                   descriptors,
                                   data.buffer,
                                   GroupCount{.x = 2, .y = 3, .z = 2});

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

PF_TEST_CASE("shader type maps to Vulkan stage flags", "[gpu]") {
  static_assert(std::is_same_v<ShaderType, ShaderTypeBits>);
  constexpr std::array types{ShaderTypeBits::Vertex,
                             ShaderTypeBits::TessellationControl,
                             ShaderTypeBits::TessellationEvaluation,
                             ShaderTypeBits::Geometry,
                             ShaderTypeBits::Fragment,
                             ShaderTypeBits::Compute,
                             ShaderTypeBits::Task,
                             ShaderTypeBits::Mesh,
                             ShaderTypeBits::Raygen,
                             ShaderTypeBits::AnyHit,
                             ShaderTypeBits::ClosestHit,
                             ShaderTypeBits::Miss,
                             ShaderTypeBits::Intersection,
                             ShaderTypeBits::Callable};
  for (const ShaderTypeBits type : types) {
    CHECK(pf::gpu::from_native(pf::gpu::to_native(type)) == type);
  }
  CHECK(pf::gpu::to_native(ShaderTypeBits::Compute) == VK_SHADER_STAGE_COMPUTE_BIT);
  CHECK(pf::gpu::to_native(ShaderType::Fragment) == VK_SHADER_STAGE_FRAGMENT_BIT);
  CHECK(pf::gpu::from_native(VK_SHADER_STAGE_MESH_BIT_EXT) == ShaderTypeBits::Mesh);
}

PF_TEST_CASE("basic shader carries stage without local size", "[gpu]") {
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
  Shader shader{result->device,
                Shader::Desc{.spirv = spirv,
                             .type = ShaderTypeBits::Fragment,
                             .storage_bindings = 2}};
  CHECK_FALSE(shader.is_null());
  CHECK(shader.type() == ShaderTypeBits::Fragment);
  CHECK(shader.storage_bindings() == 2u);
  CHECK(std::string_view{shader.entry_point()} == "main");
  CHECK(shader.native_module() != VK_NULL_HANDLE);
  CHECK(shader.native_descriptor_layout() != VK_NULL_HANDLE);

  Shader moved{std::move(shader)};
  CHECK(shader.is_null());
  CHECK(moved.type() == ShaderTypeBits::Fragment);
  CHECK(moved.storage_bindings() == 2u);

  DescriptorDispatcher<1> descriptors{result->device, moved};
  CHECK_FALSE(descriptors.is_null());
}

PF_TEST_CASE("shader accepts compute stage", "[gpu]") {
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
  Shader shader{result->device,
                Shader::Desc{.spirv = spirv, .type = ShaderTypeBits::Compute}};
  CHECK_FALSE(shader.is_null());
  CHECK(shader.type() == ShaderTypeBits::Compute);
  CHECK(shader.storage_bindings() == 1u);
  CHECK(shader.native_module() != VK_NULL_HANDLE);
  CHECK(shader.native_descriptor_layout() != VK_NULL_HANDLE);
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
      ComputeShader::Desc{.spirv = spirv,
                          .local_size = GroupSize{.x = 4, .y = 2, .z = 3}}};
  ComputePipeline pipeline{result->device, shader};
  CHECK_FALSE(pipeline.is_null());
  CHECK(pipeline.native_pipeline() != VK_NULL_HANDLE);
  CHECK(pipeline.native_pipeline_layout() != VK_NULL_HANDLE);
  CHECK(pipeline.local_size().x == 4u);
  CHECK(pipeline.local_size().y == 2u);
  CHECK(pipeline.local_size().z == 3u);

  const Pipeline& base = pipeline.pipeline();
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
  REQUIRE_PF_REQUIRE_FAIL((Shader{result->device, Shader::Desc{.spirv = {}}}));
  REQUIRE_PF_REQUIRE_FAIL(
      (Shader{result->device, Shader::Desc{.spirv = spirv, .entry_point = ""}}));
  REQUIRE_PF_REQUIRE_FAIL(
      (Shader{result->device, Shader::Desc{.spirv = spirv, .storage_bindings = 0}}));
  REQUIRE_PF_REQUIRE_FAIL((
      ComputeShader{result->device,
                    ComputeShader::Desc{.spirv = {}, .local_size = GroupSize{.x = 64}}}));
  REQUIRE_PF_REQUIRE_FAIL((ComputeShader{
      result->device,
      ComputeShader::Desc{.spirv = spirv, .local_size = GroupSize{.x = 0}}}));
  REQUIRE_PF_REQUIRE_FAIL((ComputeShader{
      result->device,
      ComputeShader::Desc{.spirv = spirv, .local_size = GroupSize{.y = 0}}}));
  REQUIRE_PF_REQUIRE_FAIL((ComputeShader{
      result->device,
      ComputeShader::Desc{.spirv = spirv, .local_size = GroupSize{.z = 0}}}));
  REQUIRE_PF_REQUIRE_FAIL((ComputeShader{
      result->device, ComputeShader::Desc{.spirv = spirv, .entry_point = ""}}));

  ComputeShader shader{
      result->device,
      ComputeShader::Desc{.spirv = spirv, .local_size = GroupSize{.x = 64}}};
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
  REQUIRE_PF_REQUIRE_FAIL((DescriptorDispatcher<1>{result->device, shader}));

  constexpr auto usage = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
                         BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                         BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  BoundBuffer data = make_bound_buffer(
      result->device,
      256,
      usage,
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal));
  DescriptorDispatcher<1> descriptors{result->device, moved_shader};
  REQUIRE_PF_REQUIRE_FAIL(descriptors.update(data.buffer, 0, 1));
  REQUIRE_PF_REQUIRE_FAIL(descriptors.update(data.buffer, 1, 0));
  descriptors.update(data.buffer, 0, 0);

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};

  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, descriptors, data.buffer, GroupCount{.x = 0}));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(dispatcher,
                                                    signal,
                                                    pipeline,
                                                    descriptors,
                                                    data.buffer,
                                                    GroupCount{.x = 1, .y = 0}));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(dispatcher,
                                                    signal,
                                                    pipeline,
                                                    descriptors,
                                                    data.buffer,
                                                    GroupCount{.x = 1, .y = 1, .z = 0}));
}

#endif
