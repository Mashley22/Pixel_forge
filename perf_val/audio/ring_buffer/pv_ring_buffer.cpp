#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

#include <PixelForge/core/macros.hpp>
#include <catch2/catch_all.hpp>
#include <miniaudio.h>

import Benchpp;
import PixelForge.containers;
import PixelForge.core;

// Compares miniaudio's byte ring buffer (ma_rb / ma_pcm_rb) with the PF ring
// queues on equivalent producer -> ring -> consumer transfers:
//   - scalar: one 4-byte value per round trip (command-sized payload)
//   - pcm_chunk: one 8192-byte f32 stereo block per round trip (1024 frames)
//   - spsc_threads: contended two-thread SPSC streaming of 4-byte values
//
// All workloads copy the payload into the ring and back out so both sides move
// the same bytes. PF's chunk path returns std::optional<PcmChunk> by value,
// whereas miniaudio's acquire/commit writes directly through returned pointers
// (and can avoid the extra copies altogether for in-place PCM generation).

namespace pf::audio::perf {

namespace {

constexpr std::size_t cache_line_size = 64;
constexpr std::size_t run_count = 7;
constexpr std::size_t warmup_divisor = 8;
constexpr std::size_t scalar_iterations = 2'000'000;
constexpr std::size_t chunk_iterations = 20'000;
constexpr std::size_t thread_item_iterations = 1'000'000;
constexpr std::size_t scalar_capacity = 1024;
constexpr std::size_t bytes_per_frame = 8;
constexpr std::size_t chunk_bytes = 8192;
constexpr std::size_t chunk_capacity = 2;
constexpr std::size_t spin_before_yield = 64;
constexpr std::size_t fill_mask = 0xFFU;
constexpr std::uint64_t byte_broadcast = 0x0101010101010101ULL;
constexpr std::size_t words_per_chunk = chunk_bytes / sizeof(std::uint64_t);
constexpr double nanoseconds_per_second = 1'000'000'000.0;
constexpr double bytes_per_mib = 1024.0 * 1024.0;

struct alignas(cache_line_size) PcmChunk {
  std::array<std::byte, chunk_bytes> data{};
};

// The noinline boundaries keep both the ring storage and the queue object
// opaque to LTO; stack-local queues let Clang prove no other thread can see
// them and fold away the atomics and capacity checks.
template <typename T>
PF_NOINLINE_FUNC std::vector<T>
alloc_ring_storage(std::size_t count) {
  return std::vector<T>(count);
}

template <class Queue>
PF_NOINLINE_FUNC std::unique_ptr<Queue>
alloc_queue(ObjectStorage<typename Queue::storage_type> storage) {
  return std::make_unique<Queue>(storage);
}

struct Timed {
  std::uint64_t sink{0};
  double ns_per_op{0.0};
};

template <class LoopFn>
Timed
time_loop(LoopFn&& loop, std::size_t iterations) {
  (void) loop(iterations / warmup_divisor);

  benchpp::Timer timer{};
  std::uint64_t sink = 0;
  for (std::size_t run = 0; run < run_count; ++run) {
    timer.start();
    sink = loop(iterations);
    timer.stop();
    timer.recordAndReset();
  }

  const auto stats = benchpp::Stats<benchpp::TimeCount_t>::generate(timer.times());
  return {.sink = sink, .ns_per_op = stats.mean / static_cast<double>(iterations)};
}

[[nodiscard]] std::uint64_t
chunk_checksum(const std::array<std::byte, chunk_bytes>& data) PF_NOEXCEPT {
  std::uint64_t sum = 0;
  for (std::size_t i = 0; i < data.size(); i += sizeof(std::uint64_t)) {
    std::uint64_t word = 0;
    std::memcpy(&word, data.data() + i, sizeof(word));
    sum += word;
  }
  return sum;
}

template <class TryAdvance>
void
wait_for(TryAdvance&& try_advance) PF_NOEXCEPT {
  for (std::size_t spin = 0; spin < spin_before_yield; ++spin) {
    if (try_advance()) {
      return;
    }
  }
  while (!try_advance()) {
    std::this_thread::yield();
  }
}

template <class ProducerFn, class ConsumerFn>
std::uint64_t
run_spsc_threads(ProducerFn&& producer, ConsumerFn&& consumer) {
  std::atomic<bool> go{false};
  std::uint64_t consumed_sum = 0;
  const auto wait_for_go = [&] {
    while (!go.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
  };

  std::jthread producer_thread([&] {
    wait_for_go();
    producer();
  });
  go.store(true, std::memory_order_release);
  std::jthread consumer_thread([&] {
    wait_for_go();
    consumer(consumed_sum);
  });
  producer_thread.join();
  consumer_thread.join();
  return consumed_sum;
}

PF_NOINLINE_FUNC std::uint64_t
ma_rb_scalar(std::size_t iterations) {
  constexpr std::size_t item_size = sizeof(std::uint32_t);
  auto buf = alloc_ring_storage<std::uint32_t>(scalar_capacity);
  ma_rb rb{};
  if (ma_rb_init(buf.size() * item_size, buf.data(), nullptr, &rb) != MA_SUCCESS) {
    return 0;
  }

  std::uint64_t sink = 0;
  for (std::size_t i = 0; i < iterations; ++i) {
    const auto value = static_cast<std::uint32_t>(i);
    std::size_t write_size = item_size;
    void* write_ptr = nullptr;
    if (ma_rb_acquire_write(&rb, &write_size, &write_ptr) != MA_SUCCESS ||
        write_size != item_size) {
      return 0;
    }
    std::memcpy(write_ptr, &value, item_size);
    if (ma_rb_commit_write(&rb, write_size) != MA_SUCCESS) {
      return 0;
    }

    std::size_t read_size = item_size;
    void* read_ptr = nullptr;
    if (ma_rb_acquire_read(&rb, &read_size, &read_ptr) != MA_SUCCESS ||
        read_size != item_size) {
      return 0;
    }
    std::uint32_t value_out = 0;
    std::memcpy(&value_out, read_ptr, sizeof(value_out));
    if (ma_rb_commit_read(&rb, read_size) != MA_SUCCESS) {
      return 0;
    }
    sink += value_out;
  }

  ma_rb_uninit(&rb);
  return sink;
}

template <class Queue>
PF_NOINLINE_FUNC std::uint64_t
pf_ring_scalar(std::size_t iterations) {
  auto buf = alloc_ring_storage<std::uint32_t>(scalar_capacity);
  auto queue = alloc_queue<Queue>(ObjectStorage<std::uint32_t>{buf.data(), buf.size()});

  std::uint64_t sink = 0;
  for (std::size_t i = 0; i < iterations; ++i) {
    const auto value = static_cast<std::uint32_t>(i);
    if (!queue->try_emplace(value).has_value()) {
      return 0;
    }
    const auto value_out = queue->try_pop();
    if (!value_out.has_value()) {
      return 0;
    }
    sink += *value_out;
  }

  return sink;
}

PF_NOINLINE_FUNC std::uint64_t
ma_pcm_rb_chunk(std::size_t iterations) {
  constexpr std::size_t total_frames = chunk_bytes / bytes_per_frame;
  auto buf = alloc_ring_storage<PcmChunk>(chunk_capacity);
  ma_pcm_rb rb{};
  if (ma_pcm_rb_init(ma_format_f32,
                     2,
                     static_cast<ma_uint32>(chunk_capacity * total_frames),
                     buf.data(),
                     nullptr,
                     &rb) != MA_SUCCESS) {
    return 0;
  }

  alignas(cache_line_size) PcmChunk src{};
  alignas(cache_line_size) PcmChunk dst{};
  std::uint64_t sink = 0;
  for (std::size_t i = 0; i < iterations; ++i) {
    const auto fill = static_cast<int>(i & fill_mask);
    std::memset(src.data.data(), fill, src.data.size());

    std::size_t written_frames = 0;
    while (written_frames < total_frames) {
      ma_uint32 frames = static_cast<ma_uint32>(total_frames - written_frames);
      void* write_ptr = nullptr;
      if (ma_pcm_rb_acquire_write(&rb, &frames, &write_ptr) != MA_SUCCESS ||
          frames == 0) {
        return 0;
      }
      std::memcpy(write_ptr,
                  src.data.data() + written_frames * bytes_per_frame,
                  static_cast<std::size_t>(frames) * bytes_per_frame);
      if (ma_pcm_rb_commit_write(&rb, frames) != MA_SUCCESS) {
        return 0;
      }
      written_frames += frames;
    }

    std::size_t read_frames = 0;
    while (read_frames < total_frames) {
      ma_uint32 frames = static_cast<ma_uint32>(total_frames - read_frames);
      void* read_ptr = nullptr;
      if (ma_pcm_rb_acquire_read(&rb, &frames, &read_ptr) != MA_SUCCESS || frames == 0) {
        return 0;
      }
      std::memcpy(dst.data.data() + read_frames * bytes_per_frame,
                  read_ptr,
                  static_cast<std::size_t>(frames) * bytes_per_frame);
      if (ma_pcm_rb_commit_read(&rb, frames) != MA_SUCCESS) {
        return 0;
      }
      read_frames += frames;
    }

    sink += chunk_checksum(dst.data);
  }

  ma_pcm_rb_uninit(&rb);
  return sink;
}

template <class Queue>
PF_NOINLINE_FUNC std::uint64_t
pf_ring_chunk(std::size_t iterations) {
  auto buf = alloc_ring_storage<PcmChunk>(chunk_capacity);
  auto queue = alloc_queue<Queue>(ObjectStorage<PcmChunk>{buf.data(), buf.size()});

  alignas(cache_line_size) PcmChunk src{};
  std::uint64_t sink = 0;
  for (std::size_t i = 0; i < iterations; ++i) {
    const auto fill = static_cast<int>(i & fill_mask);
    std::memset(src.data.data(), fill, src.data.size());
    if (!queue->try_emplace(src).has_value()) {
      return 0;
    }
    const auto out = queue->try_pop();
    if (!out.has_value()) {
      return 0;
    }
    sink += chunk_checksum(out->data);
  }

  return sink;
}

PF_NOINLINE_FUNC std::uint64_t
ma_rb_spsc_threads(std::size_t items) {
  constexpr std::size_t item_size = sizeof(std::uint32_t);
  auto buf = alloc_ring_storage<std::uint32_t>(scalar_capacity);
  ma_rb rb{};
  if (ma_rb_init(buf.size() * item_size, buf.data(), nullptr, &rb) != MA_SUCCESS) {
    return 0;
  }

  const std::uint64_t result = run_spsc_threads(
      [&] {
        for (std::size_t i = 0; i < items; ++i) {
          const auto value = static_cast<std::uint32_t>(i + 1);
          wait_for([&] {
            std::size_t write_size = item_size;
            void* write_ptr = nullptr;
            if (ma_rb_acquire_write(&rb, &write_size, &write_ptr) != MA_SUCCESS ||
                write_size != item_size) {
              return false;
            }
            std::memcpy(write_ptr, &value, item_size);
            return ma_rb_commit_write(&rb, write_size) == MA_SUCCESS;
          });
        }
      },
      [&](std::uint64_t& sink) {
        for (std::size_t i = 0; i < items; ++i) {
          wait_for([&] {
            std::size_t read_size = item_size;
            void* read_ptr = nullptr;
            if (ma_rb_acquire_read(&rb, &read_size, &read_ptr) != MA_SUCCESS ||
                read_size != item_size) {
              return false;
            }
            std::uint32_t value = 0;
            std::memcpy(&value, read_ptr, sizeof(value));
            if (ma_rb_commit_read(&rb, read_size) != MA_SUCCESS) {
              return false;
            }
            sink += value;
            return true;
          });
        }
      });

  ma_rb_uninit(&rb);
  return result;
}

template <class Queue>
PF_NOINLINE_FUNC std::uint64_t
pf_ring_spsc_threads(std::size_t items) {
  auto buf = alloc_ring_storage<std::uint32_t>(scalar_capacity);
  auto queue = alloc_queue<Queue>(ObjectStorage<std::uint32_t>{buf.data(), buf.size()});

  const std::uint64_t result = run_spsc_threads(
      [&] {
        for (std::size_t i = 0; i < items; ++i) {
          const auto value = static_cast<std::uint32_t>(i + 1);
          wait_for([&] { return queue->try_emplace(value).has_value(); });
        }
      },
      [&](std::uint64_t& sink) {
        for (std::size_t i = 0; i < items; ++i) {
          wait_for([&] {
            const auto out = queue->try_pop();
            if (!out.has_value()) {
              return false;
            }
            sink += *out;
            return true;
          });
        }
      });

  return result;
}

[[nodiscard]] std::uint64_t
sum_to(std::uint64_t n) PF_NOEXCEPT {
  return n * (n + 1) / 2;
}

void
print_comparison(std::string_view label,
                 std::size_t iterations,
                 std::size_t bytes_per_op,
                 const Timed& ring_queue,
                 const Timed& spsc,
                 const Timed& miniaudio) {
  std::cout << "[ring_buffer] " << label << " iterations=" << iterations
            << " bytes_per_op=" << bytes_per_op
            << " ring_queue_ns=" << ring_queue.ns_per_op << " spsc_ns=" << spsc.ns_per_op
            << " ma_rb_ns=" << miniaudio.ns_per_op
            << " spsc_to_ma_rb=" << miniaudio.ns_per_op / spsc.ns_per_op
            << " ring_queue_to_ma_rb=" << miniaudio.ns_per_op / ring_queue.ns_per_op
            << " sinks=" << ring_queue.sink << '/' << spsc.sink << '/' << miniaudio.sink
            << '\n';
  if (bytes_per_op != 0) {
    const auto mib_per_s = [bytes_per_op](double ns) {
      return static_cast<double>(bytes_per_op) * nanoseconds_per_second /
             (ns * bytes_per_mib);
    };
    std::cout << "[ring_buffer] " << label
              << "_throughput ring_queue_mib_s=" << mib_per_s(ring_queue.ns_per_op)
              << " spsc_mib_s=" << mib_per_s(spsc.ns_per_op)
              << " ma_rb_mib_s=" << mib_per_s(miniaudio.ns_per_op) << '\n';
  }
}

} // namespace

// NOLINTNEXTLINE(misc-use-anonymous-namespace,bugprone-throwing-static-initialization,cert-err58-cpp)
TEST_CASE("miniaudio ring buffer vs pf ring queues", "[audio][ring_buffer][perf]") {
  std::cout << "[ring_buffer] sizeof ma_rb=" << sizeof(ma_rb)
            << " ma_pcm_rb=" << sizeof(ma_pcm_rb)
            << " spsc=" << sizeof(adapters::SPSCRingQueue<std::uint32_t>)
            << " ring_queue=" << sizeof(adapters::RingQueue<std::uint32_t>) << '\n';

  const Timed ma_scalar =
      time_loop([](std::size_t n) { return ma_rb_scalar(n); }, scalar_iterations);
  const Timed pf_scalar_ring = time_loop(
      [](std::size_t n) { return pf_ring_scalar<adapters::RingQueue<std::uint32_t>>(n); },
      scalar_iterations);
  const Timed pf_scalar_spsc = time_loop(
      [](std::size_t n) {
        return pf_ring_scalar<adapters::SPSCRingQueue<std::uint32_t>>(n);
      },
      scalar_iterations);
  const std::uint64_t expected_scalar = sum_to(scalar_iterations - 1);
  REQUIRE(ma_scalar.sink == expected_scalar);
  REQUIRE(pf_scalar_ring.sink == expected_scalar);
  REQUIRE(pf_scalar_spsc.sink == expected_scalar);
  print_comparison("scalar",
                   scalar_iterations,
                   sizeof(std::uint32_t),
                   pf_scalar_ring,
                   pf_scalar_spsc,
                   ma_scalar);

  std::uint64_t expected_chunk = 0;
  for (std::size_t i = 0; i < chunk_iterations; ++i) {
    expected_chunk +=
        static_cast<std::uint64_t>(i & fill_mask) * byte_broadcast * words_per_chunk;
  }
  const Timed ma_chunk =
      time_loop([](std::size_t n) { return ma_pcm_rb_chunk(n); }, chunk_iterations);
  const Timed pf_chunk_ring = time_loop(
      [](std::size_t n) { return pf_ring_chunk<adapters::RingQueue<PcmChunk>>(n); },
      chunk_iterations);
  const Timed pf_chunk_spsc = time_loop(
      [](std::size_t n) { return pf_ring_chunk<adapters::SPSCRingQueue<PcmChunk>>(n); },
      chunk_iterations);
  REQUIRE(ma_chunk.sink == expected_chunk);
  REQUIRE(pf_chunk_ring.sink == expected_chunk);
  REQUIRE(pf_chunk_spsc.sink == expected_chunk);
  print_comparison(
      "pcm_chunk", chunk_iterations, chunk_bytes, pf_chunk_ring, pf_chunk_spsc, ma_chunk);

  const Timed ma_threads = time_loop([](std::size_t n) { return ma_rb_spsc_threads(n); },
                                     thread_item_iterations);
  const Timed pf_threads = time_loop(
      [](std::size_t n) {
        return pf_ring_spsc_threads<adapters::SPSCRingQueue<std::uint32_t>>(n);
      },
      thread_item_iterations);
  const std::uint64_t expected_threaded = sum_to(thread_item_iterations);
  REQUIRE(ma_threads.sink == expected_threaded);
  REQUIRE(pf_threads.sink == expected_threaded);
  std::cout << "[ring_buffer] spsc_threads iterations=" << thread_item_iterations
            << " spsc_ns=" << pf_threads.ns_per_op << " ma_rb_ns=" << ma_threads.ns_per_op
            << " spsc_to_ma_rb=" << ma_threads.ns_per_op / pf_threads.ns_per_op
            << " sinks=" << pf_threads.sink << '/' << ma_threads.sink << '\n';
}

} // namespace pf::audio::perf
