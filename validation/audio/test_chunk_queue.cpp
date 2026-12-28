#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>
#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::RequireFail;
using pf::audio::PcmFormat;
using pf::audio::PcmFrame;
using pf::audio::SPSCPcmChunkQueue;

namespace {

using StereoF32 = PcmFrame<PcmFormat::Type::F32, 2>;
using Slot = SPSCPcmChunkQueue::ChunkSlot;

constexpr std::size_t capacity = 4;
constexpr std::size_t frames_per_chunk = 64;

struct QueueStorage {
  alignas(SPSCPcmChunkQueue::alignment)
      std::array<std::byte, SPSCPcmChunkQueue::buffer_spec(capacity).size> bytes{};

  [[nodiscard]] SPSCPcmChunkQueue
  make_queue() {
    return SPSCPcmChunkQueue{
        pf::Buffer::from(bytes), capacity, frames_per_chunk, StereoF32::size_in_bytes};
  }
};

} // namespace

PF_TEST_CASE("SPSCPcmChunkQueue sizes caller-provided storage", "[audio][chunk_queue]") {
  const auto spec = SPSCPcmChunkQueue::buffer_spec(capacity);
  CHECK(spec.alignment == SPSCPcmChunkQueue::alignment);
  CHECK(spec.alignment % PF_CACHE_LINE_SIZE == 0);
  CHECK(spec.size >= capacity * frames_per_chunk * StereoF32::size_in_bytes);

  QueueStorage storage;
  auto queue = storage.make_queue();
  CHECK(queue.capacity() == capacity);
  CHECK(queue.frames_per_chunk() == frames_per_chunk);
  CHECK(queue.frame_bytes() == StereoF32::size_in_bytes);
  CHECK(queue.epoch() == 0);
  CHECK(queue.empty());
  CHECK(queue.size() == 0);
  CHECK(queue.remaining() == capacity);
  CHECK_FALSE(queue.full());
}

PF_TEST_CASE("SPSCPcmChunkQueue validates capacity and storage", "[audio][chunk_queue]") {
  CHECK_THROWS_AS(SPSCPcmChunkQueue::buffer_spec(1), RequireFail);
  CHECK_THROWS_AS(SPSCPcmChunkQueue::buffer_spec(3), RequireFail);
  CHECK_THROWS_AS(SPSCPcmChunkQueue::buffer_spec(std::numeric_limits<std::size_t>::max()),
                  RequireFail);
  CHECK_THROWS_AS(SPSCPcmChunkQueue::buffer_spec(std::uint64_t{1} << 63U), RequireFail);

  QueueStorage storage;
  CHECK_THROWS_AS(SPSCPcmChunkQueue(pf::Buffer::from(storage.bytes.data() + 1,
                                                     storage.bytes.size() - 1),
                                    capacity,
                                    frames_per_chunk,
                                    StereoF32::size_in_bytes),
                  RequireFail);
  CHECK_THROWS_AS(SPSCPcmChunkQueue(pf::Buffer::from(storage.bytes.data(), 16),
                                    capacity,
                                    frames_per_chunk,
                                    StereoF32::size_in_bytes),
                  RequireFail);
  CHECK_THROWS_AS(
      SPSCPcmChunkQueue(pf::Buffer::from(storage.bytes), capacity, frames_per_chunk, 0),
      RequireFail);
  CHECK_THROWS_AS(SPSCPcmChunkQueue(pf::Buffer::from(storage.bytes),
                                    capacity,
                                    SPSCPcmChunkQueue::max_chunk_bytes,
                                    2),
                  RequireFail);
  CHECK_THROWS_AS(
      SPSCPcmChunkQueue(
          pf::Buffer::from(storage.bytes), capacity, 0, StereoF32::size_in_bytes),
      RequireFail);

  constexpr std::size_t exact_frames =
      SPSCPcmChunkQueue::max_chunk_bytes / StereoF32::size_in_bytes;
  CHECK_NOTHROW(SPSCPcmChunkQueue(
      pf::Buffer::from(storage.bytes), capacity, exact_frames, StereoF32::size_in_bytes));
  CHECK_THROWS_AS(SPSCPcmChunkQueue(pf::Buffer::from(storage.bytes),
                                    capacity,
                                    exact_frames + 1,
                                    StereoF32::size_in_bytes),
                  RequireFail);
}

PF_TEST_CASE("SPSCPcmChunkQueue transfers descriptors and frames in FIFO order",
             "[audio][chunk_queue]") {
  QueueStorage storage;
  auto queue = storage.make_queue();

  const std::uint64_t total = capacity * 3;
  std::uint64_t pushed = 0;
  std::uint64_t popped = 0;
  while (pushed < total || popped < total) {
    if (pushed < total && !queue.full()) {
      Slot slot = queue.make_slot();
      slot.descriptor = {.source_frame = pushed * frames_per_chunk,
                         .frame_count = static_cast<std::uint32_t>(frames_per_chunk),
                         .end_of_stream = pushed + 1 == total,
                         .epoch = slot.descriptor.epoch};
      const auto frames = slot.frame_span<PcmFormat::Type::F32, 2>(frames_per_chunk);
      for (std::size_t i = 0; i < frames_per_chunk; ++i) {
        frames[i] = {static_cast<float>(pushed * frames_per_chunk + i), -1.0F};
      }
      REQUIRE(queue.try_push(slot));
      ++pushed;
    }

    if (const auto slot = queue.try_pop()) {
      CHECK(slot->descriptor.source_frame == popped * frames_per_chunk);
      CHECK(slot->descriptor.frame_count == frames_per_chunk);
      CHECK(slot->descriptor.end_of_stream == (popped + 1 == total));
      CHECK(slot->descriptor.epoch == 0);

      const auto frames =
          slot->frame_span<PcmFormat::Type::F32, 2>(slot->descriptor.frame_count);
      REQUIRE(frames.size() == frames_per_chunk);
      for (std::size_t i = 0; i < frames_per_chunk; ++i) {
        CHECK(frames[i][0] == static_cast<float>(popped * frames_per_chunk + i));
        CHECK(frames[i][1] == -1.0F);
      }
      ++popped;
    }
  }
  CHECK(queue.empty());
  CHECK_FALSE(queue.try_pop().has_value());

  Slot slot = queue.make_slot();
  slot.descriptor.frame_count = static_cast<std::uint32_t>(frames_per_chunk);
  for (std::size_t i = 0; i < capacity; ++i) {
    REQUIRE(queue.try_push(slot));
  }
  CHECK(queue.full());
  CHECK_FALSE(queue.try_push(slot));
  CHECK(queue.remaining() == 0);
  queue.clear();
  CHECK(queue.empty());
}

PF_TEST_CASE("SPSCPcmChunkQueue rejects invalid pushes and frames",
             "[audio][chunk_queue]") {
  QueueStorage storage;
  auto queue = storage.make_queue();
  Slot slot = queue.make_slot();

  CHECK(queue.try_push(slot));
  CHECK(queue.try_pop().has_value());
  slot.descriptor.frame_count = static_cast<std::uint32_t>(frames_per_chunk + 1);
  CHECK_THROWS_AS((void) queue.try_push(slot), RequireFail);
  slot.descriptor.frame_count = 1;
  Slot mismatched = slot;
  mismatched.frame_bytes = 0;
  CHECK_THROWS_AS((void) queue.try_push(mismatched), RequireFail);
  CHECK_THROWS_AS(
      (void) (slot.frame_span<PcmFormat::Type::F32, 1>(slot.descriptor.frame_count)),
      RequireFail);
  CHECK_THROWS_AS((void) (slot.frame_span<PcmFormat::Type::F32, 2>(2)), RequireFail);
  CHECK_THROWS_AS((void) (slot.frame_span<PcmFormat::Type::F32, 2>(
                      SPSCPcmChunkQueue::max_chunk_bytes / StereoF32::size_in_bytes + 1)),
                  RequireFail);
  CHECK(queue.empty());
  CHECK_FALSE(queue.try_pop().has_value());
  CHECK_THROWS_AS((void) queue.needs_refill(capacity), RequireFail);
}

PF_TEST_CASE("SPSCPcmChunkQueue signals refill and invalidates ready chunks",
             "[audio][chunk_queue]") {
  QueueStorage storage;
  auto queue = storage.make_queue();

  const std::uint64_t initial = queue.refill_generation();
  CHECK(queue.needs_refill(2));
  CHECK(queue.refill_generation() == initial + 1);
  CHECK(queue.needs_refill(0));
  CHECK(queue.refill_generation() == initial + 2);

  for (std::uint32_t i = 0; i < 3; ++i) {
    Slot slot = queue.make_slot();
    slot.descriptor.source_frame = i;
    slot.descriptor.frame_count = 1;
    slot.frame_span<PcmFormat::Type::F32, 2>(1)[0] = {static_cast<float>(i), 0.0F};
    REQUIRE(queue.try_push(slot));
  }
  CHECK_FALSE(queue.needs_refill(2));
  CHECK(queue.refill_generation() == initial + 2);
  CHECK(queue.needs_refill(3));
  CHECK(queue.refill_generation() == initial + 3);

  const std::uint64_t epoch = queue.epoch();
  queue.clear();
  CHECK(queue.empty());
  CHECK(queue.epoch() == epoch + 1);
  CHECK(queue.refill_generation() == initial + 4);

  Slot slot = queue.make_slot();
  slot.descriptor.source_frame = 99;
  slot.descriptor.frame_count = 1;
  slot.frame_span<PcmFormat::Type::F32, 2>(1)[0] = {42.0F, 0.0F};
  REQUIRE(queue.try_push(slot));
  const auto popped = queue.try_pop();
  REQUIRE(popped.has_value());
  CHECK(popped->descriptor.source_frame == 99);
  CHECK(popped->descriptor.epoch == epoch + 1);
  CHECK(popped->frame_span<PcmFormat::Type::F32, 2>(1)[0][0] == 42.0F);

  const std::uint64_t second_epoch = queue.epoch();
  queue.clear();
  CHECK(queue.epoch() == second_epoch + 1);
}

PF_TEST_CASE("SPSCPcmChunkQueue try_pop discards multiple stale-epoch slots",
             "[audio][chunk_queue]") {
  QueueStorage storage;
  auto queue = storage.make_queue();
  const std::uint64_t old_epoch = queue.epoch();
  queue.clear();

  for (std::uint32_t i = 0; i < 2; ++i) {
    Slot slot = queue.make_slot();
    slot.descriptor.source_frame = i;
    slot.descriptor.frame_count = 1;
    slot.descriptor.epoch = old_epoch;
    REQUIRE(queue.try_push(slot));
  }
  Slot fresh = queue.make_slot();
  fresh.descriptor.source_frame = 99;
  fresh.descriptor.frame_count = 1;
  REQUIRE(queue.try_push(fresh));

  const auto popped = queue.try_pop();
  REQUIRE(popped.has_value());
  CHECK(popped->descriptor.source_frame == 99);
  CHECK(popped->descriptor.epoch == old_epoch + 1);
  CHECK_FALSE(queue.try_pop().has_value());
}

PF_TEST_CASE("SPSCPcmChunkQueue works with minimum capacity two",
             "[audio][chunk_queue]") {
  alignas(SPSCPcmChunkQueue::alignment)
      std::array<std::byte, SPSCPcmChunkQueue::buffer_spec(2).size>
          bytes{};
  SPSCPcmChunkQueue queue{
      pf::Buffer::from(bytes), 2, frames_per_chunk, StereoF32::size_in_bytes};
  CHECK(queue.capacity() == 2);

  for (std::uint32_t i = 0; i < 2; ++i) {
    Slot slot = queue.make_slot();
    slot.descriptor.source_frame = 7 + i;
    slot.descriptor.frame_count = 1;
    slot.frame_span<PcmFormat::Type::F32, 2>(1)[0] = {3.0F + static_cast<float>(i), 0.0F};
    REQUIRE(queue.try_push(slot));
  }
  CHECK(queue.full());
  Slot full_slot = queue.make_slot();
  CHECK_FALSE(queue.try_push(full_slot));

  for (std::uint32_t i = 0; i < 2; ++i) {
    const auto popped = queue.try_pop();
    REQUIRE(popped.has_value());
    CHECK(popped->descriptor.source_frame == 7 + i);
    CHECK(popped->frame_span<PcmFormat::Type::F32, 2>(1)[0][0] ==
          3.0F + static_cast<float>(i));
  }
  CHECK(queue.empty());
  CHECK(queue.remaining() == 2);
}

PF_TEST_CASE("SPSCPcmChunkQueue streams chunks concurrently without races",
             "[audio][chunk_queue][concurrency]") {
  constexpr std::uint64_t total_chunks = 512;

  QueueStorage storage;
  auto queue = storage.make_queue();

  std::thread producer([&] {
    for (std::uint64_t chunk = 0; chunk < total_chunks;) {
      const std::uint64_t generation = queue.refill_generation();
      Slot slot = queue.make_slot();
      if (queue.full()) {
        while (queue.refill_generation() == generation)
          std::this_thread::yield();
        continue;
      }
      slot.descriptor = {.source_frame = chunk * frames_per_chunk,
                         .frame_count = static_cast<std::uint32_t>(frames_per_chunk),
                         .end_of_stream = chunk + 1 == total_chunks,
                         .epoch = slot.descriptor.epoch};
      const auto frames = slot.frame_span<PcmFormat::Type::F32, 2>(frames_per_chunk);
      for (std::size_t i = 0; i < frames_per_chunk; ++i) {
        frames[i] = {static_cast<float>(chunk * frames_per_chunk + i), 0.0F};
      }
      if (queue.try_push(slot)) ++chunk;
    }
  });

  std::size_t mismatches = 0;
  std::uint64_t consumed = 0;
  while (consumed < total_chunks) {
    const auto slot = queue.try_pop();
    if (!slot.has_value()) {
      std::this_thread::yield();
      continue;
    }
    CHECK(slot->descriptor.source_frame == consumed * frames_per_chunk);
    CHECK(slot->descriptor.frame_count == frames_per_chunk);
    CHECK(slot->descriptor.end_of_stream == (consumed + 1 == total_chunks));
    CHECK(slot->descriptor.epoch == 0);
    const auto frames =
        slot->frame_span<PcmFormat::Type::F32, 2>(slot->descriptor.frame_count);
    for (std::size_t i = 0; i < frames_per_chunk; ++i) {
      const float expected = static_cast<float>(consumed * frames_per_chunk + i);
      if (frames[i][0] != expected || frames[i][1] != 0.0F) ++mismatches;
    }
    ++consumed;
    (void) queue.needs_refill(1);
  }

  producer.join();
  CHECK(mismatches == 0);
  CHECK(queue.empty());
}

PF_TEST_CASE("SPSCPcmChunkQueue clear discards a producer's in-flight chunk",
             "[audio][chunk_queue][concurrency]") {
  QueueStorage storage;
  auto queue = storage.make_queue();

  std::atomic<bool> frames_written{false};
  std::atomic<bool> allow_push{false};
  std::atomic<bool> push_result{true};

  const std::uint64_t initial_epoch = queue.epoch();
  std::thread producer([&] {
    Slot slot = queue.make_slot();
    slot.descriptor.source_frame = 1;
    slot.descriptor.frame_count = static_cast<std::uint32_t>(frames_per_chunk);
    slot.descriptor.epoch = initial_epoch;
    const auto frames = slot.frame_span<PcmFormat::Type::F32, 2>(frames_per_chunk);
    for (std::size_t i = 0; i < frames_per_chunk; ++i)
      frames[i] = {-1.0F, -1.0F};
    frames_written.store(true, std::memory_order::release);
    while (!allow_push.load(std::memory_order::acquire))
      std::this_thread::yield();
    push_result.store(queue.try_push(slot), std::memory_order::release);
  });

  while (!frames_written.load(std::memory_order::acquire))
    std::this_thread::yield();
  queue.clear();
  allow_push.store(true, std::memory_order::release);
  producer.join();

  CHECK(push_result.load());
  CHECK(queue.epoch() == initial_epoch + 1);
  CHECK_FALSE(queue.try_pop().has_value());
  CHECK(queue.empty());

  Slot slot = queue.make_slot();
  slot.descriptor.source_frame = 99;
  slot.descriptor.frame_count = 1;
  slot.frame_span<PcmFormat::Type::F32, 2>(1)[0] = {7.0F, 0.0F};
  REQUIRE(queue.try_push(slot));
  const auto popped = queue.try_pop();
  REQUIRE(popped.has_value());
  CHECK(popped->descriptor.source_frame == 99);
  CHECK(popped->frame_span<PcmFormat::Type::F32, 2>(1)[0][0] == 7.0F);
}
