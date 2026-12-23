module;

#include <atomic>
#include <limits>
#include <optional>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:engine;

import PixelForge.core;

import :types;
import :commands;

namespace pf::audio {

class Ticket {
public:

  [[nodiscard]] bool is_free() const PF_NOEXCEPT {
    return is_free_val(m_ticket.load(std::memory_order::acquire));
  }

  [[nodiscard]] std::optional<std::uint32_t>
  try_acquire() PF_NOEXCEPT {
    auto ticket = m_ticket.load(std::memory_order::acquire);

    for (;;) {
      if (!is_free_val(ticket)) {
        return std::nullopt;
      }
      
      std::size_t new_ticket = make_reserved_val(ticket + 1);
      const std::uint32_t generation = new_ticket % std::numeric_limits<std::uint32_t>::max();
      if (generation != new_ticket) {
        new_ticket = generation;
      }
      if (m_ticket.compare_exchange_weak(ticket, new_ticket, std::memory_order::acq_rel)) {

        return generation;
      }
    }
  }

  bool 
  release() PF_NOEXCEPT {
    std::size_t ticket = m_ticket.load(std::memory_order::acquire);
    
    for (;;) {
      if (is_free_val(ticket)) return false;

      if (m_ticket.compare_exchange_weak(ticket, make_free_val(ticket), std::memory_order::acq_rel)) return true;
    }
  }

  std::uint32_t 
  generation() PF_NOEXCEPT {
    return m_ticket.load(std::memory_order::acquire) % std::numeric_limits<std::uint32_t>::max();
  }

private:
  [[nodiscard]] constexpr bool is_free_val(std::size_t ticket) const PF_NOEXCEPT {
    constexpr unsigned shift = std::numeric_limits<std::size_t>::digits - 1;
    return ((ticket >> shift) & 1u) == 1u;
  }

  [[nodiscard]] constexpr std::size_t make_free_val(std::size_t ticket) const PF_NOEXCEPT {
    constexpr unsigned shift = std::numeric_limits<std::size_t>::digits - 1;
    return ticket | (1uz << shift);
  }

  [[nodiscard]] constexpr std::size_t make_reserved_val(std::size_t ticket) const PF_NOEXCEPT {
    constexpr unsigned shift = std::numeric_limits<std::size_t>::digits - 1;
    return ticket & ~(1uz << shift);
  }

  std::atomic<std::size_t> m_ticket{0};
};

struct alignas(PF_CACHE_LINE_SIZE) VoiceSlot {
  Ticket ticket;
  std::size_t next{0};
  std::uint32_t slot{0};
  Voice voice{};
};

static_assert(sizeof(VoiceSlot) <= PF_CACHE_LINE_SIZE);

[[nodiscard]] constexpr bool is_last(const VoiceSlot& voice) {
  return voice.next == std::numeric_limits<decltype(voice.next)>::max();
}

class VoicePool {
public:
  VoicePool(PF_LIFETIMEBOUND ObjectStorage<VoiceSlot> storage) PF_NOEXCEPT
    : m_pool(static_cast<VoiceSlot*>(storage.data)),
  m_size(storage.size)
  {
    PF_REQUIRE(std::has_single_bit(storage.size));
    for (std::size_t i = 0; i < m_size; i++) {
      std::construct_at(&m_pool[i]);
      m_pool[i].next = i + 1;
      [[maybe_unused]] const auto _ = m_pool[i].ticket.try_acquire();
      PF_REQUIRE(_.has_value());
    }
    m_pool[m_size - 1].next = std::numeric_limits<std::size_t>::max();
  }

  VoicePool(PF_LIFETIMEBOUND Buffer buffer, std::size_t size) PF_NOEXCEPT 
    : VoicePool(buffer.as_objects_unchecked<VoiceSlot>(size)) {}

  ~VoicePool() PF_NOEXCEPT {
    for (std::size_t i = 0; i < m_size; i++) {
      m_pool[i].ticket.release();
      std::destroy_at(&m_pool[i]);
    }
  }

  [[nodiscard]] std::optional<SoundId> acquire() PF_NOEXCEPT {
    std::size_t free_head = m_free_head.load(std::memory_order::acquire);

    for (;;) {
      if (free_head == std::numeric_limits<std::uint32_t>::max()) 
        return std::nullopt;

      const std::size_t head_next = std::atomic_ref(m_pool[free_head].next).load(std::memory_order::acquire);

      if (m_free_head.compare_exchange_weak(free_head, head_next, std::memory_order::acq_rel)) {
        const auto generation = m_pool[m_free_head].ticket.try_acquire();
        PF_REQUIRE(generation.has_value());
        return SoundId {
          .slot = static_cast<std::uint32_t>(m_free_head),
          .generation = *generation
        };
      }
    }
  }

  [[nodiscard]] std::optional<SoundId> 
  force_acquire() PF_NOEXCEPT {
    for (std::size_t i = 0; i < m_size; i++) { 
      const std::optional<std::uint32_t> ticket = m_pool[m_size].ticket.try_acquire();
      if (ticket.has_value()) {
        return SoundId {
          .slot = static_cast<std::uint32_t>(m_size),
          .generation = *ticket
        };
      }
    }
    return std::nullopt;
  }
  
  void
  release(const SoundId& id, log::LoggerRef ref = log::DiscardLogger{}) PF_NOEXCEPT {
    PF_REQUIRE(id.slot < m_size);
    std::uint32_t slot_generation = m_pool[m_size].ticket.generation();
    if (slot_generation != id.generation) {
      ref.debug("Sound id release generation mismatch, "
          "slot: {}, requested: {}, current: {}",
          id.slot, id.generation, slot_generation
      );
      return;
    }

    if (m_pool[m_size].ticket.release()) {
      ref.trace("Released sound: {}, {}", id.slot, id.generation);
    }
    ref.debug("Sound was already released: {}, {}", id.slot, id.generation);
  }

private:
  VoiceSlot* m_pool;
  std::size_t m_size;
  std::atomic<std::size_t> m_free_head{0};
};

}
