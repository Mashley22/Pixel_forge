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

using pf::audio::PcmFormat;
using pf::audio::PcmFrame;
using pf::audio::PcmFramePool;

using StereoF32 = PcmFrame<PcmFormat::Type::F32, 2>;
using ThreeChannelF32 = PcmFrame<PcmFormat::Type::F32, 3>;
using ThreeChannelU8 = PcmFrame<PcmFormat::Type::U8, 3>;

constexpr std::size_t frames_per_block = 8;
constexpr std::size_t frame_bytes = 16;
constexpr std::size_t block_count = 8;

struct PoolStorage {
  alignas(std::hardware_destructive_interference_size)
      std::array<std::byte, frames_per_block * frame_bytes * block_count> bytes{};

  [[nodiscard]] pf::Buffer
  buffer() {
    return pf::Buffer::from(bytes);
  }
};

template <typename TPool, PcmFormat::Type TFormat, std::uint32_t TChannels>
[[nodiscard]] std::vector<typename TPool::template Slot<TFormat, TChannels>>
drain(TPool& pool) {
  using slot_type = typename TPool::template Slot<TFormat, TChannels>;
  std::vector<slot_type> slots;
  for (std::size_t i = 0; i < pool.capacity(); i++) {
    const auto slot = pool.template allocate<TFormat, TChannels>();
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

template <typename TPool, PcmFormat::Type TFormat, std::uint32_t TChannels>
void
checkDistinctBlocks(
    TPool& pool,
    const std::vector<typename TPool::template Slot<TFormat, TChannels>>& slots) {
  for (const auto& slot : slots) {
    REQUIRE(slot.frames == pool.template resolve<TFormat, TChannels>(slot.index));
    REQUIRE(pool.is_known_to(*slot.frames));
    const auto span = pool.frame_span(slot);
    REQUIRE(span.size() == pool.frames_per_block());
    for (std::size_t frame = 0; frame < span.size(); frame++) {
      for (std::uint32_t ch = 0; ch < TChannels; ch++) {
        span[frame][ch] = static_cast<typename decltype(span)::element_type::sample_type>(
            slot.index * 1024U + frame * 16U + ch + 1U);
      }
    }
  }
  for (const auto& slot : slots) {
    const auto span = pool.frame_span(slot);
    for (std::size_t frame = 0; frame < span.size(); frame++) {
      for (std::uint32_t ch = 0; ch < TChannels; ch++) {
        REQUIRE(span[frame][ch] ==
                static_cast<typename decltype(span)::element_type::sample_type>(
                    slot.index * 1024U + frame * 16U + ch + 1U));
      }
    }
  }
}

} // namespace

PF_TEST_CASE("frame pool derives geometry from caller-provided storage",
             "[audio][framePool]") {
  constexpr std::size_t frames_per_blk = 1024;
  constexpr std::size_t blocks = 4;
  alignas(std::hardware_destructive_interference_size)
      std::array<std::byte, frames_per_blk * frame_bytes * blocks>
          bytes{};
  const pf::Buffer buffer = pf::Buffer::from(bytes);

  PcmFramePool pool{buffer, frames_per_blk, frame_bytes};

  REQUIRE(pool.frames_per_block() == frames_per_blk);
  REQUIRE(pool.frame_bytes() == frame_bytes);
  REQUIRE(pool.capacity() == blocks);
  REQUIRE(pool.block_size() == frames_per_blk * frame_bytes);
  REQUIRE(pool.storage().size == blocks * pool.block_size());
  REQUIRE(pool.storage().data == buffer.data);
  REQUIRE_FALSE(pool.full());
  REQUIRE(pool.resolve<PcmFormat::Type::F32, 2>(0) ==
          pf::pointer_cast<StereoF32*>(bytes.data()));
  REQUIRE(pool.resolve<PcmFormat::Type::F32, 2>(blocks - 1) ==
          pf::pointer_cast<StereoF32*>(bytes.data()) +
              (blocks - 1) * (pool.block_size() / sizeof(StereoF32)));
  REQUIRE_FALSE(pool.is_known_to(pf::Buffer::null()));
}

PF_TEST_CASE("frame pool accepts ObjectStorage and rounds capacity down",
             "[audio][framePool]") {
  alignas(std::hardware_destructive_interference_size) std::array<std::uint64_t, 16>
      words{};
  PcmFramePool pool{
      pf::ObjectStorage<std::uint64_t>{.data = words.data(), .size = words.size()},
      frames_per_block,
      3U};

  REQUIRE(pool.frames_per_block() == frames_per_block);
  REQUIRE(pool.frame_bytes() == 3U);
  REQUIRE(pool.block_size() == 32U);
  REQUIRE(pool.storage().size == 4U * 32U);
  REQUIRE(pool.capacity() == 4U);

  const auto slots = drain<PcmFramePool, PcmFormat::Type::U8, 3>(pool);
  REQUIRE(pool.full());
  REQUIRE(pool.allocate<PcmFormat::Type::U8, 3>().is_null());
  REQUIRE(pool.frame_span(slots[0]).size() == frames_per_block);

  for (const auto& slot : slots) {
    pool.deallocate(slot);
  }
  REQUIRE_FALSE(pool.full());
}

PF_TEST_CASE("frame pool derives frame bytes from PcmFormat or frame storage",
             "[audio][framePool]") {
  alignas(std::hardware_destructive_interference_size)
      std::array<std::byte, frames_per_block * 16U>
          bytes{};

  PcmFramePool from_format{pf::Buffer::from(bytes),
                           frames_per_block,
                           PcmFormat{.type = PcmFormat::Type::F32, .channels = 3}};
  REQUIRE(from_format.frame_bytes() == 12U);
  REQUIRE(from_format.block_size() == 128U);
  const auto slot = from_format.allocate<PcmFormat::Type::F32, 3>();
  REQUIRE_FALSE(slot.is_null());
  REQUIRE(from_format.frame_span(slot).size() == frames_per_block);
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_PF_REQUIRE_FAIL((from_format.allocate<PcmFormat::Type::F32, 4>()));
#endif
  from_format.deallocate(slot);

  alignas(std::hardware_destructive_interference_size)
      std::array<StereoF32, frames_per_block>
          typed_frames{};
  PcmFramePool from_storage{pf::ObjectStorage<StereoF32>{.data = typed_frames.data(),
                                                         .size = typed_frames.size()},
                            frames_per_block};
  REQUIRE(from_storage.frame_bytes() == sizeof(StereoF32));
  REQUIRE(from_storage.block_size() == sizeof(StereoF32) * frames_per_block);
  REQUIRE(from_storage.capacity() == 1U);
  const auto typed_slot = from_storage.allocate<PcmFormat::Type::F32, 2>();
  REQUIRE_FALSE(typed_slot.is_null());
  REQUIRE(typed_slot.frames == typed_frames.data());
  REQUIRE(from_storage.full());
  from_storage.deallocate(typed_slot);
}

PF_TEST_CASE("frame pool allocates fixed frame blocks for multiple formats",
             "[audio][framePool]") {
  PoolStorage storage;
  PcmFramePool pool{storage.buffer(), frames_per_block, frame_bytes};

  const auto slots = drain<PcmFramePool, PcmFormat::Type::F32, 2>(pool);
  REQUIRE(pool.full());
  checkDistinctBlocks<PcmFramePool, PcmFormat::Type::F32, 2>(pool, slots);

  const auto indices = sortedIndices(slots);
  std::vector<std::size_t> expected(block_count);
  std::iota(expected.begin(), expected.end(), std::size_t{0});
  REQUIRE(indices == expected);

  pool.deallocate(slots[0]);
  pool.deallocate(slots[1].index);
  pool.deallocate(slots[2].frames);
  pool.deallocate(static_cast<StereoF32*>(nullptr));
  REQUIRE_FALSE(pool.full());

  std::vector<std::size_t> reused;
  for (std::size_t i = 0; i < 3; i++) {
    const auto slot = pool.allocate<PcmFormat::Type::F32, 2>();
    REQUIRE_FALSE(slot.is_null());
    reused.push_back(slot.index);
  }
  std::sort(reused.begin(), reused.end());
  REQUIRE(reused == std::vector<std::size_t>{0, 1, 2});
  REQUIRE(pool.full());

  for (const auto& slot : slots) {
    pool.deallocate(slot);
  }
  const auto u8 = pool.allocate<PcmFormat::Type::U8, 3>();
  const auto f32 = pool.allocate<PcmFormat::Type::F32, 3>();
  REQUIRE_FALSE(u8.is_null());
  REQUIRE_FALSE(f32.is_null());
  REQUIRE(u8.index != f32.index);
  REQUIRE(pool.frame_span(u8).size() == frames_per_block);
  REQUIRE(pool.frame_span(f32).size() == frames_per_block);
  pool.deallocate(u8);
  pool.deallocate(f32);

  ThreeChannelF32 foreign{};
  REQUIRE_FALSE(pool.is_known_to(foreign));
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_PF_REQUIRE_FAIL(pool.deallocate(&foreign));
  REQUIRE_PF_REQUIRE_FAIL((pool.allocate<PcmFormat::Type::F32, 8>()));
#endif
}

PF_TEST_CASE("frame pool keeps non power of two frames aligned and intact",
             "[audio][framePool]") {
  PoolStorage storage;
  PcmFramePool pool{storage.buffer(), frames_per_block, frame_bytes};

  const auto slots = drain<PcmFramePool, PcmFormat::Type::F32, 3>(pool);
  for (const auto& slot : slots) {
    REQUIRE(pf::pointer_cast<std::uintptr_t>(slot.frames) % alignof(ThreeChannelF32) ==
            0);
  }
  checkDistinctBlocks<PcmFramePool, PcmFormat::Type::F32, 3>(pool, slots);
  REQUIRE(pool.full());
  REQUIRE(pool.allocate<PcmFormat::Type::F32, 3>().is_null());

  for (const auto& slot : slots) {
    pool.deallocate(slot);
  }
  REQUIRE_FALSE(pool.full());
}

PF_TEST_CASE("frame pool concurrent churn never double hands out a block",
             "[audio][framePool]") {
  constexpr std::size_t thread_count = 8;
  constexpr std::size_t iterations = 2000;

  PoolStorage storage;
  PcmFramePool pool{storage.buffer(), frames_per_block, frame_bytes};

  std::array<std::atomic<std::uint32_t>, block_count> claims{};
  std::atomic<std::size_t> double_claims{0};
  std::atomic<std::size_t> allocations{0};

  const auto worker = [&pool, &claims, &double_claims, &allocations]() {
    for (std::size_t i = 0; i < iterations; i++) {
      const auto slot = pool.allocate<PcmFormat::Type::F32, 2>();
      if (slot.is_null()) {
        continue;
      }
      allocations.fetch_add(1, std::memory_order::relaxed);
      if (claims[slot.index].fetch_add(1, std::memory_order::acq_rel) != 0) {
        double_claims.fetch_add(1, std::memory_order::relaxed);
      }
      const auto span = pool.frame_span(slot);
      for (std::size_t frame = 0; frame < span.size(); frame++) {
        for (std::uint32_t ch = 0; ch < StereoF32::channel_count; ch++) {
          span[frame][ch] = static_cast<float>(slot.index * 1024U + frame * 16U + ch);
        }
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
  const auto slots = drain<PcmFramePool, PcmFormat::Type::F32, 2>(pool);
  REQUIRE(pool.full());
  const auto indices = sortedIndices(slots);
  std::vector<std::size_t> expected(block_count);
  std::iota(expected.begin(), expected.end(), std::size_t{0});
  REQUIRE(indices == expected);
  for (const auto& slot : slots) {
    pool.deallocate(slot);
  }
}
