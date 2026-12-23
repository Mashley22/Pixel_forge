module;

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:frame_pool;

import PixelForge.core;
import PixelForge.mem;

import :types;

namespace pf::audio {

/**
 *@brief Non-owning concurrent pool handing out fixed-size blocks of PcmFrames
 *
 * Each block holds frames_per_block frames of any format whose frame size fits
 * frame_bytes(); capacity() counts blocks.
 */
export class PcmFramePool {
public:
  using size_type = std::size_t;
  static constexpr size_type null_index = std::numeric_limits<size_type>::max();

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  struct Slot {
    using frame_type = PcmFrame<TFormat, TChannels>;
    frame_type* frames{nullptr};
    size_type index{null_index};

    [[nodiscard]] constexpr bool
    is_null() const PF_NOEXCEPT {
      return frames == nullptr;
    }
  };

  explicit PcmFramePool(PF_LIFETIMEBOUND Buffer storage,
                        size_type frames_per_block,
                        size_type frame_bytes) PF_NOEXCEPT
    : m_arena(make_params_(storage, frames_per_block, frame_bytes)),
      m_frames_per_block(frames_per_block),
      m_frame_bytes(frame_bytes) {}

  explicit PcmFramePool(PF_LIFETIMEBOUND Buffer storage,
                        size_type frames_per_block,
                        const PcmFormat& format) PF_NOEXCEPT
    : PcmFramePool(storage,
                   frames_per_block,
                   frame_size_in_bytes(format.type, format.channels)) {}

  template <typename T>
  explicit PcmFramePool(PF_LIFETIMEBOUND ObjectStorage<T> storage,
                        size_type frames_per_block,
                        size_type frame_bytes) PF_NOEXCEPT
    : PcmFramePool(Buffer{.data = pointer_cast<std::byte*>(storage.data),
                          .size = storage.size * sizeof(T)},
                   frames_per_block,
                   frame_bytes) {}

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  explicit PcmFramePool(
      PF_LIFETIMEBOUND ObjectStorage<PcmFrame<TFormat, TChannels>> storage,
      size_type frames_per_block) PF_NOEXCEPT
    : PcmFramePool(Buffer{.data = pointer_cast<std::byte*>(storage.data),
                          .size = storage.size *
                                  PcmFrame<TFormat, TChannels>::size_in_bytes},
                   frames_per_block,
                   PcmFrame<TFormat, TChannels>::size_in_bytes) {}

  PF_DELETE_COPY_CONSTRUCTOR(PcmFramePool);
  // NOLINTNEXTLINE(performance-noexcept-move-constructor)
  PcmFramePool(PcmFramePool&&) PF_NOEXCEPT = default;
  PcmFramePool&
  // NOLINTNEXTLINE(performance-noexcept-move-constructor)
  operator=(PcmFramePool&&) PF_NOEXCEPT = default;
  ~PcmFramePool() PF_NOEXCEPT = default;

  [[nodiscard]] size_type
  capacity() const PF_NOEXCEPT {
    return m_arena.block_capacity();
  }

  [[nodiscard]] size_type
  frames_per_block() const PF_NOEXCEPT {
    return m_frames_per_block;
  }

  [[nodiscard]] size_type
  frame_bytes() const PF_NOEXCEPT {
    return m_frame_bytes;
  }

  [[nodiscard]] size_type
  block_size() const PF_NOEXCEPT {
    return m_arena.block_size();
  }

  [[nodiscard]] Buffer
  storage() const PF_NOEXCEPT {
    return m_arena.storage();
  }

  [[nodiscard]] bool
  full(std::memory_order order = std::memory_order::acquire) const PF_NOEXCEPT {
    return m_arena.full(order);
  }

  [[nodiscard]] bool
  is_known_to(const Buffer& buffer) const PF_NOEXCEPT {
    return m_arena.is_known_to(buffer);
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] bool
  is_known_to(const PcmFrame<TFormat, TChannels>& frame) const PF_NOEXCEPT {
    return is_known_to(Buffer{.data = pointer_cast<std::byte*>(
                                  const_cast<PcmFrame<TFormat, TChannels>*>(&frame)),
                              .size = sizeof(PcmFrame<TFormat, TChannels>)});
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] PcmFrame<TFormat, TChannels>*
  resolve(size_type index) PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    PF_REQUIRE(sizeof(frame_type) <= m_frame_bytes);
    std::byte* const block = m_arena.resolve(index);
#if defined(__cpp_lib_start_lifetime_as) && __cpp_lib_start_lifetime_as >= 202207L
    return std::start_lifetime_as_array<frame_type>(block, m_frames_per_block);
#else
    return std::launder(pointer_cast<frame_type*>(block));
#endif
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] const PcmFrame<TFormat, TChannels>*
  resolve(size_type index) const PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    PF_REQUIRE(sizeof(frame_type) <= m_frame_bytes);
    return pointer_cast<const frame_type*>(m_arena.resolve(index));
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] PcmFrame<TFormat, TChannels>*
  resolve(const Slot<TFormat, TChannels>& slot) PF_NOEXCEPT {
    return resolve<TFormat, TChannels>(slot.index);
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] const PcmFrame<TFormat, TChannels>*
  resolve(const Slot<TFormat, TChannels>& slot) const PF_NOEXCEPT {
    return resolve<TFormat, TChannels>(slot.index);
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] std::span<PcmFrame<TFormat, TChannels>>
  frame_span(const Slot<TFormat, TChannels>& slot) PF_NOEXCEPT {
    PF_REQUIRE(!slot.is_null(), "cannot resolve a null frame slot");
    return std::span<PcmFrame<TFormat, TChannels>>(slot.frames, m_frames_per_block);
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] Slot<TFormat, TChannels>
  allocate() PF_NOEXCEPT {
    using slot_type = Slot<TFormat, TChannels>;
    PF_REQUIRE(sizeof(typename slot_type::frame_type) <= m_frame_bytes);
    const auto arena_slot = m_arena.allocate_slot();
    if (arena_slot.is_null()) {
      return slot_type{};
    }
    return slot_type{.frames = resolve<TFormat, TChannels>(arena_slot.block_idx),
                     .index = arena_slot.block_idx};
  }

  void
  deallocate(size_type index) PF_NOEXCEPT {
    m_arena.deallocate(index);
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  void
  deallocate(const Slot<TFormat, TChannels>& slot) PF_NOEXCEPT {
    PF_REQUIRE(!slot.is_null(), "cannot deallocate a null frame slot");
    deallocate(slot.index);
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  void
  deallocate(PcmFrame<TFormat, TChannels>* frames) PF_NOEXCEPT {
    if (frames == nullptr) {
      return;
    }
    PF_REQUIRE(is_known_to(*frames), "frame is not known to this pool");
    m_arena.deallocate(pointer_cast<std::byte*>(frames));
  }

private:
  static mem::ConcurrentPoolArena::CreateParams
  make_params_(Buffer storage,
               size_type frames_per_block,
               size_type frame_bytes) PF_NOEXCEPT {
    PF_REQUIRE(!storage.is_null(), "a null buffer cannot back a frame pool");
    PF_REQUIRE(frames_per_block > 0);
    PF_REQUIRE(frame_bytes > 0);
    constexpr size_type head_limit = size_type{1} << static_cast<size_type>(
                                         std::numeric_limits<size_type>::digits - 2);
    PF_REQUIRE(frame_bytes <= head_limit / frames_per_block);
    const size_type block_size = std::bit_ceil(frame_bytes * frames_per_block);
    PF_REQUIRE(block_size <= head_limit);
    const size_type alignment = std::max(alignof(std::max_align_t), alignof(size_type));
    const size_type stride =
        std::max(mem::align_up_checked(block_size, alignment), sizeof(size_type));
    const size_type count = std::bit_floor(storage.size / stride);
    PF_REQUIRE(count > 0, "storage too small for a single frame block");
    return mem::ConcurrentPoolArena::CreateParams{
        .buffer = Buffer{.data = storage.data, .size = count * stride},
        .block_size = block_size,
        .block_count = count,
        .alignment = alignment};
  }

  mem::ConcurrentPoolArena m_arena;
  size_type m_frames_per_block;
  size_type m_frame_bytes;
};

} // namespace pf::audio
