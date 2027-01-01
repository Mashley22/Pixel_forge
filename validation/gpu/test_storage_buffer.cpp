#include <cstdint>
#include <fstream>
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
using pf::gpu::Binder;
using pf::gpu::BinderPool;
using pf::gpu::Buffer;
using pf::gpu::BufferDesc;
using pf::gpu::BufferUsageFlagBits;
using pf::gpu::BufferUsageFlags;
using pf::gpu::DeviceMemoryProperties;
using pf::gpu::find_class;
using pf::gpu::MemoryPropertyFlagBits;
using pf::gpu::MemoryPropertyFlags;
using pf::gpu::Reservation;
using pf::gpu::Shader;
using pf::gpu::StorageBuffer;
using pf::gpu_test_helpers::loader_available;
using pf::gpu_test_helpers::make_instance;
using pf::gpu_test_helpers::make_logical_device;

static_assert(std::is_move_constructible_v<pf::gpu::Binder<>>);
static_assert(!std::is_copy_constructible_v<pf::gpu::Binder<>>);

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

  const StorageBuffer view{&buffer, 128, 32};
  CHECK_FALSE(view.is_null());
  CHECK(view.buffer() == &buffer);
  CHECK(view.size_bytes() == 128u);
  CHECK(view.offset_bytes() == 32u);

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
  BinderPool<1> binder_pool{result->device, shader};
  Binder binder{binder_pool};
  CHECK(binder.native_set() == binder_pool.native_set(0));
  CHECK_FALSE(binder.is_bound(0));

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

  CHECK_NOTHROW(binder.update(StorageBuffer{&buffer}, 0));
  CHECK(binder.is_bound(0));
  CHECK(binder.storage<0>().buffer() == &buffer);
  CHECK_NOTHROW(binder.update(StorageBuffer{&buffer, 128, 64}, 0));
  CHECK(binder.storage<0>().size_bytes() == 128u);
  CHECK(binder.storage<0>().offset_bytes() == 64u);
  CHECK_NOTHROW(binder.update(buffer, 0));
  CHECK(binder.storage<0>().buffer() == &buffer);
  CHECK(binder.storage<0>().size_bytes() == VK_WHOLE_SIZE);

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_PF_REQUIRE_FAIL(binder.update(StorageBuffer{&buffer}, 1));
#endif

  Binder moved{std::move(binder)};
  CHECK(moved.is_bound(0));
  CHECK(moved.storage<0>().buffer() == &buffer);
  CHECK(binder.is_null());
  CHECK_FALSE(binder.is_bound(0));
}
