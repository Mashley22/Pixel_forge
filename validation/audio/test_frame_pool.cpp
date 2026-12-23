#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <thread>
#include <vector>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.audio;
import PixelForge.core;

namespace {

using pf::RequireFail;

using StereoF32 = pf::audio::PcmFrame<pf::audio::PcmFormat::Type::F32, 2>;
using StereoF32Pool = pf::audio::PcmFramePool<pf::audio::PcmFormat::Type::F32, 2>;

template <std::size_t TFrameCount>
struct StereoStorage {
  alignas(std::hardware_destructive_interference_size)
      std::array<StereoF32, TFrameCount> frames{};
};

template <typename TPool>
[[nodiscard]] std::vector<typename TPool::Slot>
drain(TPool& pool) {
  std::vector<typename TPool::Slot> slots;
  for (std::size_t i = 0; i < pool.capacity(); i++) {
    const auto slot = pool.allocate();
    REQUIRE_FALSE(slot.is_null());
    slots.push_back(slot);
  }
  return slots;
}

template <typename TSlot>
[[nodiscard]] std::vector<std::size_t>
sortedIndices(const std::vector<TSlot>& slots) {
  std::vector<std::size_t> result;
  result.reserve(slots.size());
  for (const auto& slot : slots) {
    result.push_back(slot.index);
  }
  std::sort(result.begin(), result.end());
  return result;
}

template <typename TPool>
void
checkDistinctFrames(TPool& pool, const std::vector<typename TPool::Slot>& slots) {
  for (const auto& slot : slots) {
    REQUIRE(slot.frame == pool.resolve(slot.index));
    REQUIRE(pool.is_known_to(*slot.frame));
    for (std::uint32_t ch = 0; ch < TPool::frame_type::channel_count; ch++) {
      (*slot.frame)[ch] = static_cast<typename TPool::frame_type::sample_type>(
          slot.index * 16U + ch + 1U);
    }
  }
  for (const auto& slot : slots) {
    for (std::uint32_t ch = 0; ch < TPool::frame_type::channel_count; ch++) {
      REQUIRE((*slot.frame)[ch] == static_cast<typename TPool::frame_type::sample_type>(
                                       slot.index * 16U + ch + 1U));
    }
  }
}

} // namespace

PF_TEST_CASE("frame pool derives geometry from caller-provided storage",
             "[audio][framePool]") {
  constexpr std::size_t frame_count = 8;
  StereoStorage<frame_count> storage;
  const pf::Buffer buffer{.data = pf::pointer_cast<std::byte*>(storage.frames.data()),
                          .size = sizeof(storage.frames)};

  StereoF32Pool pool{buffer};

  STATIC_REQUIRE(StereoF32Pool::frame_size == 8U);
  REQUIRE(pool.capacity() == frame_count);
  REQUIRE(pool.block_size() == 8U);
  REQUIRE(pool.storage().size == frame_count * pool.block_size());
  REQUIRE(pool.storage().data == buffer.data);
  REQUIRE_FALSE(pool.full());
  REQUIRE(pool.resolve(0) == storage.frames.data());
  REQUIRE(pool.resolve(frame_count - 1) == storage.frames.data() + frame_count - 1);
  REQUIRE_FALSE(pool.is_known_to(pf::Buffer::null()));
}

PF_TEST_CASE("frame pool accepts typed ObjectStorage and rounds capacity down",
             "[audio][framePool]") {
  using ThreeChannelU8 = pf::audio::PcmFramePool<pf::audio::PcmFormat::Type::U8, 3>;
  alignas(std::hardware_destructive_interference_size)
      std::array<ThreeChannelU8::frame_type, 8>
          frames{};

  ThreeChannelU8 pool{pf::ObjectStorage<ThreeChannelU8::frame_type>{
      .data = frames.data(), .size = frames.size()}};

  STATIC_REQUIRE(ThreeChannelU8::frame_size == 3U);
  REQUIRE(pool.block_size() == 4U);
  REQUIRE(pool.storage().size == 2U * 8U);
  REQUIRE(pool.capacity() == 2U);

  const auto first = pool.allocate();
  const auto second = pool.allocate();
  REQUIRE_FALSE(first.is_null());
  REQUIRE_FALSE(second.is_null());
  REQUIRE(first.index != second.index);
  REQUIRE(pool.full());
  REQUIRE(pool.allocate().is_null());

  pool.deallocate(first);
  pool.deallocate(second);
  REQUIRE_FALSE(pool.full());
}

PF_TEST_CASE("frame pool allocates typed frames and frees by slot, index or pointer",
             "[audio][framePool]") {
  constexpr std::size_t frame_count = 8;
  StereoStorage<frame_count> storage;
  StereoF32Pool pool{
      pf::Buffer{.data = pf::pointer_cast<std::byte*>(storage.frames.data()),
                 .size = sizeof(storage.frames)}};

  const auto slots = drain(pool);
  REQUIRE(pool.full());
  checkDistinctFrames(pool, slots);

  const auto indices = sortedIndices(slots);
  std::vector<std::size_t> expected(frame_count);
  std::iota(expected.begin(), expected.end(), std::size_t{0});
  REQUIRE(indices == expected);

  pool.deallocate(slots[0]);
  pool.deallocate(slots[1].index);
  pool.deallocate(slots[2].frame);
  pool.deallocate(static_cast<StereoF32*>(nullptr));
  REQUIRE_FALSE(pool.full());

  std::vector<std::size_t> reused;
  for (std::size_t i = 0; i < 3; i++) {
    const auto slot = pool.allocate();
    REQUIRE_FALSE(slot.is_null());
    reused.push_back(slot.index);
  }
  std::sort(reused.begin(), reused.end());
  REQUIRE(reused == std::vector<std::size_t>{0, 1, 2});
  REQUIRE(pool.full());

  StereoF32 foreign{};
  REQUIRE_FALSE(pool.is_known_to(foreign));
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_PF_REQUIRE_FAIL(pool.deallocate(&foreign));
#endif
}

PF_TEST_CASE("frame pool keeps non power of two frames aligned and intact",
             "[audio][framePool]") {
  using ThreeChannelF32 = pf::audio::PcmFramePool<pf::audio::PcmFormat::Type::F32, 3>;
  alignas(std::hardware_destructive_interference_size)
      std::array<ThreeChannelF32::frame_type, 8>
          frames{};

  ThreeChannelF32 pool{pf::Buffer{.data = pf::pointer_cast<std::byte*>(frames.data()),
                                  .size = sizeof(frames)}};

  STATIC_REQUIRE(ThreeChannelF32::frame_size == 12U);
  REQUIRE(pool.block_size() == 16U);
  REQUIRE(pool.capacity() == 4U);

  const auto slots = drain(pool);
  for (const auto& slot : slots) {
    REQUIRE(pf::pointer_cast<std::uintptr_t>(slot.frame) %
                alignof(ThreeChannelF32::frame_type) ==
            0);
  }
  checkDistinctFrames(pool, slots);
  REQUIRE(pool.full());
  REQUIRE(pool.allocate().is_null());

  for (const auto& slot : slots) {
    pool.deallocate(slot);
  }
  REQUIRE_FALSE(pool.full());
}

PF_TEST_CASE("frame pool concurrent churn never double hands out a frame",
             "[audio][framePool]") {
  constexpr std::size_t frame_count = 8;
  constexpr std::size_t thread_count = 8;
  constexpr std::size_t iterations = 2000;

  StereoStorage<frame_count> storage;
  StereoF32Pool pool{
      pf::Buffer{.data = pf::pointer_cast<std::byte*>(storage.frames.data()),
                 .size = sizeof(storage.frames)}};

  std::array<std::atomic<std::uint32_t>, frame_count> claims{};
  std::atomic<std::size_t> double_claims{0};
  std::atomic<std::size_t> allocations{0};

  const auto worker = [&pool, &claims, &double_claims, &allocations]() {
    for (std::size_t i = 0; i < iterations; i++) {
      const auto slot = pool.allocate();
      if (slot.is_null()) {
        continue;
      }
      allocations.fetch_add(1, std::memory_order::relaxed);
      if (claims[slot.index].fetch_add(1, std::memory_order::acq_rel) != 0) {
        double_claims.fetch_add(1, std::memory_order::relaxed);
      }
      for (std::uint32_t ch = 0; ch < StereoF32::channel_count; ch++) {
        (*slot.frame)[ch] = static_cast<float>(slot.index * 16U + ch);
      }
      claims[slot.index].fetch_sub(1, std::memory_order::acq_rel);
      pool.deallocate(slot);
    }
  };

  std::vector<std::thread> workers;
  workers.reserve(thread_count);
  for (std::size_t i = 0; i < thread_count; i++) {
    workers.emplace_back(worker);
  }
  for (auto& thread : workers) {
    thread.join();
  }

  REQUIRE(double_claims.load(std::memory_order::relaxed) == 0);
  REQUIRE(allocations.load(std::memory_order::relaxed) > 0);
  REQUIRE_FALSE(pool.full());
  const auto slots = drain(pool);
  REQUIRE(pool.full());
  const auto indices = sortedIndices(slots);
  std::vector<std::size_t> expected(frame_count);
  std::iota(expected.begin(), expected.end(), std::size_t{0});
  REQUIRE(indices == expected);
  for (const auto& slot : slots) {
    pool.deallocate(slot);
  }
}
