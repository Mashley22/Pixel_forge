#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>
#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::RequireFail;
using pf::audio::PcmChunkDescriptor;
using pf::audio::PcmFormat;
using pf::audio::PcmFrame;
using pf::audio::SPSCPcmChunkQueue;

namespace {

using StereoF32 = PcmFrame<PcmFormat::Type::F32, 2>;

constexpr std::size_t capacity = 4;
constexpr std::size_t frames_per_chunk = 64;

struct QueueStorage {
  alignas(PF_CACHE_LINE_SIZE) std::array<
      std::byte,
      SPSCPcmChunkQueue::buffer_spec(capacity, frames_per_chunk, StereoF32::size_in_bytes)
          .size> bytes{};

  [[nodiscard]] SPSCPcmChunkQueue
  make_queue() {
    return SPSCPcmChunkQueue{
        pf::Buffer::from(bytes), capacity, frames_per_chunk, StereoF32::size_in_bytes};
  }
};

} // namespace

PF_TEST_CASE("SPSCPcmChunkQueue sizes caller-provided storage", "[audio][chunk_queue]") {
  const std::size_t stride =
      SPSCPcmChunkQueue::chunk_stride(frames_per_chunk, StereoF32::size_in_bytes);
  const auto spec = SPSCPcmChunkQueue::buffer_spec(
      capacity, frames_per_chunk, StereoF32::size_in_bytes);

  CHECK(stride % PF_CACHE_LINE_SIZE == 0);
  CHECK(stride >= frames_per_chunk * StereoF32::size_in_bytes);
  CHECK(spec.alignment == PF_CACHE_LINE_SIZE);
  CHECK(spec.size > capacity * stride);

  QueueStorage storage;
  auto queue = storage.make_queue();
  CHECK(queue.capacity() == capacity);
  CHECK(queue.frames_per_chunk() == frames_per_chunk);
  CHECK(queue.frame_bytes() == StereoF32::size_in_bytes);
  CHECK(queue.chunk_stride() == stride);
  CHECK(queue.epoch() == 0);
  CHECK(queue.empty());
  CHECK(queue.size() == 0);
  CHECK(queue.remaining() == capacity);
  CHECK(queue.free_count() == capacity);
  CHECK_FALSE(queue.full());
}

PF_TEST_CASE("SPSCPcmChunkQueue validates capacity and storage", "[audio][chunk_queue]") {
  CHECK_THROWS_AS(
      SPSCPcmChunkQueue::buffer_spec(3, frames_per_chunk, StereoF32::size_in_bytes),
      RequireFail);
  CHECK_THROWS_AS(SPSCPcmChunkQueue::buffer_spec(std::uint64_t{1} << 32U,
                                                 frames_per_chunk,
                                                 StereoF32::size_in_bytes),
                  RequireFail);
  CHECK_THROWS_AS(SPSCPcmChunkQueue::chunk_stride(0, StereoF32::size_in_bytes),
                  RequireFail);
  CHECK_THROWS_AS(SPSCPcmChunkQueue::chunk_stride(frames_per_chunk, 0), RequireFail);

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
  CHECK_THROWS_AS(SPSCPcmChunkQueue(pf::Buffer::from(storage.bytes),
                                    capacity,
                                    frames_per_chunk,
                                    StereoF32::size_in_bytes + 1),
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
    if (pushed < total) {
      auto writable = queue.try_writable_chunk<PcmFormat::Type::F32, 2>();
      if (writable.has_value()) {
        REQUIRE(writable->frames.size() == frames_per_chunk);
        for (std::size_t i = 0; i < frames_per_chunk; ++i) {
          writable->frames[i] = {static_cast<float>(pushed * frames_per_chunk + i),
                                 -1.0F};
        }
        REQUIRE(
            queue.try_push({.source_frame = pushed * frames_per_chunk,
                            .frame_count = static_cast<std::uint32_t>(frames_per_chunk),
                            .end_of_stream = pushed + 1 == total}));
        ++pushed;
      }
    }

    PcmChunkDescriptor descriptor{};
    if (queue.try_front(descriptor)) {
      CHECK(descriptor.source_frame == popped * frames_per_chunk);
      CHECK(descriptor.frame_count == frames_per_chunk);
      CHECK(descriptor.end_of_stream == (popped + 1 == total));

      const auto frames = queue.front_frames<PcmFormat::Type::F32, 2>();
      REQUIRE(frames.size() == frames_per_chunk);
      for (std::size_t i = 0; i < frames_per_chunk; ++i) {
        CHECK(frames[i][0] == static_cast<float>(popped * frames_per_chunk + i));
        CHECK(frames[i][1] == -1.0F);
      }
      queue.pop();
      ++popped;
    }
  }
  PcmChunkDescriptor ignored{};
  CHECK(queue.empty());
  CHECK_FALSE(queue.try_front(ignored));
  CHECK(queue.free_count() == capacity);

  for (std::size_t i = 0; i < capacity; ++i) {
    REQUIRE(queue.try_writable_chunk<PcmFormat::Type::F32, 2>().has_value());
    REQUIRE(
        queue.try_push({.frame_count = static_cast<std::uint32_t>(frames_per_chunk)}));
  }
  CHECK(queue.full());
  CHECK_FALSE(queue.try_writable_chunk<PcmFormat::Type::F32, 2>().has_value());
  CHECK(queue.remaining() == 0);
  queue.clear();
  CHECK(queue.empty());
  CHECK(queue.free_count() == capacity);
}

PF_TEST_CASE("SPSCPcmChunkQueue rejects invalid pushes and empty pops",
             "[audio][chunk_queue]") {
  QueueStorage storage;
  auto queue = storage.make_queue();
  CHECK_FALSE(queue.try_push({}));
  auto writable = queue.try_writable_chunk<PcmFormat::Type::F32, 2>();
  REQUIRE(writable.has_value());
  CHECK_THROWS_AS((void) (queue.try_writable_chunk<PcmFormat::Type::F32, 2>()),
                  RequireFail);
  CHECK_THROWS_AS((void) queue.try_push(
                      {.frame_count = static_cast<std::uint32_t>(frames_per_chunk + 1)}),
                  RequireFail);
  CHECK(queue.try_push({}));
  CHECK_FALSE(queue.try_push({}));
  CHECK_THROWS_AS(queue.pop(), RequireFail);
  CHECK_THROWS_AS((void) (queue.front_frames<PcmFormat::Type::F32, 2>()), RequireFail);
  CHECK_THROWS_AS((void) (queue.try_writable_chunk<PcmFormat::Type::F32, 1>()),
                  RequireFail);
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
    auto writable = queue.try_writable_chunk<PcmFormat::Type::F32, 2>();
    REQUIRE(writable.has_value());
    writable->frames[0] = {static_cast<float>(i), 0.0F};
    REQUIRE(queue.try_push({.source_frame = i, .frame_count = 1}));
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
  CHECK(queue.free_count() == capacity);

  auto writable = queue.try_writable_chunk<PcmFormat::Type::F32, 2>();
  REQUIRE(writable.has_value());
  CHECK(writable->epoch == epoch + 1);
  writable->frames[0] = {42.0F, 0.0F};
  REQUIRE(queue.try_push({.source_frame = 99, .frame_count = 1}));
  PcmChunkDescriptor descriptor{};
  REQUIRE(queue.try_front(descriptor));
  CHECK(descriptor.source_frame == 99);
  CHECK(queue.front_frames<PcmFormat::Type::F32, 2>()[0][0] == 42.0F);
  PcmChunkDescriptor double_peek{};
  CHECK_THROWS_AS((void) queue.try_front(double_peek), RequireFail);
  queue.pop();

  const std::uint64_t second_epoch = queue.epoch();
  queue.clear();
  CHECK(queue.epoch() == second_epoch + 1);
  CHECK(queue.free_count() == capacity);
}

PF_TEST_CASE("SPSCPcmChunkQueue clear releases the front chunk and ready chunks",
             "[audio][chunk_queue]") {
  QueueStorage storage;
  auto queue = storage.make_queue();

  for (std::uint32_t i = 0; i < 2; ++i) {
    auto writable = queue.try_writable_chunk<PcmFormat::Type::F32, 2>();
    REQUIRE(writable.has_value());
    writable->frames[0] = {static_cast<float>(i), 0.0F};
    REQUIRE(queue.try_push({.source_frame = i, .frame_count = 1}));
  }
  PcmChunkDescriptor descriptor{};
  REQUIRE(queue.try_front(descriptor));
  CHECK(descriptor.source_frame == 0);
  CHECK(queue.size() == 1);
  CHECK(queue.free_count() == capacity - 2);

  queue.clear();
  CHECK(queue.empty());
  CHECK(queue.free_count() == capacity);
  PcmChunkDescriptor ignored{};
  CHECK_FALSE(queue.try_front(ignored));
}

PF_TEST_CASE("SPSCPcmChunkQueue works with minimum capacity two",
             "[audio][chunk_queue]") {
  constexpr std::size_t min_capacity = 2;
  alignas(PF_CACHE_LINE_SIZE)
      std::array<std::byte,
                 SPSCPcmChunkQueue::buffer_spec(
                     min_capacity, frames_per_chunk, StereoF32::size_in_bytes)
                     .size>
          bytes{};
  SPSCPcmChunkQueue queue{
      pf::Buffer::from(bytes), min_capacity, frames_per_chunk, StereoF32::size_in_bytes};
  CHECK(queue.capacity() == min_capacity);
  CHECK(queue.free_count() == min_capacity);

  for (std::uint32_t i = 0; i < min_capacity; ++i) {
    auto writable = queue.try_writable_chunk<PcmFormat::Type::F32, 2>();
    REQUIRE(writable.has_value());
    writable->frames[0] = {3.0F + static_cast<float>(i), 0.0F};
    REQUIRE(queue.try_push({.source_frame = 7 + i, .frame_count = 1}));
  }
  CHECK(queue.full());
  CHECK_FALSE(queue.try_writable_chunk<PcmFormat::Type::F32, 2>().has_value());

  for (std::uint32_t i = 0; i < min_capacity; ++i) {
    PcmChunkDescriptor descriptor{};
    REQUIRE(queue.try_front(descriptor));
    CHECK(descriptor.source_frame == 7 + i);
    CHECK(queue.front_frames<PcmFormat::Type::F32, 2>()[0][0] ==
          3.0F + static_cast<float>(i));
    queue.pop();
  }
  CHECK(queue.empty());
  CHECK(queue.free_count() == min_capacity);
}

PF_TEST_CASE("SPSCPcmChunkQueue streams chunks concurrently without races",
             "[audio][chunk_queue][concurrency]") {
  constexpr std::uint64_t total_chunks = 512;

  QueueStorage storage;
  auto queue = storage.make_queue();

  std::thread producer([&] {
    for (std::uint64_t chunk = 0; chunk < total_chunks;) {
      const std::uint64_t generation = queue.refill_generation();
      auto writable = queue.try_writable_chunk<PcmFormat::Type::F32, 2>();
      if (!writable.has_value()) {
        while (queue.refill_generation() == generation)
          std::this_thread::yield();
        continue;
      }
      for (std::size_t i = 0; i < frames_per_chunk; ++i) {
        writable->frames[i] = {static_cast<float>(chunk * frames_per_chunk + i), 0.0F};
      }
      if (queue.try_push({.source_frame = chunk * frames_per_chunk,
                          .frame_count = static_cast<std::uint32_t>(frames_per_chunk),
                          .end_of_stream = chunk + 1 == total_chunks})) {
        ++chunk;
      }
    }
  });

  std::size_t mismatches = 0;
  std::uint64_t consumed = 0;
  while (consumed < total_chunks) {
    PcmChunkDescriptor descriptor{};
    if (!queue.try_front(descriptor)) {
      std::this_thread::yield();
      continue;
    }
    CHECK(descriptor.source_frame == consumed * frames_per_chunk);
    CHECK(descriptor.frame_count == frames_per_chunk);
    CHECK(descriptor.end_of_stream == (consumed + 1 == total_chunks));
    const auto frames = queue.front_frames<PcmFormat::Type::F32, 2>();
    for (std::size_t i = 0; i < frames_per_chunk; ++i) {
      const float expected = static_cast<float>(consumed * frames_per_chunk + i);
      if (frames[i][0] != expected || frames[i][1] != 0.0F) ++mismatches;
    }
    queue.pop();
    ++consumed;
    (void) queue.needs_refill(1);
  }

  producer.join();
  CHECK(mismatches == 0);
  CHECK(queue.empty());
  CHECK(queue.free_count() == capacity);
}

PF_TEST_CASE("SPSCPcmChunkQueue clear discards a producer's in-flight chunk",
             "[audio][chunk_queue][concurrency]") {
  QueueStorage storage;
  auto queue = storage.make_queue();

  std::atomic<bool> frames_written{false};
  std::atomic<bool> allow_push{false};
  std::atomic<bool> push_result{true};
  std::atomic<bool> claimed{false};

  const std::uint64_t initial_epoch = queue.epoch();
  std::thread producer([&] {
    auto writable = queue.try_writable_chunk<PcmFormat::Type::F32, 2>();
    if (!writable.has_value()) {
      claimed.store(false, std::memory_order::release);
      frames_written.store(true, std::memory_order::release);
      return;
    }
    claimed.store(true, std::memory_order::release);
    for (std::size_t i = 0; i < frames_per_chunk; ++i) {
      writable->frames[i] = {-1.0F, -1.0F};
    }
    frames_written.store(true, std::memory_order::release);
    while (!allow_push.load(std::memory_order::acquire))
      std::this_thread::yield();
    push_result.store(
        queue.try_push({.source_frame = 1,
                        .frame_count = static_cast<std::uint32_t>(frames_per_chunk)}),
        std::memory_order::release);
  });

  while (!frames_written.load(std::memory_order::acquire))
    std::this_thread::yield();
  queue.clear();
  allow_push.store(true, std::memory_order::release);
  producer.join();

  CHECK(claimed.load());
  CHECK(push_result.load());
  CHECK(queue.epoch() == initial_epoch + 1);
  PcmChunkDescriptor descriptor{};
  CHECK_FALSE(queue.try_front(descriptor));
  CHECK(queue.free_count() == capacity);

  auto writable = queue.try_writable_chunk<PcmFormat::Type::F32, 2>();
  REQUIRE(writable.has_value());
  CHECK(writable->epoch == initial_epoch + 1);
  writable->frames[0] = {7.0F, 0.0F};
  REQUIRE(queue.try_push({.source_frame = 99, .frame_count = 1}));
  REQUIRE(queue.try_front(descriptor));
  CHECK(descriptor.source_frame == 99);
  CHECK(queue.front_frames<PcmFormat::Type::F32, 2>()[0][0] == 7.0F);
}
