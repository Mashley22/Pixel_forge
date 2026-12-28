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
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;
import PixelForge.gpu_test_helpers;

using pf::RequireFail;
using pf::gpu::Binder;
using pf::gpu::Buffer;
using pf::gpu::BufferUsageFlagBits;
using pf::gpu::BufferUsageFlags;
using pf::gpu::CommandDispatcher;
using pf::gpu::ComputePipeline;
using pf::gpu::ComputeShader;
using pf::gpu::download;
using pf::gpu::GroupCount;
using pf::gpu::GroupSize;
using pf::gpu::Pipeline;
using pf::gpu::Shader;
using pf::gpu::StorageBuffer;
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

  Binder<1> binder{result->device, shader.shader()};
  binder.update(StorageBuffer{&data.buffer}, 0, 0);

  const auto dispatch_ticket = pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, binder, StorageBuffer{&data.buffer}, GroupCount{});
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

  binder.reset();
  binder.update(StorageBuffer{&data.buffer}, 0, 0);
  const auto repeat_ticket = pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, binder, StorageBuffer{&data.buffer}, GroupCount{});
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

  Binder<1> binder{result->device, shader.shader()};
  binder.update(StorageBuffer{&data.buffer}, 0, 0);
  (void) pf::gpu::dispatch_compute(dispatcher,
                                   signal,
                                   pipeline,
                                   binder,
                                   StorageBuffer{&data.buffer},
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

PF_TEST_CASE("compute dispatch barriers honor a storage buffer region", "[gpu]") {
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
  constexpr std::uint64_t region_size = element_count * sizeof(std::uint32_t);
  constexpr std::uint64_t offset = 256;
  const auto atom =
      result->device.physical().properties().limits().non_coherent_atom_size();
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
      atom_align_up(offset + region_size + offset, atom),
      storage_usage,
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal));

  constexpr auto host_visible =
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostVisible) |
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::HostCoherent);
  BoundBuffer upload_staging =
      make_bound_buffer(result->device,
                        region_size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferSrc),
                        host_visible);
  BoundBuffer download_staging =
      make_bound_buffer(result->device,
                        atom_align_up(offset + region_size, atom),
                        BufferUsageFlags(BufferUsageFlagBits::TransferDst),
                        host_visible);

  std::array<std::uint32_t, element_count> input{};
  std::array<std::uint32_t, 2 * element_count> output{};
  for (std::size_t i = 0; i < input.size(); ++i) {
    input[i] = static_cast<std::uint32_t>(i + 1);
  }

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};
  const StorageBuffer region{&data.buffer, region_size, offset};

  (void) upload_staging.buffer.map();
  (void) upload(dispatcher,
                signal,
                upload_staging.buffer,
                region,
                pf::BufferView::from(std::as_bytes(std::span{input})));
  upload_staging.buffer.unmap();

  Binder<1> binder{result->device, shader.shader()};
  binder.update(region, 0, 0);
  (void) pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, binder, region, GroupCount{});

  (void) download_staging.buffer.map();
  (void) download(dispatcher,
                  signal,
                  download_staging.buffer,
                  StorageBuffer{&data.buffer, offset + region_size, 0},
                  pf::Buffer::from(std::as_writable_bytes(std::span{output})));
  download_staging.buffer.unmap();

  for (std::size_t i = 0; i < element_count; ++i) {
    CHECK(output[i] == 0u);
    CHECK(output[element_count + i] == input[i] * 2u);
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
  Shader<2> shader{result->device, Shader<2>::Desc{.spirv = spirv}};
  static_assert(Shader<2>::storage_bindings() == 2u);
  static_assert(ComputeShader<2>::storage_bindings() == 2u);
  CHECK_FALSE(shader.is_null());
  CHECK(shader.storage_bindings() == 2u);
  CHECK(std::string_view{shader.entry_point()} == "main");
  CHECK(shader.native_module() != VK_NULL_HANDLE);
  CHECK(shader.native_descriptor_layout() != VK_NULL_HANDLE);

  Shader<2> moved{std::move(shader)};
  CHECK(shader.is_null());
  CHECK(moved.storage_bindings() == 2u);

  Binder<1> binder{result->device, moved};
  CHECK_FALSE(binder.is_null());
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
  REQUIRE_PF_REQUIRE_FAIL((Binder<1>{result->device, shader.shader()}));

  constexpr auto usage = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
                         BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                         BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  BoundBuffer data = make_bound_buffer(
      result->device,
      256,
      usage,
      pf::gpu::MemoryPropertyFlags(pf::gpu::MemoryPropertyFlagBits::DeviceLocal));
  Binder<1> binder{result->device, moved_shader.shader()};
  REQUIRE_PF_REQUIRE_FAIL(binder.update(data.buffer, 0, 1));
  REQUIRE_PF_REQUIRE_FAIL(binder.update(data.buffer, 1, 0));
  binder.update(StorageBuffer{&data.buffer}, 0, 0);

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};

  const StorageBuffer data_view{&data.buffer};
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, binder, StorageBuffer{}, GroupCount{}));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(dispatcher,
                                                    signal,
                                                    pipeline,
                                                    binder,
                                                    StorageBuffer{&data.buffer, 128, 256},
                                                    GroupCount{}));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, binder, data_view, GroupCount{.x = 0}));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, binder, data_view, GroupCount{.x = 1, .y = 0}));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(dispatcher,
                                                    signal,
                                                    pipeline,
                                                    binder,
                                                    data_view,
                                                    GroupCount{.x = 1, .y = 1, .z = 0}));
}

#endif
