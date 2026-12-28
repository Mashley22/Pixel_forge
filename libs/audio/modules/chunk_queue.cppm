module;

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:chunk_queue;

import PixelForge.core;
import PixelForge.containers;
import PixelForge.mem;

import :types;

export namespace pf::audio {

/**
 *@brief Immutable description of one published PCM frame chunk
 */
struct PcmChunkDescriptor {
  std::uint64_t source_frame{0};
  std::uint32_t frame_count{0};
  bool end_of_stream{false};

  bool
  operator==(const PcmChunkDescriptor&) const = default;
};

static_assert(std::is_trivially_copyable_v<PcmChunkDescriptor>);

/**
 *@brief Bounded SPSC ring of PCM frame chunks over caller-provided storage
 *
 * Ready descriptors and free chunk indices are stored in pf::adapters::SPSCRingQueue
 * rings; PCM frames live in cache-line-strided chunks of the same caller buffer.
 * Each published descriptor carries the epoch observed before its chunk was
 * claimed, so clear() can invalidate in-flight producer writes without waiting
 * on the producer.
 *
 * Templated so atomic operations are instantiated in the consuming translation
 * unit, where TSAN can instrument them.
 */
template <typename = void>
class SPSCPcmChunkQueueImpl {
private:
  struct ReadyChunk {
    PcmChunkDescriptor descriptor;
    std::uint32_t chunk_index{0};
    std::uint64_t epoch{0};
  };

  static_assert(std::is_trivially_copyable_v<ReadyChunk>);

  static constexpr std::uint32_t invalid_chunk =
      std::numeric_limits<std::uint32_t>::max();

public:
  static constexpr std::size_t alignment = PF_CACHE_LINE_SIZE;

  template <typename TFrame>
  struct WritableChunk {
    std::span<TFrame> frames;
    std::uint64_t epoch;
  };

  [[nodiscard]] static constexpr std::size_t
  chunk_stride(std::size_t frames_per_chunk, std::size_t frame_bytes) {
    PF_REQUIRE(frames_per_chunk > 0);
    PF_REQUIRE(frame_bytes > 0);
    PF_REQUIRE(frames_per_chunk <= std::numeric_limits<std::size_t>::max() / frame_bytes);
    const std::size_t bytes = frames_per_chunk * frame_bytes;
    PF_REQUIRE(bytes <= std::numeric_limits<std::size_t>::max() - (alignment - 1));
    return mem::align_up_checked(bytes, alignment);
  }

  [[nodiscard]] static constexpr BufferSpec
  buffer_spec(std::size_t capacity,
              std::size_t frames_per_chunk,
              std::size_t frame_bytes) {
    validate_capacity(capacity);
    const std::size_t stride = chunk_stride(frames_per_chunk, frame_bytes);
    PF_REQUIRE(capacity <= std::numeric_limits<std::size_t>::max() / stride);
    const std::size_t offset = chunk_offset(capacity);
    PF_REQUIRE(offset <= std::numeric_limits<std::size_t>::max() - capacity * stride);
    return {.size = offset + capacity * stride, .alignment = alignment};
  }

  SPSCPcmChunkQueueImpl(Buffer storage,
                        std::size_t capacity,
                        std::size_t frames_per_chunk,
                        std::size_t frame_bytes) PF_NOEXCEPT
    : m_ready({.data = storage.data, .size = capacity}),
      m_free(
          {.data = storage.data +
                   checked_free_offset(storage, capacity, frames_per_chunk, frame_bytes),
           .size = capacity}),
      m_chunks(storage.data +
               checked_chunk_offset(storage, capacity, frames_per_chunk, frame_bytes)),
      m_frames_per_chunk(frames_per_chunk),
      m_frame_bytes(frame_bytes),
      m_chunk_stride(chunk_stride(frames_per_chunk, frame_bytes)) {
    for (std::uint32_t i = 0; i < capacity; ++i) {
      m_free.push_unchecked(i);
    }
  }

  ~SPSCPcmChunkQueueImpl() PF_NOEXCEPT = default;

  PF_DELETE_COPY_CONSTRUCTOR(SPSCPcmChunkQueueImpl);
  PF_DELETE_MOVE_CONSTRUCTOR(SPSCPcmChunkQueueImpl);

  [[nodiscard]] std::size_t
  capacity() const PF_NOEXCEPT {
    return m_ready.capacity();
  }

  [[nodiscard]] std::size_t
  frames_per_chunk() const PF_NOEXCEPT {
    return m_frames_per_chunk;
  }

  [[nodiscard]] std::size_t
  frame_bytes() const PF_NOEXCEPT {
    return m_frame_bytes;
  }

  [[nodiscard]] std::size_t
  chunk_stride() const PF_NOEXCEPT {
    return m_chunk_stride;
  }

  [[nodiscard]] std::uint64_t
  epoch() const PF_NOEXCEPT {
    return m_epoch.load(std::memory_order::acquire);
  }

  [[nodiscard]] std::size_t
  size() const PF_NOEXCEPT {
    return m_ready.size();
  }

  [[nodiscard]] std::size_t
  remaining() const PF_NOEXCEPT {
    return m_ready.remaining();
  }

  [[nodiscard]] bool
  empty() const PF_NOEXCEPT {
    return m_ready.empty();
  }

  [[nodiscard]] bool
  full() const PF_NOEXCEPT {
    return m_ready.full();
  }

  [[nodiscard]] std::size_t
  free_count() const PF_NOEXCEPT {
    return m_free.size();
  }

  /**
   *@brief Producer-side claim of a free chunk for writing
   *
   * Returns std::nullopt when no chunk is free. The caller must publish the
   * claimed chunk with try_push() before claiming another one.
   */
  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] std::optional<WritableChunk<PcmFrame<TFormat, TChannels>>>
  try_writable_chunk() PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    check_frame_type_<frame_type>();
    PF_REQUIRE(m_held_chunk == invalid_chunk,
               "previous writable chunk must be published before claiming another");
    const auto index = m_free.try_pop();
    if (!index.has_value()) return std::nullopt;
    m_held_chunk = *index;
    m_held_epoch = m_epoch.load(std::memory_order::acquire);
    return WritableChunk<frame_type>{
        .frames = frames_at_<frame_type>(*index),
        .epoch = m_held_epoch,
    };
  }

  /**
   *@brief Producer-side publish of the chunk claimed by try_writable_chunk()
   *
   * The descriptor is stamped with the epoch observed when the chunk was
   * claimed, so a chunk written across clear() is discarded by the consumer.
   */
  [[nodiscard]] bool
  try_push(const PcmChunkDescriptor& descriptor) PF_NOEXCEPT {
    if (m_held_chunk == invalid_chunk) return false;
    PF_REQUIRE(descriptor.frame_count <= m_frames_per_chunk,
               "chunk descriptor exceeds frames_per_chunk");
    const ReadyChunk ready{
        .descriptor = descriptor, .chunk_index = m_held_chunk, .epoch = m_held_epoch};
    if (!m_ready.try_push(ready)) return false;
    m_held_chunk = invalid_chunk;
    return true;
  }

  /**
   *@brief Consumer-side peek at the next valid ready descriptor
   *
   * Discards chunks from invalidated epochs and returns their chunk indices to
   * the free ring. Returns false when no valid descriptor is ready; the chunk
   * remains consumer-owned until pop().
   */
  [[nodiscard]] bool
  try_front(PcmChunkDescriptor& descriptor) PF_NOEXCEPT {
    PF_REQUIRE(m_front_chunk == invalid_chunk,
               "front chunk must be popped before peeking again");
    const std::uint64_t current = m_epoch.load(std::memory_order::acquire);
    for (;;) {
      const auto popped = m_ready.try_pop();
      if (!popped.has_value()) return false;
      const ReadyChunk& ready = *popped;
      if (ready.epoch != current) {
        m_free.push_unchecked(ready.chunk_index);
        continue;
      }
      m_front_chunk = ready.chunk_index;
      descriptor = ready.descriptor;
      return true;
    }
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] std::span<const PcmFrame<TFormat, TChannels>>
  front_frames() const PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    check_frame_type_<frame_type>();
    PF_REQUIRE(m_front_chunk != invalid_chunk, "PCM chunk queue has no front chunk");
    return frames_at_<frame_type>(m_front_chunk);
  }

  /**
   *@brief Consumer-side release of the front chunk
   */
  void
  pop() PF_NOEXCEPT {
    PF_REQUIRE(m_front_chunk != invalid_chunk, "PCM chunk queue is empty");
    m_free.push_unchecked(m_front_chunk);
    m_front_chunk = invalid_chunk;
  }

  /**
   *@brief Consumer-side refill check; increments the generation when at or below @p
   * low_watermark
   *
   * Call after pop() or clear() so a producer waiting on refill_generation()
   * observes the freed chunks.
   */
  [[nodiscard]] bool
  needs_refill(std::size_t low_watermark) PF_NOEXCEPT {
    PF_REQUIRE(low_watermark < capacity());
    if (m_ready.size() > low_watermark) return false;
    m_refill_generation.fetch_add(1, std::memory_order::release);
    return true;
  }

  [[nodiscard]] std::uint64_t
  refill_generation() const PF_NOEXCEPT {
    return m_refill_generation.load(std::memory_order::acquire);
  }

  /**
   *@brief Consumer-side invalidation of all ready chunks and in-flight writes
   */
  void
  clear() PF_NOEXCEPT {
    m_epoch.fetch_add(1, std::memory_order::acq_rel);
    if (m_front_chunk != invalid_chunk) {
      m_free.push_unchecked(m_front_chunk);
      m_front_chunk = invalid_chunk;
    }
    for (;;) {
      const auto popped = m_ready.try_pop();
      if (!popped.has_value()) break;
      m_free.push_unchecked(popped->chunk_index);
    }
    m_refill_generation.fetch_add(1, std::memory_order::release);
  }

private:
  static constexpr std::size_t
  ready_offset(std::size_t capacity) PF_NOEXCEPT {
    return mem::align_up_checked(capacity * sizeof(ReadyChunk), alignment);
  }

  static constexpr std::size_t
  free_offset(std::size_t capacity) PF_NOEXCEPT {
    return ready_offset(capacity);
  }

  static constexpr std::size_t
  free_bytes(std::size_t capacity) PF_NOEXCEPT {
    return mem::align_up_checked(capacity * sizeof(std::uint32_t), alignment);
  }

  static constexpr std::size_t
  chunk_offset(std::size_t capacity) PF_NOEXCEPT {
    return free_offset(capacity) + free_bytes(capacity);
  }

  static constexpr std::size_t
  checked_free_offset(Buffer storage,
                      std::size_t capacity,
                      std::size_t frames_per_chunk,
                      std::size_t frame_bytes) {
    validate_storage(storage, capacity, frames_per_chunk, frame_bytes);
    return free_offset(capacity);
  }

  static constexpr std::size_t
  checked_chunk_offset(Buffer storage,
                       std::size_t capacity,
                       std::size_t frames_per_chunk,
                       std::size_t frame_bytes) {
    validate_storage(storage, capacity, frames_per_chunk, frame_bytes);
    return chunk_offset(capacity);
  }

  static constexpr void
  validate_storage(Buffer storage,
                   std::size_t capacity,
                   std::size_t frames_per_chunk,
                   std::size_t frame_bytes) {
    PF_REQUIRE(
        buffer_spec(capacity, frames_per_chunk, frame_bytes).is_satisfied_by(storage),
        "PCM chunk queue storage does not meet its size and alignment requirements");
  }

  static constexpr void
  validate_capacity(std::size_t capacity) PF_NOEXCEPT {
    PF_REQUIRE(capacity > 1 && std::has_single_bit(capacity));
    PF_REQUIRE(capacity <= std::numeric_limits<std::uint32_t>::max());
    constexpr std::size_t max = std::numeric_limits<std::size_t>::max();
    PF_REQUIRE(capacity <= (max - 2 * (alignment - 1)) /
                               (sizeof(ReadyChunk) + sizeof(std::uint32_t)));
  }

  template <typename TFrame>
  void
  check_frame_type_() const PF_NOEXCEPT {
    PF_REQUIRE(TFrame::size_in_bytes == m_frame_bytes,
               "PCM frame size must match chunk frame bytes");
  }

  template <typename TFrame>
  [[nodiscard]] std::span<TFrame>
  frames_at_(std::uint32_t index) const PF_NOEXCEPT {
    std::byte* const data = m_chunks + static_cast<std::size_t>(index) * m_chunk_stride;
    PF_REQUIRE(is_aligned<TFrame>(data), "PCM chunk data must be aligned for frames");
    return {detail::frame_array<TFrame>(data, m_frames_per_chunk), m_frames_per_chunk};
  }

  PF_CACHE_LINE_ALIGN_VAR adapters::SPSCRingQueue<ReadyChunk> m_ready;
  PF_CACHE_LINE_ALIGN_VAR adapters::SPSCRingQueue<std::uint32_t> m_free;
  PF_CACHE_LINE_ALIGN_VAR std::atomic<std::uint64_t> m_epoch{0};
  PF_CACHE_LINE_ALIGN_VAR std::atomic<std::uint64_t> m_refill_generation{0};

  std::byte* m_chunks;
  std::size_t m_frames_per_chunk;
  std::size_t m_frame_bytes;
  std::size_t m_chunk_stride;
  PF_CACHE_LINE_ALIGN_VAR std::uint32_t m_held_chunk{invalid_chunk};
  std::uint64_t m_held_epoch{0};
  PF_CACHE_LINE_ALIGN_VAR std::uint32_t m_front_chunk{invalid_chunk};
};

// NOLINTNEXTLINE(readability-identifier-naming)
using SPSCPcmChunkQueue = SPSCPcmChunkQueueImpl<>;

} // namespace pf::audio
