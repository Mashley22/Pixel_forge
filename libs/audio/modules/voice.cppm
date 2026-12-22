module;

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:voice;

import :commands;
import :types;

import PixelForge.core;

export namespace pf::audio {

/**
 *@brief Audio-thread-owned state for one voice slot
 *
 * @a pcm aliases decoded Engine-owned PCM storage that must outlive the
 * VoicePool; voices never own or decode audio data.
 */
struct Voice {
  SoundId id{};
  std::span<const PcmFrame<PcmFormat::Type::F32, 2>> pcm{};
  std::uint64_t cursor{0};
  float gain{1.0F};
  bool looping{false};
  bool playing{false};
};

/**
 *@brief Fixed-capacity voice slots over caller-provided storage
 *
 * The audio thread owns the Voice fields. Voice storage must outlive the
 * pool; reset() requires the audio thread to be stopped.
 */
class VoicePool {
public:
  explicit VoicePool(ObjectStorage<Voice> voices PF_LIFETIMEBOUND) : m_voices(voices) {
    PF_REQUIRE(voices.data != nullptr && voices.size > 0,
               "VoicePool needs non-empty voice storage");

    auto* voice_ptr = pointer_cast<Voice*>(m_voices.data);
    for (std::size_t i = 0; i < m_voices.size; ++i) {
      std::construct_at(voice_ptr + i);
    }
  }

  ~VoicePool() PF_NOEXCEPT = default;

  VoicePool(const VoicePool&) = delete;
  VoicePool&
  operator=(const VoicePool&) = delete;
  VoicePool(VoicePool&&) = delete;
  VoicePool&
  operator=(VoicePool&&) = delete;

  /**
   *@brief Access the audio-thread-owned state for @p slot
   */
  [[nodiscard]] Voice&
  operator[](std::uint32_t slot) PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(slot < capacity(), "voice slot out of range");
    return m_voices[slot];
  }

  [[nodiscard]] std::size_t
  capacity() const PF_NOEXCEPT {
    return m_voices.size;
  }

  /**
   *@brief Clear every voice slot
   */
  void
  reset() PF_NOEXCEPT {
    auto* voice_ptr = pointer_cast<Voice*>(m_voices.data);
    for (std::size_t i = 0; i < m_voices.size; ++i) {
      voice_ptr[i] = Voice{};
    }
  }

private:
  ObjectStorage<Voice> m_voices;
};

/**
 *@brief Control-thread intrusive free-list of voice slots
 *
 * @a slots holds one 32-bit next index per voice slot over a single
 * caller-provided ObjectStorage; no Sound pointers are stored.
 */
class SlotAllocator {
public:
  explicit SlotAllocator(ObjectStorage<std::uint32_t> slots PF_LIFETIMEBOUND)
    : m_slots(slots), m_free_head(0), m_free_count(slots.size) {
    PF_REQUIRE(slots.data != nullptr && slots.size > 0 && slots.size <= null_index,
               "SlotAllocator needs non-empty slot storage");

    auto* ptr = pointer_cast<std::uint32_t*>(m_slots.data);
    for (std::size_t i = 0; i < capacity(); ++i) {
      const std::uint32_t next =
          i + 1 == capacity() ? null_index : static_cast<std::uint32_t>(i + 1);
      std::construct_at(ptr + i, next);
    }
  }

  ~SlotAllocator() PF_NOEXCEPT = default;

  SlotAllocator(const SlotAllocator&) = delete;
  SlotAllocator&
  operator=(const SlotAllocator&) = delete;
  SlotAllocator(SlotAllocator&&) = delete;
  SlotAllocator&
  operator=(SlotAllocator&&) = delete;

  /**
   *@brief Reserve a free slot, or return std::nullopt when all slots are in use
   */
  [[nodiscard]] std::optional<SoundId>
  acquire() PF_NOEXCEPT {
    if (m_free_head == null_index) {
      return std::nullopt;
    }
    const auto* ptr = pointer_cast<const std::uint32_t*>(m_slots.data);
    const std::uint32_t slot = m_free_head;
    m_free_head = ptr[slot];
    --m_free_count;
    return SoundId{.slot = slot};
  }

  /**
   *@brief Return @p id's slot to the free list
   *
   * Out-of-range ids are ignored; the caller must release each acquired slot
   * at most once.
   */
  void
  release(SoundId id) PF_NOEXCEPT {
    PF_REQUIRE(id.slot < capacity() && m_free_count < capacity(), "invalid slot release");
    auto* ptr = pointer_cast<std::uint32_t*>(m_slots.data);
    ptr[id.slot] = m_free_head;
    m_free_head = id.slot;
    ++m_free_count;
  }

  [[nodiscard]] std::size_t
  capacity() const PF_NOEXCEPT {
    return m_slots.size;
  }

private:
  static constexpr std::uint32_t null_index = std::numeric_limits<std::uint32_t>::max();

  ObjectStorage<std::uint32_t> m_slots;
  std::uint32_t m_free_head{null_index};
  std::size_t m_free_count{0};
};

} // namespace pf::audio
