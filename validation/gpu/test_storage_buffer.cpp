#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <span>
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
using pf::gpu::BufferDesc;
using pf::gpu::BufferUsageFlagBits;
using pf::gpu::BufferUsageFlags;
using pf::gpu::CommandDispatcher;
using pf::gpu::copy_buffer;
using pf::gpu::DeviceMemoryProperties;
using pf::gpu::DeviceQueue;
using pf::gpu::download;
using pf::gpu::find_class;
using pf::gpu::MemoryPropertyFlagBits;
using pf::gpu::MemoryPropertyFlags;
using pf::gpu::Reservation;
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
load_spirv() {
  std::ifstream file(PF_GPU_COMPUTE_SHADER_PATH, std::ios::binary);
  if (!file) {
    FAIL("cannot open compute shader: " << PF_GPU_COMPUTE_SHADER_PATH);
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
  Reservation memory;
  Buffer buffer;
};

[[nodiscard]] BoundBuffer
make_bound_buffer(const pf::gpu::LogicalDevice& device,
                  std::uint64_t size_bytes,
                  BufferUsageFlags usage,
                  MemoryPropertyFlags required) {
  Buffer buffer{device, BufferDesc{.size_bytes = size_bytes, .use = usage}};
  const auto requirements = buffer.memory_requirements();
  const auto atom = device.physical().properties().limits().non_coherent_atom_size();
  const DeviceMemoryProperties properties{device.physical()};
  const auto memory_class =
      find_class(properties, required, requirements.class_index_bits);
  REQUIRE(memory_class.has_value());
  Reservation memory{device, *memory_class, atom_align_up(requirements.size_bytes, atom)};
  buffer.bind(memory);
  return {std::move(memory), std::move(buffer)};
}

} // namespace

PF_TEST_CASE("storage buffer view stores buffer, size and offset", "[gpu]") {
  constexpr StorageBuffer empty{};
  CHECK(empty.is_null());
  CHECK(empty.buffer() == nullptr);
  CHECK(empty.size_bytes() == 0u);
  CHECK(empty.offset_bytes() == 0u);

  constexpr StorageBuffer null_view{nullptr, 256, 64};
  CHECK(null_view.is_null());
  CHECK(null_view.buffer() == nullptr);
  CHECK(null_view.size_bytes() == 256u);
  CHECK(null_view.offset_bytes() == 64u);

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

  Buffer buffer{result->device,
                BufferDesc{.size_bytes = 256,
                           .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)}};
  const StorageBuffer whole{&buffer};
  CHECK_FALSE(whole.is_null());
  CHECK(whole.buffer() == &buffer);
  CHECK(whole.size_bytes() == VK_WHOLE_SIZE);
  CHECK(whole.offset_bytes() == 0u);
  CHECK(whole.region_size_bytes() == 256u);

  const StorageBuffer view{&buffer, 128, 32};
  CHECK_FALSE(view.is_null());
  CHECK(view.buffer() == &buffer);
  CHECK(view.size_bytes() == 128u);
  CHECK(view.offset_bytes() == 32u);
  CHECK(view.region_size_bytes() == 128u);
  CHECK(StorageBuffer{&buffer, VK_WHOLE_SIZE, 32}.region_size_bytes() == 224u);

  const StorageBuffer copied = view;
  CHECK(copied.buffer() == &buffer);
  CHECK(copied.size_bytes() == 128u);
  CHECK(copied.offset_bytes() == 32u);
}

PF_TEST_CASE("binder binds a storage buffer view", "[gpu]") {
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
  const Shader shader{result->device, Shader<>::Desc{.spirv = spirv}};
  Binder<1> binder{result->device, shader};

  Buffer buffer{result->device,
                BufferDesc{.size_bytes = 256,
                           .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)}};
  const auto requirements = buffer.memory_requirements();
  const DeviceMemoryProperties properties{result->device.physical()};
  const auto memory_class =
      find_class(properties,
                 MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
                 requirements.class_index_bits);
  REQUIRE(memory_class.has_value());
  Reservation memory{result->device, *memory_class, requirements.size_bytes};
  buffer.bind(memory);

  CHECK_NOTHROW(binder.update(StorageBuffer{&buffer}, 0, 0));
  CHECK_NOTHROW(binder.update(StorageBuffer{&buffer, 128, 64}, 0, 0));
  CHECK_NOTHROW(binder.update(buffer, 0, 0));

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_PF_REQUIRE_FAIL(binder.update(StorageBuffer{}, 0, 0));
  REQUIRE_PF_REQUIRE_FAIL(binder.update(StorageBuffer{&buffer, 0, 0}, 0, 0));
  REQUIRE_PF_REQUIRE_FAIL(
      binder.update(StorageBuffer{&buffer, buffer.size_bytes() + 1, 0}, 0, 0));
  REQUIRE_PF_REQUIRE_FAIL(
      binder.update(StorageBuffer{&buffer, 128, buffer.size_bytes()}, 0, 0));
  Buffer moved_from{
      result->device,
      BufferDesc{.size_bytes = 64,
                 .use = BufferUsageFlags(BufferUsageFlagBits::TransferSrc)}};
  Buffer moved{std::move(moved_from)};
  REQUIRE_PF_REQUIRE_FAIL(StorageBuffer{}.region_size_bytes());
  REQUIRE_PF_REQUIRE_FAIL(StorageBuffer{&moved_from}.region_size_bytes());
  REQUIRE_PF_REQUIRE_FAIL(
      (StorageBuffer{&buffer, 64, buffer.size_bytes()}.region_size_bytes()));
  REQUIRE_PF_REQUIRE_FAIL((StorageBuffer{&buffer, 0, 0}.region_size_bytes()));
  REQUIRE_PF_REQUIRE_FAIL((StorageBuffer{&buffer, 256, 128}.region_size_bytes()));
#endif
}

PF_TEST_CASE("copy_buffer honors storage buffer regions", "[gpu]") {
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

  constexpr auto usage = BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                         BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  constexpr auto host_visible = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                                MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent);
  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const std::uint64_t size = atom_align_up(256, atom);
  BoundBuffer source = make_bound_buffer(result->device, size, usage, host_visible);
  BoundBuffer destination = make_bound_buffer(result->device, size, usage, host_visible);

  const pf::Buffer source_bytes = source.buffer.map();
  const pf::Buffer destination_bytes = destination.buffer.map();
  REQUIRE(source_bytes.size == size);
  REQUIRE(destination_bytes.size == size);
  for (std::size_t i = 0; i < source_bytes.size; ++i) {
    source_bytes.data[i] = static_cast<std::byte>(i);
    destination_bytes.data[i] = std::byte{0};
  }
  source.buffer.flush();
  destination.buffer.flush();

  const DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};

  const auto ticket = copy_buffer(dispatcher,
                                  signal,
                                  StorageBuffer{&source.buffer, 64, 64},
                                  StorageBuffer{&destination.buffer, 64, 128},
                                  64);
  CHECK(ticket == 1);
  signal.wait(ticket);

  destination.buffer.invalidate();
  for (std::size_t i = 0; i < 64; ++i) {
    CHECK(destination_bytes.data[128 + i] == source_bytes.data[64 + i]);
  }
  for (std::size_t i = 0; i < destination_bytes.size; ++i) {
    if (i < 128 || i >= 192) {
      CHECK(destination_bytes.data[i] == std::byte{0});
    }
  }

  const auto whole_view_ticket =
      copy_buffer(dispatcher,
                  signal,
                  StorageBuffer{&source.buffer, VK_WHOLE_SIZE, 128},
                  destination.buffer,
                  64);
  CHECK(whole_view_ticket == 2);
  signal.wait(whole_view_ticket);
  destination.buffer.invalidate();
  for (std::size_t i = 0; i < 64; ++i) {
    CHECK(destination_bytes.data[i] == source_bytes.data[128 + i]);
    CHECK(destination_bytes.data[64 + i] == std::byte{0});
  }
}

PF_TEST_CASE("upload and download honor storage buffer regions", "[gpu]") {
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

  constexpr auto device_usage = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
                                BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                                BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  constexpr auto host_visible = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                                MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent);
  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const std::uint64_t size = atom_align_up(256, atom);
  BoundBuffer data =
      make_bound_buffer(result->device,
                        size,
                        device_usage,
                        MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal));
  BoundBuffer upload_staging =
      make_bound_buffer(result->device,
                        size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferSrc),
                        host_visible);
  BoundBuffer download_staging =
      make_bound_buffer(result->device,
                        size,
                        BufferUsageFlags(BufferUsageFlagBits::TransferDst),
                        host_visible);

  const pf::Buffer upload_bytes = upload_staging.buffer.map();
  const pf::Buffer download_bytes = download_staging.buffer.map();
  for (std::size_t i = 0; i < upload_bytes.size; ++i) {
    upload_bytes.data[i] = static_cast<std::byte>(i);
    download_bytes.data[i] = std::byte{0};
  }
  upload_staging.buffer.flush();
  download_staging.buffer.flush();

  std::array<std::byte, 64> pattern{};
  for (std::size_t i = 0; i < pattern.size(); ++i) {
    pattern[i] = upload_bytes.data[32 + i];
  }
  std::array<std::byte, 64> output{};

  const DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};

  const StorageBuffer data_view{&data.buffer, 128, 64};
  const auto upload_ticket = upload(dispatcher,
                                    signal,
                                    StorageBuffer{&upload_staging.buffer, 128, 32},
                                    data_view,
                                    pf::BufferView::from(pattern));
  CHECK(upload_ticket == 1);

  const auto download_ticket =
      download(dispatcher,
               signal,
               StorageBuffer{&download_staging.buffer, 64, 160},
               data_view,
               pf::Buffer::from(std::as_writable_bytes(std::span{output})));
  CHECK(download_ticket == 2);
  CHECK(output == pattern);
  for (std::size_t i = 0; i < download_bytes.size; ++i) {
    if (i >= 160 && i < 224) {
      CHECK(download_bytes.data[i] == pattern[i - 160]);
    } else {
      CHECK(download_bytes.data[i] == std::byte{0});
    }
  }
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("storage buffer transfers reject invalid views", "[gpu]") {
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

  constexpr auto usage = BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                         BufferUsageFlags(BufferUsageFlagBits::TransferDst);
  constexpr auto host_visible = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                                MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent);
  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const std::uint64_t size = atom_align_up(256, atom);
  BoundBuffer first = make_bound_buffer(result->device, size, usage, host_visible);
  BoundBuffer second = make_bound_buffer(result->device, size, usage, host_visible);
  (void) first.buffer.map();
  (void) second.buffer.map();

  const DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};
  const StorageBuffer whole{&first.buffer};
  const StorageBuffer other{&second.buffer};
  const std::array<std::byte, 64> payload{};
  std::array<std::byte, 64> output{};
  const pf::BufferView payload_view = pf::BufferView::from(payload);
  const pf::Buffer output_view = pf::Buffer::from(output);

  REQUIRE_PF_REQUIRE_FAIL(copy_buffer(dispatcher, signal, StorageBuffer{}, other, 64));
  REQUIRE_PF_REQUIRE_FAIL(copy_buffer(dispatcher, signal, whole, StorageBuffer{}, 64));
  REQUIRE_PF_REQUIRE_FAIL(copy_buffer(dispatcher, signal, whole, other, 0));
  REQUIRE_PF_REQUIRE_FAIL(copy_buffer(dispatcher, signal, whole, other, size + 4));
  REQUIRE_PF_REQUIRE_FAIL(copy_buffer(dispatcher, signal, whole, other, 5));
  REQUIRE_PF_REQUIRE_FAIL(
      copy_buffer(dispatcher, signal, StorageBuffer{&first.buffer, 64, 2}, other, 64));
  REQUIRE_PF_REQUIRE_FAIL(
      copy_buffer(dispatcher, signal, whole, StorageBuffer{&second.buffer, 64, 2}, 64));
  REQUIRE_PF_REQUIRE_FAIL(
      copy_buffer(dispatcher, signal, StorageBuffer{&first.buffer, 64, 0}, other, 128));
  REQUIRE_PF_REQUIRE_FAIL(
      copy_buffer(dispatcher, signal, whole, StorageBuffer{&second.buffer, 64, 0}, 128));
  REQUIRE_PF_REQUIRE_FAIL(upload(
      dispatcher, signal, StorageBuffer{&first.buffer, 32, 0}, other, payload_view));
  REQUIRE_PF_REQUIRE_FAIL(upload(dispatcher,
                                 signal,
                                 StorageBuffer{&first.buffer},
                                 StorageBuffer{&second.buffer, 32, 0},
                                 payload_view));
  REQUIRE_PF_REQUIRE_FAIL(download(
      dispatcher, signal, StorageBuffer{&first.buffer, 32, 0}, other, output_view));
  REQUIRE_PF_REQUIRE_FAIL(download(dispatcher,
                                   signal,
                                   StorageBuffer{&first.buffer},
                                   StorageBuffer{&second.buffer, 32, 0},
                                   output_view));
}

#endif
