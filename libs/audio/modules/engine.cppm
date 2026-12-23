module;

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:engine;

import PixelForge.core;

import :types;
import :commands;

namespace pf::audio {

/**
 *@brief Per-slot generation and audio-thread playback marker
 *
 * Registration is tracked by VoicePool's free list; Ticket only bumps the
 * generation on registration and tracks whether the audio thread owns the slot.
 */
PF_TEST_EXPORT
class Ticket {
public:
  /**
   *@brief True while the audio thread owns the slot
   */
  [[nodiscard]] bool
  is_playing() const PF_NOEXCEPT {
    return is_playing_val(m_ticket.load(std::memory_order::acquire));
  }

  /**
   *@brief Bump the generation for a new registration; requires the slot is not playing
   */
  std::optional<std::uint32_t>
  try_acquire() PF_NOEXCEPT {
    std::size_t ticket = m_ticket.load(std::memory_order::acquire);
    PF_REQUIRE(!is_playing_val(ticket));
    std::size_t old_generation = generation_of(ticket);
    std::uint32_t new_generation =
        next_generation(static_cast<std::uint32_t>(old_generation));

    if (m_ticket.compare_exchange_strong(
            old_generation, new_generation, std::memory_order::acq_rel)) {
      return new_generation;
    }
    return std::nullopt;
  }

  /**
   *@brief Bump the generation on release if not playing and generation matches
   */
  [[nodiscard]] bool
  release(std::uint32_t expected_generation) PF_NOEXCEPT {
    std::uint64_t expected = expected_generation;
    return m_ticket.compare_exchange_strong(
        expected, next_generation(expected_generation), std::memory_order::acq_rel);
  }

  // Only to be called by the audio thread
  void
  mark_as_stopped_playing() PF_NOEXCEPT {
    const std::uint64_t ticket = m_ticket.load(std::memory_order::acquire);
    m_ticket.store(make_not_playing_val(ticket), std::memory_order::release);
  }

  [[nodiscard]] std::uint32_t
  generation() const PF_NOEXCEPT {
    return generation_of(m_ticket.load(std::memory_order::acquire));
  }

private:
  static constexpr std::uint64_t playing_bit = std::uint64_t{1} << 63;

  [[nodiscard]] static constexpr bool
  is_playing_val(std::uint64_t ticket) PF_NOEXCEPT {
    return (ticket & playing_bit) != 0;
  }

  [[nodiscard]] static constexpr std::uint64_t
  make_not_playing_val(std::uint64_t ticket) PF_NOEXCEPT {
    return ~playing_bit & ticket;
  }

  [[nodiscard]] static constexpr std::uint32_t
  generation_of(std::uint64_t ticket) PF_NOEXCEPT {
    return static_cast<std::uint32_t>(ticket);
  }

  [[nodiscard]] static constexpr std::uint32_t
  next_generation(std::uint32_t generation) PF_NOEXCEPT {
    return generation == std::numeric_limits<std::uint32_t>::max() ? 1 : generation + 1;
  }

  std::atomic<std::uint64_t> m_ticket{0};
};

PF_TEST_EXPORT
struct alignas(PF_CACHE_LINE_SIZE) VoiceSlot {
  Ticket ticket{};
  std::uint32_t next{0};
  std::uint32_t slot{0};
  Voice voice{};
};

static_assert(sizeof(VoiceSlot) <= PF_CACHE_LINE_SIZE);

[[nodiscard]] constexpr bool
is_last(const VoiceSlot& voice) {
  return voice.next == std::numeric_limits<decltype(voice.next)>::max();
}

/**
 *@brief SoundId is out of bounds or its generation no longer matches the slot
 */
PF_TEST_EXPORT
class InvalidSoundIdError : public pf::Exception {
public:
  InvalidSoundIdError() PF_NOEXCEPT
    : pf::Exception("SoundId does not match a live voice slot") {}
};

/**
 *@brief Mutable voice access was requested while the audio thread owns the slot
 */
PF_TEST_EXPORT
class VoicePlayingError : public pf::Exception {
public:
  VoicePlayingError() PF_NOEXCEPT
    : pf::Exception("Cannot mutably access a playing voice") {}
};

PF_TEST_EXPORT
class VoicePool {
public:
  explicit VoicePool(PF_LIFETIMEBOUND ObjectStorage<VoiceSlot> storage) PF_NOEXCEPT
    : m_pool(static_cast<VoiceSlot*>(storage.data)),
      m_size(storage.size) {
    PF_REQUIRE(std::has_single_bit(storage.size) && storage.size <= invalid_slot);
    for (std::size_t i = 0; i < m_size; i++) {
      std::construct_at(&m_pool[i]);
      m_pool[i].next = static_cast<std::uint32_t>(i + 1);
    }
    m_pool[m_size - 1].next = invalid_slot;
  }

  VoicePool(PF_LIFETIMEBOUND Buffer buffer, std::size_t size) PF_NOEXCEPT
    : VoicePool(buffer.as_objects_unchecked<VoiceSlot>(size)) {}

  PF_DELETE_COPY_CONSTRUCTOR(VoicePool);
  PF_DELETE_MOVE_CONSTRUCTOR(VoicePool);

  ~VoicePool() PF_NOEXCEPT {
    for (std::size_t i = 0; i < m_size; i++) {
      PF_REQUIRE(!m_pool[i].ticket.is_playing());
      std::destroy_at(&m_pool[i]);
    }
  }

  [[nodiscard]] std::optional<SoundId>
  acquire() PF_NOEXCEPT {
    std::uint64_t head = m_free_head.load(std::memory_order::acquire);

    for (;;) {
      const std::uint32_t index = index_of(head);
      if (index == invalid_slot) return std::nullopt;

      const std::uint32_t next =
          std::atomic_ref(m_pool[index].next).load(std::memory_order::acquire);
      const std::uint64_t desired = pack(next, next_tag(tag_of(head)));

      if (m_free_head.compare_exchange_weak(head, desired, std::memory_order::acq_rel)) {
        const auto generation = m_pool[index].ticket.try_acquire();
        if (!generation.has_value()) {
          head = m_free_head.load(std::memory_order::acquire);
          continue;
        }
        return SoundId{.slot = index, .generation = *generation};
      }
    }
  }

  /**
   *@brief Return a slot to the control-side free list, invalidating stale handles
   *
   * Fails without pushing the slot if it is playing or @p id.generation is stale.
   */
  [[nodiscard]] bool
  release(const SoundId& id) PF_NOEXCEPT {
    PF_REQUIRE(id.slot < m_size);
    if (!m_pool[id.slot].ticket.release(id.generation)) return false;

    push_free_(id.slot);
    return true;
  }

  /**
   *@brief Read-only voice properties for the audio thread while ticket.is_playing()
   *
   * The reference must not be used after playback stops or the generation changes.
   */
  [[nodiscard]] const Voice&
  voice(const SoundId& id) const {
    if (id.slot >= m_size || m_pool[id.slot].ticket.generation() != id.generation) {
      throw InvalidSoundIdError();
    }
    return m_pool[id.slot].voice;
  }

  /**
   *@brief Mutable voice properties for the control thread while !ticket.is_playing()
   *
   * The reference must not be retained once playback starts or the slot is released.
   */
  [[nodiscard]] Voice&
  mutable_voice(const SoundId& id) {
    if (id.slot >= m_size || m_pool[id.slot].ticket.generation() != id.generation) {
      throw InvalidSoundIdError();
    }
    if (m_pool[id.slot].ticket.is_playing()) {
      throw VoicePlayingError();
    }
    return m_pool[id.slot].voice;
  }

private:
  static constexpr std::uint32_t invalid_slot = std::numeric_limits<std::uint32_t>::max();
  static constexpr unsigned tag_shift = std::numeric_limits<std::uint32_t>::digits;

  [[nodiscard]] static constexpr std::uint64_t
  pack(std::uint32_t index, std::uint32_t tag) PF_NOEXCEPT {
    return (static_cast<std::uint64_t>(tag) << tag_shift) | index;
  }

  [[nodiscard]] static constexpr std::uint32_t
  index_of(std::uint64_t head) PF_NOEXCEPT {
    return static_cast<std::uint32_t>(head);
  }

  [[nodiscard]] static constexpr std::uint32_t
  tag_of(std::uint64_t head) PF_NOEXCEPT {
    return static_cast<std::uint32_t>(head >> tag_shift);
  }

  [[nodiscard]] static constexpr std::uint32_t
  next_tag(std::uint32_t tag) PF_NOEXCEPT {
    return static_cast<std::uint32_t>(tag + 1U);
  }

  void
  push_free_(std::uint32_t index) PF_NOEXCEPT {
    std::uint64_t head = m_free_head.load(std::memory_order::acquire);
    for (;;) {
      std::atomic_ref(m_pool[index].next)
          .store(index_of(head), std::memory_order::relaxed);
      const std::uint64_t desired = pack(index, next_tag(tag_of(head)));
      if (m_free_head.compare_exchange_weak(
              head, desired, std::memory_order::release, std::memory_order::acquire)) {
        return;
      }
    }
  }

  VoiceSlot* m_pool;
  std::size_t m_size;
  std::atomic<std::uint64_t> m_free_head{0};
};

}
