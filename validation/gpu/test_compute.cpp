#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <volk.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::RequireFail;
using pf::gpu::Buffer;
using pf::gpu::BufferUsageFlagBits;
using pf::gpu::BufferUsageFlags;
using pf::gpu::CommandDispatcher;
using pf::gpu::DescriptorDispatcher;
using pf::gpu::download;
using pf::gpu::Pipeline;
using pf::gpu::Shader;
using pf::gpu::TimelineSemaphore;
using pf::gpu::upload;

namespace {

bool
loader_available() {
  try {
    pf::gpu::LoaderGuard guard;
  } catch (const pf::gpu::VulkanError& e) {
    if (e.result() == VK_ERROR_INITIALIZATION_FAILED) {
      return false;
    }
    throw;
  }
  return true;
}

std::optional<pf::gpu::Instance>
make_instance() {
  try {
    return pf::gpu::Instance{"PixelForge_tests"};
  } catch (const pf::gpu::VulkanError& e) {
    FAIL("unexpected VulkanError result from instance creation: "
         << static_cast<int>(e.result()));
  }
  return std::nullopt;
}

struct DeviceWithPhysical {
  pf::gpu::PhysicalDevice physical;
  std::uint32_t family{0};
  pf::gpu::LogicalDevice device;
};

std::optional<DeviceWithPhysical>
make_logical_device(const pf::gpu::Instance& instance) {
  const std::uint32_t count = instance.count_physical_devices();
  if (count == 0) {
    return std::nullopt;
  }
  std::vector<pf::gpu::PhysicalDevice> devices(count);
  if (instance.physical_devices(devices) < 1u) {
    return std::nullopt;
  }
  const pf::gpu::PhysicalDevice physical = devices.front();

  const std::uint32_t family_count = pf::gpu::count_queue_families(physical);
  std::vector<pf::gpu::QueueFamilyProperties> families(family_count);
  if (pf::gpu::queue_families(physical, families) < 1u) {
    return std::nullopt;
  }
  const auto family = pf::gpu::compute_queue_family(families);
  if (!family.has_value()) {
    return std::nullopt;
  }
  return DeviceWithPhysical{physical, *family, pf::gpu::LogicalDevice{physical, *family}};
}

[[nodiscard]] constexpr std::uint64_t
atom_align_up(std::uint64_t value, std::uint64_t atom) {
  return ((value + atom - 1) / atom) * atom;
}

[[nodiscard]] std::vector<std::uint32_t>
load_spirv(const char* path) {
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
  const auto spirv = load_spirv(PF_GPU_COMPUTE_SHADER_PATH);
  const Shader shader{result->device, Shader::Desc{.spirv = spirv, .local_size_x = 64}};
  CHECK_FALSE(shader.is_null());
  CHECK(shader.local_size_x() == 64u);
  CHECK(shader.push_constant_size() == 0u);
  const Pipeline pipeline{result->device, shader};
  CHECK_FALSE(pipeline.is_null());
  CHECK(pipeline.local_size_x() == 64u);
  CHECK(pipeline.push_constant_size() == 0u);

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
      dispatcher, signal, pipeline, descriptors, data.buffer, 1);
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
      dispatcher, signal, pipeline, descriptors, data.buffer, 1);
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

PF_TEST_CASE("push constants scale and offset a storage buffer", "[gpu]") {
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

  struct PushConstants {
    std::uint32_t multiplier;
    std::uint32_t offset;
  };
  static_assert(sizeof(PushConstants) == 8);

  const auto spirv = load_spirv(PF_GPU_PUSH_CONSTANT_SHADER_PATH);
  const Shader shader{result->device,
                      Shader::Desc{.spirv = spirv,
                                   .local_size_x = 64,
                                   .push_constant_size = sizeof(PushConstants)}};
  CHECK_FALSE(shader.is_null());
  CHECK(shader.push_constant_size() == sizeof(PushConstants));
  const Pipeline pipeline{result->device, shader};
  CHECK_FALSE(pipeline.is_null());
  CHECK(pipeline.push_constant_size() == sizeof(PushConstants));

  constexpr std::size_t element_count = 64;
  constexpr std::uint64_t data_size = element_count * sizeof(std::uint32_t);
  constexpr auto storage_usage = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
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

  const auto push_view = [](const PushConstants& value) {
    return pf::BufferView::from_type(std::span<const PushConstants>{&value, 1});
  };

  const PushConstants first{3u, 7u};
  (void) pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, descriptors, data.buffer, 1, push_view(first));

  (void) download_staging.buffer.map();
  (void) download(dispatcher,
                  signal,
                  download_staging.buffer,
                  data.buffer,
                  pf::Buffer::from(std::as_writable_bytes(std::span{output})));
  download_staging.buffer.unmap();
  for (std::size_t i = 0; i < output.size(); ++i) {
    CHECK(output[i] == input[i] * first.multiplier + first.offset);
  }

  const PushConstants second{5u, 11u};
  dispatcher.reset();
  dispatcher.record([&](VkCommandBuffer command) {
    const VkDescriptorSet set = descriptors.native_set(0);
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
    pipeline.push_constants(command, push_view(second));
    vkCmdDispatch(command, 1, 1, 1);
  });
  signal.wait(dispatcher.submit(std::span<const TimelineSemaphore, 1>{&signal, 1})[0]);

  (void) download_staging.buffer.map();
  (void) download(dispatcher,
                  signal,
                  download_staging.buffer,
                  data.buffer,
                  pf::Buffer::from(std::as_writable_bytes(std::span{output})));
  download_staging.buffer.unmap();
  for (std::size_t i = 0; i < output.size(); ++i) {
    CHECK(output[i] == (input[i] * first.multiplier + first.offset) * second.multiplier +
                           second.offset);
  }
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

  const auto spirv = load_spirv(PF_GPU_COMPUTE_SHADER_PATH);
  REQUIRE_PF_REQUIRE_FAIL(
      (Shader{result->device, Shader::Desc{.spirv = {}, .local_size_x = 64}}));
  REQUIRE_PF_REQUIRE_FAIL(
      (Shader{result->device, Shader::Desc{.spirv = spirv, .local_size_x = 0}}));
  REQUIRE_PF_REQUIRE_FAIL(
      (Shader{result->device, Shader::Desc{.spirv = spirv, .entry_point = ""}}));
  REQUIRE_PF_REQUIRE_FAIL(
      (Shader{result->device, Shader::Desc{.spirv = spirv, .storage_bindings = 0}}));
  REQUIRE_PF_REQUIRE_FAIL((
      Shader{result->device,
             Shader::Desc{.spirv = spirv, .local_size_x = 64, .push_constant_size = 5}}));
  REQUIRE_PF_REQUIRE_FAIL((Shader{
      result->device,
      Shader::Desc{.spirv = spirv, .local_size_x = 64, .push_constant_size = 4096}}));

  Shader shader{result->device, Shader::Desc{.spirv = spirv, .local_size_x = 64}};
  const Pipeline pipeline{result->device, shader};
  Shader moved_shader{std::move(shader)};
  REQUIRE_PF_REQUIRE_FAIL((Pipeline{result->device, shader}));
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

  constexpr std::uint32_t extra_push_constant = 0;
  const auto unexpected_push =
      pf::BufferView::from_type(std::span<const std::uint32_t>{&extra_push_constant, 1});
  REQUIRE_PF_REQUIRE_FAIL((pipeline.push_constants(VK_NULL_HANDLE, unexpected_push)));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, descriptors, data.buffer, 0));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, descriptors, data.buffer, 5));
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(
      dispatcher, signal, pipeline, descriptors, data.buffer, 1, unexpected_push));

  const auto push_spirv = load_spirv(PF_GPU_PUSH_CONSTANT_SHADER_PATH);
  const Shader push_shader{
      result->device,
      Shader::Desc{.spirv = push_spirv, .local_size_x = 64, .push_constant_size = 8}};
  const Pipeline push_pipeline{result->device, push_shader};
  DescriptorDispatcher<1> push_descriptors{result->device, push_shader};
  push_descriptors.update(data.buffer, 0, 0);
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::dispatch_compute(
      dispatcher, signal, push_pipeline, push_descriptors, data.buffer, 1));
  REQUIRE_PF_REQUIRE_FAIL(
      (push_pipeline.push_constants(VK_NULL_HANDLE, unexpected_push)));
}

#endif
