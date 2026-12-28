module;

#include <array>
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
 * Both the descriptor and PCM frames live in each ring slot. The producer
 * fills a staging slot, stamps it with the epoch observed before writing, and
 * publishes it with try_push(); clear() bumps the epoch so in-flight writes
 * are discarded and their slots reclaimed by the consumer.
 *
 * Templated so atomic operations are instantiated in the consuming translation
 * unit, where TSAN can instrument them.
 */
template <typename = void>
class SPSCPcmChunkQueueImpl {
public:
  static constexpr std::size_t max_chunk_bytes = 8192;

private:
  struct ChunkSlot {
    PcmChunkDescriptor descriptor;
    std::uint64_t epoch{0};
    alignas(PF_CACHE_LINE_SIZE) std::array<std::byte, max_chunk_bytes> data{};
  };

  static_assert(std::is_trivially_copyable_v<ChunkSlot>);

public:
  static constexpr std::size_t alignment = alignof(ChunkSlot);

  template <typename TFrame>
  struct WritableChunk {
    std::span<TFrame> frames;
    std::uint64_t epoch;
  };

  [[nodiscard]] static constexpr BufferSpec
  buffer_spec(std::size_t capacity) {
    PF_REQUIRE(capacity > 1 && std::has_single_bit(capacity));
    PF_REQUIRE(capacity <= std::numeric_limits<std::size_t>::max() / sizeof(ChunkSlot));
    return {.size = capacity * sizeof(ChunkSlot), .alignment = alignment};
  }

  SPSCPcmChunkQueueImpl(Buffer storage,
                        std::size_t capacity,
                        std::size_t frames_per_chunk,
                        std::size_t frame_bytes) PF_NOEXCEPT
    : m_chunks({.data = storage.data, .size = checked_capacity(storage, capacity)}),
      m_frames_per_chunk(frames_per_chunk),
      m_frame_bytes(frame_bytes) {
    PF_REQUIRE(frames_per_chunk > 0);
    PF_REQUIRE(frame_bytes > 0);
    PF_REQUIRE(frames_per_chunk <= std::numeric_limits<std::size_t>::max() / frame_bytes);
    PF_REQUIRE(frames_per_chunk * frame_bytes <= max_chunk_bytes,
               "PCM chunk exceeds max_chunk_bytes");
  }

  ~SPSCPcmChunkQueueImpl() PF_NOEXCEPT = default;

  PF_DELETE_COPY_CONSTRUCTOR(SPSCPcmChunkQueueImpl);
  PF_DELETE_MOVE_CONSTRUCTOR(SPSCPcmChunkQueueImpl);

  [[nodiscard]] std::size_t
  capacity() const PF_NOEXCEPT {
    return m_chunks.capacity();
  }

  [[nodiscard]] std::size_t
  frames_per_chunk() const PF_NOEXCEPT {
    return m_frames_per_chunk;
  }

  [[nodiscard]] std::size_t
  frame_bytes() const PF_NOEXCEPT {
    return m_frame_bytes;
  }

  [[nodiscard]] std::uint64_t
  epoch() const PF_NOEXCEPT {
    return m_epoch.load(std::memory_order::acquire);
  }

  [[nodiscard]] std::size_t
  size() const PF_NOEXCEPT {
    return m_chunks.size();
  }

  [[nodiscard]] std::size_t
  remaining() const PF_NOEXCEPT {
    return m_chunks.remaining();
  }

  [[nodiscard]] bool
  empty() const PF_NOEXCEPT {
    return m_chunks.empty();
  }

  [[nodiscard]] bool
  full() const PF_NOEXCEPT {
    return m_chunks.full();
  }

  /**
   *@brief Producer-side claim of the staging slot for writing
   *
   * Returns std::nullopt when the ring is full. The caller must publish the
   * claimed chunk with try_push() before claiming another one.
   */
  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] std::optional<WritableChunk<PcmFrame<TFormat, TChannels>>>
  try_writable_chunk() PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    check_frame_type_<frame_type>();
    PF_REQUIRE(!m_writable_claimed,
               "previous writable chunk must be published before claiming another");
    if (m_chunks.full()) return std::nullopt;
    m_writable_claimed = true;
    m_writable_epoch = m_epoch.load(std::memory_order::acquire);
    return WritableChunk<frame_type>{
        .frames = staging_frames_<frame_type>(),
        .epoch = m_writable_epoch,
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
    PF_REQUIRE(m_writable_claimed, "no writable chunk claimed");
    PF_REQUIRE(descriptor.frame_count <= m_frames_per_chunk,
               "chunk descriptor exceeds frames_per_chunk");
    ChunkSlot slot = m_staging;
    slot.descriptor = descriptor;
    slot.epoch = m_writable_epoch;
    if (!m_chunks.try_push(slot)) return false;
    m_writable_claimed = false;
    return true;
  }

  /**
   *@brief Consumer-side peek at the next valid ready descriptor
   *
   * Drops slots from invalidated epochs. Returns false when no valid chunk is
   * ready; the slot remains consumer-owned until pop().
   */
  [[nodiscard]] bool
  try_front(PcmChunkDescriptor& descriptor) PF_NOEXCEPT {
    PF_REQUIRE(!m_front_claimed, "front chunk must be popped before peeking again");
    const std::uint64_t current = m_epoch.load(std::memory_order::acquire);
    for (;;) {
      if (m_chunks.empty()) return false;
      const ChunkSlot& slot = m_chunks.front();
      if (slot.epoch != current) {
        m_chunks.pop();
        continue;
      }
      descriptor = slot.descriptor;
      m_front_claimed = true;
      return true;
    }
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] std::span<const PcmFrame<TFormat, TChannels>>
  front_frames() const PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    check_frame_type_<frame_type>();
    PF_REQUIRE(m_front_claimed, "PCM chunk queue has no front chunk");
    return frames_of_<frame_type>(m_chunks.front());
  }

  /**
   *@brief Consumer-side release of the front chunk
   */
  void
  pop() PF_NOEXCEPT {
    PF_REQUIRE(m_front_claimed, "PCM chunk queue is empty");
    m_chunks.pop();
    m_front_claimed = false;
  }

  /**
   *@brief Consumer-side refill check; increments the generation when at or below @p
   * low_watermark
   *
   * Call after pop() or clear() so a producer waiting on refill_generation()
   * observes the freed space.
   */
  [[nodiscard]] bool
  needs_refill(std::size_t low_watermark) PF_NOEXCEPT {
    PF_REQUIRE(low_watermark < capacity());
    if (m_chunks.size() > low_watermark) return false;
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
    m_chunks.clear();
    m_front_claimed = false;
    m_refill_generation.fetch_add(1, std::memory_order::release);
  }

private:
  static constexpr std::size_t
  checked_capacity(Buffer storage, std::size_t capacity) {
    PF_REQUIRE(
        buffer_spec(capacity).is_satisfied_by(storage),
        "PCM chunk queue storage does not meet its size and alignment requirements");
    return capacity;
  }

  template <typename TFrame>
  void
  check_frame_type_() const PF_NOEXCEPT {
    PF_REQUIRE(TFrame::size_in_bytes == m_frame_bytes,
               "PCM frame size must match chunk frame bytes");
  }

  template <typename TFrame>
  [[nodiscard]] std::span<TFrame>
  staging_frames_() PF_NOEXCEPT {
    std::byte* const data = m_staging.data.data();
    PF_REQUIRE(is_aligned<TFrame>(data), "PCM chunk data must be aligned for frames");
    return {detail::frame_array<TFrame>(data, m_frames_per_chunk), m_frames_per_chunk};
  }

  template <typename TFrame>
  [[nodiscard]] std::span<const TFrame>
  frames_of_(const ChunkSlot& slot) const PF_NOEXCEPT {
    std::byte* const data = const_cast<std::byte*>(slot.data.data());
    PF_REQUIRE(is_aligned<TFrame>(data), "PCM chunk data must be aligned for frames");
    return {detail::frame_array<TFrame>(data, m_frames_per_chunk), m_frames_per_chunk};
  }

  PF_CACHE_LINE_ALIGN_VAR adapters::SPSCRingQueue<ChunkSlot> m_chunks;
  PF_CACHE_LINE_ALIGN_VAR std::atomic<std::uint64_t> m_epoch{0};
  PF_CACHE_LINE_ALIGN_VAR std::atomic<std::uint64_t> m_refill_generation{0};

  std::size_t m_frames_per_chunk;
  std::size_t m_frame_bytes;
  PF_CACHE_LINE_ALIGN_VAR ChunkSlot m_staging;
  std::uint64_t m_writable_epoch{0};
  bool m_writable_claimed{false};
  PF_CACHE_LINE_ALIGN_VAR bool m_front_claimed{false};
};

// NOLINTNEXTLINE(readability-identifier-naming)
using SPSCPcmChunkQueue = SPSCPcmChunkQueueImpl<>;

} // namespace pf::audio
