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
  std::uint64_t epoch{0};

  bool
  operator==(const PcmChunkDescriptor&) const = default;
};

static_assert(std::is_trivially_copyable_v<PcmChunkDescriptor>);

/**
 *@brief Bounded SPSC ring of PCM frame chunks over caller-provided storage
 *
 * Both the descriptor and PCM frames live in each ring slot. The producer
 * obtains a stamped slot via make_slot(), decodes into frame_span(), and
 * publishes it with try_push(); clear() bumps the epoch so in-flight writes
 * from before invalidation are discarded by try_pop().
 *
 * Templated so atomic operations are instantiated in the consuming translation
 * unit, where TSAN can instrument them.
 */
template <typename = void>
class SPSCPcmChunkQueueImpl {
public:
  static constexpr std::size_t max_chunk_bytes = 8192;

  struct ChunkSlot {
    PcmChunkDescriptor descriptor;
    std::uint32_t frame_bytes{0};
    alignas(PF_CACHE_LINE_SIZE) std::array<std::byte, max_chunk_bytes> data{};

    template <PcmFormat::Type TFormat, std::uint32_t TChannels>
    [[nodiscard]] std::span<PcmFrame<TFormat, TChannels>>
    frame_span(std::size_t frame_count) PF_NOEXCEPT {
      using frame_type = PcmFrame<TFormat, TChannels>;
      check_frame_type_<frame_type>();
      check_bounds_<frame_type>(frame_count);
      std::byte* const bytes = data.data();
      PF_REQUIRE(is_aligned<frame_type>(bytes),
                 "PCM chunk data must be aligned for frames");
      return {detail::frame_array<frame_type>(bytes, frame_count), frame_count};
    }

    template <PcmFormat::Type TFormat, std::uint32_t TChannels>
    [[nodiscard]] std::span<const PcmFrame<TFormat, TChannels>>
    frame_span(std::size_t frame_count) const PF_NOEXCEPT {
      using frame_type = PcmFrame<TFormat, TChannels>;
      check_frame_type_<frame_type>();
      check_bounds_<frame_type>(frame_count);
      const std::byte* const bytes = data.data();
      PF_REQUIRE(pointer_cast<std::uintptr_t>(bytes) % alignof(frame_type) == 0,
                 "PCM chunk data must be aligned for frames");
      return {detail::frame_array<frame_type>(bytes, frame_count), frame_count};
    }

  private:
    template <typename TFrame>
    void
    check_frame_type_() const PF_NOEXCEPT {
      PF_REQUIRE(frame_bytes == 0 || TFrame::size_in_bytes == frame_bytes,
                 "PCM frame size must match chunk frame bytes");
    }

    template <typename TFrame>
    void
    check_bounds_(std::size_t frame_count) const PF_NOEXCEPT {
      PF_REQUIRE(frame_count <= descriptor.frame_count,
                 "frame count exceeds descriptor frame count");
      PF_REQUIRE(frame_count <= max_chunk_bytes / TFrame::size_in_bytes,
                 "frame count exceeds chunk capacity");
    }
  };

  static_assert(std::is_trivially_copyable_v<ChunkSlot>);
  static constexpr std::size_t alignment = alignof(ChunkSlot);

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
   *@brief Producer-side slot stamped with the current epoch and frame size
   */
  [[nodiscard]] ChunkSlot
  make_slot() const PF_NOEXCEPT {
    ChunkSlot slot{};
    slot.frame_bytes = static_cast<std::uint32_t>(m_frame_bytes);
    slot.descriptor.epoch = m_epoch.load(std::memory_order::acquire);
    return slot;
  }

  /**
   *@brief Producer-side publish of a filled chunk slot
   *
   * A slot stamped with an epoch invalidated by clear() is discarded by
   * try_pop().
   */
  [[nodiscard]] bool
  try_push(const ChunkSlot& slot) PF_NOEXCEPT {
    PF_REQUIRE(slot.frame_bytes == m_frame_bytes, "chunk frame bytes mismatch");
    PF_REQUIRE(slot.descriptor.frame_count <= m_frames_per_chunk,
               "chunk descriptor exceeds frames_per_chunk");
    return m_chunks.try_push(slot);
  }

  /**
   *@brief Consumer-side take of the next valid chunk slot
   *
   * Discards slots from invalidated epochs; returns std::nullopt when no valid
   * chunk is ready.
   */
  [[nodiscard]] std::optional<ChunkSlot>
  try_pop() PF_NOEXCEPT {
    const std::uint64_t current = m_epoch.load(std::memory_order::acquire);
    while (!m_chunks.empty()) {
      if (m_chunks.front().descriptor.epoch == current) {
        return std::optional<ChunkSlot>{m_chunks.pop()};
      }
      (void) m_chunks.pop();
    }
    return std::nullopt;
  }

  /**
   *@brief Consumer-side refill check; increments the generation when at or below @p
   * low_watermark
   *
   * Call after try_pop() or clear() so a producer waiting on
   * refill_generation() observes the freed space.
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

  PF_CACHE_LINE_ALIGN_VAR adapters::SPSCRingQueue<ChunkSlot> m_chunks;
  PF_CACHE_LINE_ALIGN_VAR std::atomic<std::uint64_t> m_epoch{0};
  PF_CACHE_LINE_ALIGN_VAR std::atomic<std::uint64_t> m_refill_generation{0};
  std::size_t m_frames_per_chunk;
  std::size_t m_frame_bytes;
};

// NOLINTNEXTLINE(readability-identifier-naming)
using SPSCPcmChunkQueue = SPSCPcmChunkQueueImpl<>;

} // namespace pf::audio
