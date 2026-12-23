module;

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:frame_pool;

import PixelForge.core;
import PixelForge.mem;

import :types;

namespace pf::audio {

/**
 *@brief Non-owning concurrent pool handing out one PcmFrame per block
 *
 * capacity() counts frame slots; block_size() is the arena's power-of-two
 * block size rounded up from frame_size.
 */
export template <PcmFormat::Type TFormat, std::uint32_t TChannels>
class PcmFramePool {
public:
  using frame_type = PcmFrame<TFormat, TChannels>;
  using size_type = std::size_t;

  static constexpr size_type frame_size = frame_type::size_in_bytes;
  static constexpr size_type null_index = std::numeric_limits<size_type>::max();

  struct Slot {
    frame_type* frame{nullptr};
    size_type index{null_index};

    [[nodiscard]] constexpr bool
    is_null() const PF_NOEXCEPT {
      return frame == nullptr;
    }
  };

  explicit PcmFramePool(PF_LIFETIMEBOUND Buffer storage) PF_NOEXCEPT
    : m_arena(make_params_(storage)) {}

  explicit PcmFramePool(PF_LIFETIMEBOUND ObjectStorage<frame_type> storage) PF_NOEXCEPT
    : PcmFramePool(Buffer{.data = pointer_cast<std::byte*>(storage.data),
                          .size = storage.size * sizeof(frame_type)}) {}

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

  [[nodiscard]] bool
  is_known_to(const frame_type& frame) const PF_NOEXCEPT {
    return is_known_to(
        Buffer{.data = pointer_cast<std::byte*>(const_cast<frame_type*>(&frame)),
               .size = frame_size});
  }

  [[nodiscard]] frame_type*
  resolve(size_type index) PF_NOEXCEPT {
    return std::start_lifetime_as<frame_type>(m_arena.resolve(index));
  }

  [[nodiscard]] const frame_type*
  resolve(size_type index) const PF_NOEXCEPT {
    return pointer_cast<const frame_type*>(m_arena.resolve(index));
  }

  [[nodiscard]] frame_type*
  resolve(const Slot& slot) PF_NOEXCEPT {
    return resolve(slot.index);
  }

  [[nodiscard]] const frame_type*
  resolve(const Slot& slot) const PF_NOEXCEPT {
    return resolve(slot.index);
  }

  [[nodiscard]] Slot
  allocate() PF_NOEXCEPT {
    const auto arena_slot = m_arena.allocate_slot();
    if (arena_slot.is_null()) {
      return Slot{};
    }
    return Slot{.frame = resolve(arena_slot.block_idx), .index = arena_slot.block_idx};
  }

  void
  deallocate(const Slot& slot) PF_NOEXCEPT {
    PF_REQUIRE(!slot.is_null(), "cannot deallocate a null frame slot");
    deallocate(slot.index);
  }

  void
  deallocate(size_type index) PF_NOEXCEPT {
    m_arena.deallocate(index);
  }

  void
  deallocate(frame_type* frame) PF_NOEXCEPT {
    if (frame == nullptr) {
      return;
    }
    PF_REQUIRE(is_known_to(*frame), "frame is not known to this pool");
    m_arena.deallocate(pointer_cast<std::byte*>(frame));
  }

private:
  static constexpr size_type alignment =
      std::max(alignof(frame_type), alignof(size_type));

  static mem::ConcurrentPoolArena::CreateParams
  make_params_(Buffer storage) PF_NOEXCEPT {
    PF_REQUIRE(!storage.is_null(), "a null buffer cannot back a frame pool");
    PF_REQUIRE(frame_size <= (size_type{1} << static_cast<size_type>(
                                  std::numeric_limits<size_type>::digits - 2)),
               "frame size exceeds the arena's block size limit");
    const size_type block_size = std::bit_ceil(frame_size);
    const size_type stride = std::max({block_size, alignment, sizeof(size_type)});
    const size_type count = std::bit_floor(storage.size / stride);
    PF_REQUIRE(count > 0, "storage too small for a single frame block");
    return mem::ConcurrentPoolArena::CreateParams{
        .buffer = Buffer{.data = storage.data, .size = count * stride},
        .block_size = block_size,
        .block_count = count,
        .alignment = alignment};
  }

  mem::ConcurrentPoolArena m_arena;
};

} // namespace pf::audio
