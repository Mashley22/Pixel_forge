#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <string_view>
#include <thread>
#include <type_traits>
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
//   - pcm_chunk: one 8192-byte f32 stereo block per round trip (1024 frames),
//     compared against inline-value ring queues and ring queues holding
//     pointers to fixed 4KiB blocks (non-copyable/non-movable block payloads)
//   - spsc_threads: contended two-thread SPSC streaming of 4-byte values
//
// All workloads copy the payload into the ring and back out so both sides move
// the same bytes. PF's inline chunk path returns std::optional<PcmChunk> by
// value, whereas miniaudio's acquire/commit and PF's block-pointer ring write
// directly through returned pointers (and can avoid the extra copies
// altogether for in-place PCM generation).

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
constexpr std::size_t block_bytes = 4096;
static_assert(chunk_bytes % block_bytes == 0);
constexpr std::size_t blocks_per_chunk = chunk_bytes / block_bytes;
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

// Non-copyable and non-movable so the ring queue can only hand off the 4KiB
// block by pointer; pop and queue moves never touch the block's bytes.
struct alignas(cache_line_size) AudioBlock {
  std::array<std::byte, block_bytes> data{};

  AudioBlock() = default;
  AudioBlock(const AudioBlock&) = delete;
  AudioBlock&
  operator=(const AudioBlock&) = delete;
  AudioBlock(AudioBlock&&) = delete;
  AudioBlock&
  operator=(AudioBlock&&) = delete;
  ~AudioBlock() = default;
};

static_assert(sizeof(AudioBlock) == block_bytes);
static_assert(!std::is_copy_constructible_v<AudioBlock>);
static_assert(!std::is_move_constructible_v<AudioBlock>);

// Caller-owned pool of fixed 4KiB blocks plus a ring queue of block pointers.
// The free list hands out block pointers to the producer and takes them back
// after the consumer has read the block.
template <class Queue>
class BlockPointerRing {
public:
  using block_type = AudioBlock;
  using pointer = block_type*;
  using storage_type = typename Queue::storage_type;

  explicit BlockPointerRing(std::size_t capacity)
    : m_blocks(std::make_unique<block_type[]>(capacity)),
      m_ring_slots(std::make_unique<storage_type[]>(capacity)),
      m_free_slots(std::make_unique<pointer[]>(capacity)),
      m_queue(std::make_unique<Queue>(ObjectStorage<storage_type>{
          static_cast<void*>(m_ring_slots.get()), capacity})) {
    for (std::size_t i = 0; i < capacity; ++i) {
      m_free_slots[i] = &m_blocks[i];
    }
    m_free_count = capacity;
  }

  [[nodiscard]] pointer
  acquire_free_block() PF_NOEXCEPT {
    return m_free_count == 0 ? nullptr : m_free_slots[--m_free_count];
  }

  [[nodiscard]] bool
  push_block(pointer block) PF_NOEXCEPT {
    if (!m_queue->try_push(block)) {
      release_block(block);
      return false;
    }
    return true;
  }

  [[nodiscard]] pointer
  pop_block() PF_NOEXCEPT {
    const auto out = m_queue->try_pop();
    return out.has_value() ? *out : nullptr;
  }

  void
  release_block(pointer block) PF_NOEXCEPT {
    m_free_slots[m_free_count++] = block;
  }

private:
  std::unique_ptr<block_type[]> m_blocks;
  std::unique_ptr<storage_type[]> m_ring_slots;
  std::unique_ptr<pointer[]> m_free_slots;
  std::unique_ptr<Queue> m_queue;
  std::size_t m_free_count{0};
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

template <class Queue>
PF_NOINLINE_FUNC std::unique_ptr<BlockPointerRing<Queue>>
alloc_block_ring(std::size_t capacity) {
  return std::make_unique<BlockPointerRing<Queue>>(capacity);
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
  auto queue = alloc_queue<Queue>(
      ObjectStorage<std::uint32_t>{.data = buf.data(), .size = buf.size()});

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
  auto queue =
      alloc_queue<Queue>(ObjectStorage<PcmChunk>{.data = buf.data(), .size = buf.size()});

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

template <class Queue>
PF_NOINLINE_FUNC std::uint64_t
pf_block_ring_chunk(std::size_t iterations) {
  auto ring = alloc_block_ring<Queue>(chunk_capacity * blocks_per_chunk);

  alignas(cache_line_size) PcmChunk src{};
  alignas(cache_line_size) PcmChunk dst{};
  std::uint64_t sink = 0;
  for (std::size_t i = 0; i < iterations; ++i) {
    const auto fill = static_cast<int>(i & fill_mask);
    std::memset(src.data.data(), fill, src.data.size());

    for (std::size_t b = 0; b < blocks_per_chunk; ++b) {
      auto* block = ring->acquire_free_block();
      if (block == nullptr) {
        return 0;
      }
      std::memcpy(block->data.data(), src.data.data() + b * block_bytes, block_bytes);
      if (!ring->push_block(block)) {
        return 0;
      }
    }

    for (std::size_t b = 0; b < blocks_per_chunk; ++b) {
      auto* block = ring->pop_block();
      if (block == nullptr) {
        return 0;
      }
      std::memcpy(dst.data.data() + b * block_bytes, block->data.data(), block_bytes);
      ring->release_block(block);
    }

    sink += chunk_checksum(dst.data);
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
  auto queue = alloc_queue<Queue>(
      ObjectStorage<std::uint32_t>{.data = buf.data(), .size = buf.size()});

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

struct NamedTimed {
  std::string_view name;
  Timed timed;
};

void
print_comparison(std::string_view label,
                 std::size_t iterations,
                 std::size_t bytes_per_op,
                 const Timed& ring_queue,
                 const Timed& spsc,
                 const Timed& miniaudio,
                 std::initializer_list<NamedTimed> extra = {}) {
  std::cout << "[ring_buffer] " << label << " iterations=" << iterations
            << " bytes_per_op=" << bytes_per_op
            << " ring_queue_ns=" << ring_queue.ns_per_op << " spsc_ns=" << spsc.ns_per_op
            << " ma_rb_ns=" << miniaudio.ns_per_op
            << " spsc_to_ma_rb=" << miniaudio.ns_per_op / spsc.ns_per_op
            << " ring_queue_to_ma_rb=" << miniaudio.ns_per_op / ring_queue.ns_per_op
            << " sinks=" << ring_queue.sink << '/' << spsc.sink << '/' << miniaudio.sink;
  for (const auto& [name, timed] : extra) {
    std::cout << ' ' << name << "_ns=" << timed.ns_per_op << ' ' << name
              << "_to_ma_rb=" << miniaudio.ns_per_op / timed.ns_per_op << ' ' << name
              << "_sink=" << timed.sink;
  }
  std::cout << '\n';
  if (bytes_per_op != 0) {
    const auto mib_per_s = [bytes_per_op](double ns) {
      return static_cast<double>(bytes_per_op) * nanoseconds_per_second /
             (ns * bytes_per_mib);
    };
    std::cout << "[ring_buffer] " << label
              << "_throughput ring_queue_mib_s=" << mib_per_s(ring_queue.ns_per_op)
              << " spsc_mib_s=" << mib_per_s(spsc.ns_per_op)
              << " ma_rb_mib_s=" << mib_per_s(miniaudio.ns_per_op);
    for (const auto& [name, timed] : extra) {
      std::cout << ' ' << name << "_mib_s=" << mib_per_s(timed.ns_per_op);
    }
    std::cout << '\n';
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
  const Timed pf_block_4k_ring = time_loop(
      [](std::size_t n) {
        return pf_block_ring_chunk<adapters::RingQueue<AudioBlock*>>(n);
      },
      chunk_iterations);
  const Timed pf_block_4k_spsc = time_loop(
      [](std::size_t n) {
        return pf_block_ring_chunk<adapters::SPSCRingQueue<AudioBlock*>>(n);
      },
      chunk_iterations);
  REQUIRE(ma_chunk.sink == expected_chunk);
  REQUIRE(pf_chunk_ring.sink == expected_chunk);
  REQUIRE(pf_chunk_spsc.sink == expected_chunk);
  REQUIRE(pf_block_4k_ring.sink == expected_chunk);
  REQUIRE(pf_block_4k_spsc.sink == expected_chunk);
  print_comparison("pcm_chunk",
                   chunk_iterations,
                   chunk_bytes,
                   pf_chunk_ring,
                   pf_chunk_spsc,
                   ma_chunk,
                   {{.name = "block_4k_ring", .timed = pf_block_4k_ring},
                    {.name = "block_4k_spsc", .timed = pf_block_4k_spsc}});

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
