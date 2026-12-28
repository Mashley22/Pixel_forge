module;

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:chunk_queue;

import PixelForge.core;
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
 * Producer exclusively owns the chunk returned by writable_chunk() until
 * try_push() publishes it with the matching epoch. Consumer exclusively owns
 * the chunk at front_frames() until pop() releases it.
 *
 * clear() bumps the epoch and drops all ready chunks, so a producer holding a
 * writable_chunk() from an earlier epoch cannot publish stale frames.
 *
 * Templated so atomic operations are instantiated in the consuming translation
 * unit, where TSAN can instrument them.
 */
template <typename = void>
class SPSCPcmChunkQueueImpl {
public:
  static constexpr std::size_t alignment = PF_CACHE_LINE_SIZE;

  template <typename TFrame>
  struct WritableChunk {
    std::span<TFrame> frames;
    std::uint32_t epoch;
  };

  [[nodiscard]] static constexpr std::size_t
  descriptor_offset(std::size_t frames_per_chunk, std::size_t frame_bytes) {
    PF_REQUIRE(frames_per_chunk > 0);
    PF_REQUIRE(frame_bytes > 0);
    PF_REQUIRE(frames_per_chunk <= std::numeric_limits<std::size_t>::max() / frame_bytes);
    return mem::align_up_checked(frames_per_chunk * frame_bytes,
                                 alignof(PcmChunkDescriptor));
  }

  [[nodiscard]] static constexpr std::size_t
  slot_stride(std::size_t frames_per_chunk, std::size_t frame_bytes) {
    const std::size_t offset = descriptor_offset(frames_per_chunk, frame_bytes);
    if (offset > std::numeric_limits<std::size_t>::max() - sizeof(PcmChunkDescriptor)) {
      PF_REQUIRE(false, "PCM chunk slot size overflow");
    }
    return mem::align_up_checked(offset + sizeof(PcmChunkDescriptor), alignment);
  }

  [[nodiscard]] static constexpr BufferSpec
  buffer_spec(std::size_t capacity,
              std::size_t frames_per_chunk,
              std::size_t frame_bytes) {
    PF_REQUIRE(capacity > 0 && std::has_single_bit(capacity));
    PF_REQUIRE(capacity <= std::uint32_t{1} << 31);
    const std::size_t stride = slot_stride(frames_per_chunk, frame_bytes);
    PF_REQUIRE(capacity <= std::numeric_limits<std::size_t>::max() / stride);
    return {.size = capacity * stride, .alignment = alignment};
  }

  SPSCPcmChunkQueueImpl(Buffer storage,
                        std::size_t capacity,
                        std::size_t frames_per_chunk,
                        std::size_t frame_bytes) PF_NOEXCEPT
    : m_data(storage.data),
      m_mask(static_cast<std::uint32_t>(capacity - 1)),
      m_frames_per_chunk(frames_per_chunk),
      m_frame_bytes(frame_bytes),
      m_slot_stride(slot_stride(frames_per_chunk, frame_bytes)),
      m_descriptor_offset(descriptor_offset(frames_per_chunk, frame_bytes)) {
    PF_REQUIRE(capacity > 0 && std::has_single_bit(capacity));
    PF_REQUIRE(
        buffer_spec(capacity, frames_per_chunk, frame_bytes).is_satisfied_by(storage),
        "PCM chunk queue storage does not meet its size and alignment requirements");
    for (std::size_t i = 0; i < capacity; ++i) {
      std::memset(descriptor_at_(i), 0, sizeof(PcmChunkDescriptor));
    }
  }

  ~SPSCPcmChunkQueueImpl() PF_NOEXCEPT = default;

  PF_DELETE_COPY_CONSTRUCTOR(SPSCPcmChunkQueueImpl);
  PF_DELETE_MOVE_CONSTRUCTOR(SPSCPcmChunkQueueImpl);

  [[nodiscard]] std::size_t
  capacity() const PF_NOEXCEPT {
    return static_cast<std::size_t>(m_mask) + 1;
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
  slot_stride() const PF_NOEXCEPT {
    return m_slot_stride;
  }

  [[nodiscard]] std::uint32_t
  epoch() const PF_NOEXCEPT {
    return epoch_of(m_tail.load(std::memory_order::acquire));
  }

  [[nodiscard]] std::size_t
  size() const PF_NOEXCEPT {
    return static_cast<std::size_t>(counter_of(m_tail.load(std::memory_order::acquire)) -
                                    m_head.load(std::memory_order::acquire));
  }

  [[nodiscard]] std::size_t
  remaining() const PF_NOEXCEPT {
    return capacity() - size();
  }

  [[nodiscard]] bool
  empty() const PF_NOEXCEPT {
    return size() == 0;
  }

  [[nodiscard]] bool
  full() const PF_NOEXCEPT {
    return remaining() == 0;
  }

  /**
   *@brief Producer-side writable frames and epoch for the next chunk to publish
   *
   * Only call while not full. Pass the returned epoch to try_push(); if the
   * consumer calls clear() meanwhile, try_push() rejects the stale chunk.
   */
  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] WritableChunk<PcmFrame<TFormat, TChannels>>
  writable_chunk() PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    check_frame_type_<frame_type>();
    PF_REQUIRE(!full(), "PCM chunk queue is full");
    const std::uint64_t tail = m_tail.load(std::memory_order::acquire);
    return {
        .frames = frames_at_<frame_type>(slot_index_(counter_of(tail))),
        .epoch = epoch_of(tail),
    };
  }

  /**
   *@brief Producer-side publish of the chunk returned by writable_chunk()
   *
   * Returns false when @p epoch was invalidated by clear() or the queue is full.
   */
  [[nodiscard]] bool
  try_push(const PcmChunkDescriptor& descriptor, std::uint32_t epoch) PF_NOEXCEPT {
    if (descriptor.frame_count > m_frames_per_chunk) return false;
    std::uint64_t tail = m_tail.load(std::memory_order::acquire);
    for (;;) {
      if (epoch_of(tail) != epoch) return false;
      const std::uint32_t index = counter_of(tail);
      if (index - m_head.load(std::memory_order::acquire) > m_mask) return false;
      std::memcpy(descriptor_at_(slot_index_(index)), &descriptor, sizeof(descriptor));
      const std::uint64_t desired =
          (tail & ~std::uint64_t{0xFFFFFFFF}) | static_cast<std::uint32_t>(index + 1U);
      if (m_tail.compare_exchange_weak(
              tail, desired, std::memory_order::acq_rel, std::memory_order::acquire)) {
        return true;
      }
    }
  }

  /**
   *@brief Consumer-side peek at the next ready descriptor
   *
   * Returns false when empty; the chunk remains consumer-owned until pop().
   */
  [[nodiscard]] bool
  try_front(PcmChunkDescriptor& descriptor) const PF_NOEXCEPT {
    const std::uint32_t head = m_head.load(std::memory_order::relaxed);
    if (counter_of(m_tail.load(std::memory_order::acquire)) == head) return false;
    std::memcpy(&descriptor, descriptor_at_(slot_index_(head)), sizeof(descriptor));
    return true;
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] std::span<const PcmFrame<TFormat, TChannels>>
  front_frames() const PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    check_frame_type_<frame_type>();
    PF_REQUIRE(!empty(), "PCM chunk queue is empty");
    return frames_at_<frame_type>(slot_index_(m_head.load(std::memory_order::relaxed)));
  }

  /**
   *@brief Consumer-side release of the front chunk
   */
  void
  pop() PF_NOEXCEPT {
    const std::uint32_t head = m_head.load(std::memory_order::relaxed);
    PF_REQUIRE(counter_of(m_tail.load(std::memory_order::acquire)) != head,
               "PCM chunk queue is empty");
    m_head.store(static_cast<std::uint32_t>(head + 1U), std::memory_order::release);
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
    if (size() > low_watermark) return false;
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
    m_tail.fetch_add(std::uint64_t{1} << epoch_shift, std::memory_order::acq_rel);
    m_head.store(counter_of(m_tail.load(std::memory_order::acquire)),
                 std::memory_order::release);
    m_refill_generation.fetch_add(1, std::memory_order::release);
  }

private:
  static constexpr unsigned epoch_shift = 32;

  [[nodiscard]] static constexpr std::uint32_t
  epoch_of(std::uint64_t tail) PF_NOEXCEPT {
    return static_cast<std::uint32_t>(tail >> epoch_shift);
  }

  [[nodiscard]] static constexpr std::uint32_t
  counter_of(std::uint64_t tail) PF_NOEXCEPT {
    return static_cast<std::uint32_t>(tail);
  }

  template <typename TFrame>
  void
  check_frame_type_() const PF_NOEXCEPT {
    PF_REQUIRE(TFrame::size_in_bytes == m_frame_bytes,
               "PCM frame size must match chunk frame bytes");
  }

  [[nodiscard]] std::size_t
  slot_index_(std::uint32_t index) const PF_NOEXCEPT {
    return static_cast<std::size_t>(index & m_mask);
  }

  [[nodiscard]] std::byte*
  slot_at_(std::size_t index) const PF_NOEXCEPT {
    return m_data + index * m_slot_stride;
  }

  [[nodiscard]] std::byte*
  descriptor_at_(std::size_t index) const PF_NOEXCEPT {
    return slot_at_(index) + m_descriptor_offset;
  }

  template <typename TFrame>
  [[nodiscard]] std::span<TFrame>
  frames_at_(std::size_t index) const PF_NOEXCEPT {
    std::byte* const data = slot_at_(index);
    PF_REQUIRE(is_aligned<TFrame>(data), "PCM chunk data must be aligned for frames");
    return {detail::frame_array<TFrame>(data, m_frames_per_chunk), m_frames_per_chunk};
  }

  std::byte* m_data;
  std::uint32_t m_mask;
  std::size_t m_frames_per_chunk;
  std::size_t m_frame_bytes;
  std::size_t m_slot_stride;
  std::size_t m_descriptor_offset;
  PF_CACHE_LINE_ALIGN_VAR std::atomic<std::uint32_t> m_head{0};
  PF_CACHE_LINE_ALIGN_VAR std::atomic<std::uint64_t> m_tail{0};
  PF_CACHE_LINE_ALIGN_VAR std::atomic<std::uint64_t> m_refill_generation{0};
};

// NOLINTNEXTLINE(readability-identifier-naming)
using SPSCPcmChunkQueue = SPSCPcmChunkQueueImpl<>;

} // namespace pf::audio
