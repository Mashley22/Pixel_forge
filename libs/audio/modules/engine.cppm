module;

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:engine;

import PixelForge.core;
import PixelForge.mem;
import PixelForge.containers;

import :types;
import :mix;
import :dispatch;
import :commands;
import :device;
import :chunk_queue;

namespace pf::audio {

[[nodiscard]] constexpr std::uint32_t
next_epoch(std::uint32_t epoch) PF_NOEXCEPT {
  return epoch >= SoundId::invalid_epoch - 1U ? 1U : epoch + 1U;
}

static_assert(next_epoch(SoundId::invalid_epoch - 1U) != SoundId::invalid_epoch);

/**
 *@brief Per-slot epoch and audio-thread playback marker
 *
 * Registration is tracked by VoicePool's free list; Ticket only bumps the
 * epoch on registration and tracks whether the audio thread owns the slot.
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

  [[nodiscard]] SoundStatus
  status(std::uint32_t expected_epoch) const PF_NOEXCEPT {
    const std::uint64_t ticket = m_ticket.load(std::memory_order::acquire);
    if (epoch_of(ticket) != expected_epoch) return SoundStatus::Expired;
    return is_playing_val(ticket) ? SoundStatus::Playing : SoundStatus::NotPlaying;
  }

  /**
   *@brief Bump the epoch for a new registration; requires the slot is not playing
   *
   * Returns SoundId::invalid_epoch if the ticket changed concurrently.
   */
  std::uint32_t
  try_acquire() PF_NOEXCEPT {
    std::uint64_t ticket = m_ticket.load(std::memory_order::acquire);
    PF_REQUIRE(!is_playing_val(ticket));
    std::uint64_t old_epoch = epoch_of(ticket);
    std::uint32_t new_epoch = next_epoch(static_cast<std::uint32_t>(old_epoch));

    if (m_ticket.compare_exchange_strong(old_epoch,
                                         static_cast<std::uint64_t>(new_epoch),
                                         std::memory_order::acq_rel,
                                         std::memory_order::acquire)) {
      return new_epoch;
    }
    return SoundId::invalid_epoch;
  }

  /**
   *@brief Bump the epoch on release if not playing and epoch matches
   */
  [[nodiscard]] bool
  release(std::uint32_t expected_epoch) PF_NOEXCEPT {
    std::uint64_t expected = expected_epoch;
    return m_ticket.compare_exchange_strong(
        expected,
        static_cast<std::uint64_t>(next_epoch(expected_epoch)),
        std::memory_order::acq_rel,
        std::memory_order::acquire);
  }

  // Only to be called by the audio thread
  bool
  mark_as_stopped_playing() PF_NOEXCEPT {
    std::uint64_t ticket = m_ticket.load(std::memory_order::acquire);
    for (;;) {
      if (!is_playing_val(ticket)) return false;
      if (m_ticket.compare_exchange_strong(ticket,
                                           make_not_playing_val(ticket),
                                           std::memory_order::acq_rel,
                                           std::memory_order::acquire)) {
        return true;
      }
    }
  }

  bool
  start_playing() PF_NOEXCEPT {
    std::uint64_t ticket = m_ticket.load(std::memory_order::acquire);
    for (;;) {
      if (is_playing_val(ticket)) return false;
      if (m_ticket.compare_exchange_strong(ticket,
                                           make_playing_val(ticket),
                                           std::memory_order::acq_rel,
                                           std::memory_order::acquire)) {
        return true;
      }
    }
  }

  [[nodiscard]] std::uint32_t
  epoch() const PF_NOEXCEPT {
    return epoch_of(m_ticket.load(std::memory_order::acquire));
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

  [[nodiscard]] static constexpr std::uint64_t
  make_playing_val(std::uint64_t ticket) PF_NOEXCEPT {
    return playing_bit | ticket;
  }

  [[nodiscard]] static constexpr std::uint32_t
  epoch_of(std::uint64_t ticket) PF_NOEXCEPT {
    return static_cast<std::uint32_t>(ticket);
  }

  std::atomic<std::uint64_t> m_ticket{0};
};

PF_TEST_EXPORT
struct alignas(PF_CACHE_LINE_SIZE) VoiceSlot : public Ticket {
  std::uint32_t next{0};
  std::uint32_t prev{SoundId::invalid_slot}; // for the audio thread only
  Voice voice{};
};

static_assert(sizeof(VoiceSlot) <= PF_CACHE_LINE_SIZE);

PF_TEST_EXPORT
class VoicePool {
public:
  /**
   *@brief Caller-provided storage holding interleaved [VoiceSlot][frame data] records
   *
   * Each slot's voice.data points to the frame buffer immediately behind that
   * slot; storage must be cache-line aligned and hold at least
   * required_storage_size(size, frames_per_slot, frame_bytes) bytes.
   */
  explicit VoicePool(PF_LIFETIMEBOUND Buffer storage,
                     std::size_t size,
                     std::size_t frames_per_slot,
                     std::size_t frame_bytes) PF_NOEXCEPT
    : m_storage(storage.data),
      m_size(size),
      m_frames_per_slot(frames_per_slot),
      m_frame_bytes(frame_bytes) {
    const std::size_t stride = stride_for(frames_per_slot, frame_bytes);
    PF_REQUIRE(!storage.is_null(), "a null buffer cannot back a voice pool");
    PF_REQUIRE(pointer_cast<std::uintptr_t>(m_storage) % slot_alignment == 0,
               "voice pool storage must be cache-line aligned");
    PF_REQUIRE(std::has_single_bit(size) && size <= SoundId::invalid_slot);
    PF_REQUIRE(size <= std::numeric_limits<std::size_t>::max() / stride);
    PF_REQUIRE(storage.size >= size * stride,
               "storage too small for voice slots and their frame data");
    for (std::size_t i = 0; i < m_size; i++) {
      VoiceSlot* const slot = slot_at_(i);
      std::construct_at(slot);
      slot->next = static_cast<std::uint32_t>(i + 1);
      slot->voice.data = frame_at_(i);
    }
    slot_at_(m_size - 1)->next = SoundId::invalid_slot;
  }

  [[nodiscard]] static constexpr std::size_t
  required_storage_size(std::size_t size,
                        std::size_t frames_per_slot,
                        std::size_t frame_bytes) {
    const std::size_t stride = stride_for(frames_per_slot, frame_bytes);
    PF_REQUIRE(size <= std::numeric_limits<std::size_t>::max() / stride);
    return size * stride;
  }

  PF_DELETE_COPY_CONSTRUCTOR(VoicePool);
  PF_DELETE_MOVE_CONSTRUCTOR(VoicePool);

  ~VoicePool() PF_NOEXCEPT {
    for (std::size_t i = 0; i < m_size; i++) {
      VoiceSlot* const slot = slot_at_(i);
      PF_REQUIRE(!slot->is_playing());
      std::destroy_at(slot);
    }
  }

  [[nodiscard]] std::size_t
  capacity() const PF_NOEXCEPT {
    return m_size;
  }

  [[nodiscard]] std::size_t
  frames_per_slot() const PF_NOEXCEPT {
    return m_frames_per_slot;
  }

  [[nodiscard]] std::size_t
  frame_bytes() const PF_NOEXCEPT {
    return m_frame_bytes;
  }

  [[nodiscard]] std::size_t
  frame_bytes_per_slot() const PF_NOEXCEPT {
    return m_frames_per_slot * m_frame_bytes;
  }

  [[nodiscard]] std::size_t
  stride() const PF_NOEXCEPT {
    return stride_unchecked(m_frames_per_slot, m_frame_bytes);
  }

  [[nodiscard]] SoundId
  acquire() PF_NOEXCEPT {
    std::uint64_t head = m_free_head.load(std::memory_order::acquire);

    for (;;) {
      const std::uint32_t index = index_of(head);
      if (index == SoundId::invalid_slot) {
        return SoundId{.slot = SoundId::invalid_slot, .epoch = SoundId::invalid_epoch};
      }

      const std::uint32_t next =
          std::atomic_ref(slot_at_(index)->next).load(std::memory_order::acquire);
      const std::uint64_t desired = pack(next, next_tag(tag_of(head)));

      if (m_free_head.compare_exchange_weak(head, desired, std::memory_order::acq_rel)) {
        const std::uint32_t epoch = slot_at_(index)->try_acquire();
        if (epoch == SoundId::invalid_epoch) {
          head = m_free_head.load(std::memory_order::acquire);
          continue;
        }
        return SoundId{.slot = index, .epoch = epoch};
      }
    }
  }

  /**
   *@brief Return a slot to the control-side free list, invalidating stale handles
   *
   * Fails without pushing the slot if it is playing or @p id.epoch is stale.
   */
  [[nodiscard]] bool
  release(const SoundId& id) PF_NOEXCEPT {
    PF_REQUIRE(id.slot < m_size);
    if (!slot_at_(id.slot)->release(id.epoch)) return false;

    push_free_(id.slot);
    return true;
  }

  [[nodiscard]] VoiceSlot*
  slot(const SoundId& id) PF_NOEXCEPT {
    PF_REQUIRE(id.slot < m_size);
    VoiceSlot* slot = slot_at_(id.slot);
    if (slot->epoch() != id.epoch) return nullptr;

    return slot;
  }

  [[nodiscard]] const VoiceSlot*
  slot(const SoundId& id) const PF_NOEXCEPT {
    PF_REQUIRE(id.slot < m_size);
    const VoiceSlot* const slot = slot_at_(id.slot);
    if (slot->epoch() != id.epoch) return nullptr;

    return slot;
  }

  [[nodiscard]] NonNull<const VoiceSlot*>
  slot(std::uint32_t id) const PF_NOEXCEPT {
    return NonNull<const VoiceSlot*>(slot_at_(id));
  }

  [[nodiscard]] NonNull<VoiceSlot*>
  slot(std::uint32_t id) PF_NOEXCEPT {
    return NonNull<VoiceSlot*>(slot_at_(id));
  }

  [[nodiscard]] std::span<std::byte>
  frame_data(const SoundId& id) PF_NOEXCEPT {
    PF_REQUIRE(id.slot < m_size);
    const VoiceSlot* const voice_slot = slot_at_(id.slot);
    PF_REQUIRE(voice_slot->epoch() == id.epoch);
    PF_REQUIRE(!voice_slot->is_playing());
    return {voice_slot->voice.data, frame_bytes_per_slot()};
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] std::span<PcmFrame<TFormat, TChannels>>
  frame_span(const SoundId& id) PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    PF_REQUIRE(sizeof(frame_type) <= m_frame_bytes);
    std::byte* const data = frame_data(id).data();
    return {detail::frame_array<frame_type>(data, m_frames_per_slot), m_frames_per_slot};
  }

private:
  static constexpr std::size_t slot_alignment = PF_CACHE_LINE_SIZE;
  static constexpr std::size_t slot_bytes =
      mem::align_up_checked(sizeof(VoiceSlot), slot_alignment);
  static constexpr unsigned tag_shift = std::numeric_limits<std::uint32_t>::digits;

  [[nodiscard]] static constexpr std::size_t
  stride_unchecked(std::size_t frames_per_slot, std::size_t frame_bytes) PF_NOEXCEPT {
    const std::size_t frame_bytes_per_slot =
        (frames_per_slot * frame_bytes + slot_alignment - 1) & ~(slot_alignment - 1);
    return slot_bytes + frame_bytes_per_slot;
  }

  [[nodiscard]] static constexpr std::size_t
  stride_for(std::size_t frames_per_slot, std::size_t frame_bytes) {
    PF_REQUIRE(frames_per_slot > 0);
    PF_REQUIRE(frame_bytes > 0);
    PF_REQUIRE(frames_per_slot <= std::numeric_limits<std::size_t>::max() / frame_bytes);
    PF_REQUIRE(frames_per_slot * frame_bytes <= std::numeric_limits<std::size_t>::max() -
                                                    (slot_alignment - 1) - slot_bytes);
    return stride_unchecked(frames_per_slot, frame_bytes);
  }

  [[nodiscard]] VoiceSlot*
  slot_at_(std::size_t index) const PF_NOEXCEPT {
    return pointer_cast<VoiceSlot*>(m_storage + index * stride());
  }

  [[nodiscard]] std::byte*
  frame_at_(std::size_t index) const PF_NOEXCEPT {
    return m_storage + index * stride() + slot_bytes;
  }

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
      std::atomic_ref(slot_at_(index)->next)
          .store(index_of(head), std::memory_order::relaxed);
      const std::uint64_t desired = pack(index, next_tag(tag_of(head)));
      if (m_free_head.compare_exchange_weak(
              head, desired, std::memory_order::release, std::memory_order::acquire)) {
        return;
      }
    }
  }

  std::byte* m_storage;
  std::size_t m_size;
  std::size_t m_frames_per_slot;
  std::size_t m_frame_bytes;
  std::atomic<std::uint64_t> m_free_head{0};
};

PF_TEST_EXPORT
class AudioThreadContext {
public:
  [[nodiscard]] float
  global_gain() const PF_NOEXCEPT {
    return m_global_gain;
  }

  void
  set_global_gain(float new_gain) PF_NOEXCEPT {
    PF_REQUIRE(new_gain <= 1.0F && new_gain >= 0.0F);
    m_global_gain = new_gain;
  }

  std::uint32_t
  head() const PF_NOEXCEPT {
    return m_head;
  }

  void
  process_command(VoicePool& voice_pool, const Command& command) PF_NOEXCEPT {
    if (command.type == CommandType::SetGlobalGain) {
      set_global_gain(command.set_global_gain.gain);
      return;
    }
    VoiceSlot* slot = voice_pool.slot(command.id);
    if (slot == nullptr) return;

    switch (command.type) {
    case CommandType::Play:
      if (!slot->start_playing()) return;
      slot->voice.current_frame = command.play.start_frame;
      insert_head_(voice_pool, slot, command.id.slot);
      return;
    case CommandType::Stop:
      stop_playing_(voice_pool, slot);
      return;
    case CommandType::SetGain:
      slot->voice.gain = command.set_gain.gain;
      return;
    case CommandType::Seek:
      slot->voice.current_frame = command.seek.frame;
      return;
    case CommandType::SetLooping:
      slot->voice.looping = command.set_looping.looping;
      return;
    case CommandType::Release:
      stop_playing_(voice_pool, slot);
      (void) voice_pool.release(command.id);
      return;
    case CommandType::SetGlobalGain:
    default:
      return;
    }
  }

  /**
   *@brief Mix @p slot's voice into @p output and return the next active slot
   *
   * Wraps to frame 0 when looping; otherwise stops and removes the voice once
   * its source is exhausted. F32 voices accumulate unclipped until the last
   * active slot, which clips; other formats always clamp.
   */
  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  std::uint32_t
  mix_into(VoicePool& pool,
           VoiceSlot* slot,
           std::span<PcmFrame<TFormat, TChannels>> output) PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    PF_REQUIRE(slot != nullptr);
    PF_REQUIRE(slot->is_playing());
    PF_REQUIRE(frame_type::size_in_bytes <= pool.frame_bytes());
    const std::uint32_t next = slot->next;
    const std::uint64_t frame_count = slot->voice.frame_count;
    PF_REQUIRE(frame_count <= pool.frame_bytes_per_slot() / frame_type::size_in_bytes);
    const float gain = slot->voice.gain * m_global_gain;

    if (frame_count == 0) {
      stop_playing_(pool, slot);
      return next;
    }

    std::size_t mixed = 0;
    while (mixed < output.size()) {
      if (slot->voice.current_frame >= frame_count) {
        if (!slot->voice.looping) {
          stop_playing_(pool, slot);
          return next;
        }
        slot->voice.current_frame = 0;
      }
      const std::uint64_t available = frame_count - slot->voice.current_frame;
      const std::size_t count = static_cast<std::size_t>(
          std::min<std::uint64_t>(output.size() - mixed, available));
      std::byte* const data =
          slot->voice.data + slot->voice.current_frame * frame_type::size_in_bytes;
      const frame_type* const frames = detail::frame_array<frame_type>(data, count);
      const auto dst = output.subspan(mixed, count);
      const std::span<const frame_type> src(frames, count);
      if constexpr (TFormat == PcmFormat::Type::F32) {
        if (next != SoundId::invalid_slot) {
          pf::audio::mix_into_unclipped(dst, src, gain);
        } else {
          pf::audio::mix_into(dst, src, gain);
        }
      } else {
        pf::audio::mix_into(dst, src, gain);
      }
      mixed += count;
      slot->voice.current_frame += count;
    }

    if (!slot->voice.looping && slot->voice.current_frame >= frame_count) {
      stop_playing_(pool, slot);
    }
    return next;
  }

  /**
   *@brief Mix all active voices into @p output, starting from silence
   *
   * Audio-thread-only. @p output holds interleaved frames in @p format and must
   * be aligned to the frame type.
   */
  void
  mix_all(VoicePool& pool, const PcmFormat& format, Buffer output) PF_NOEXCEPT {
    const std::size_t frame_bytes = frame_size_in_bytes(format.type, format.channels);
    PF_REQUIRE(frame_bytes > 0);
    PF_REQUIRE(output.size % frame_bytes == 0);
    const std::size_t frame_count = output.size / frame_bytes;

    dispatch_pcm_format(format, [&]<PcmFormat::Type TFormat, std::uint32_t TChannels>() {
      using frame_type = PcmFrame<TFormat, TChannels>;
      PF_REQUIRE(frame_count == 0 ||
                 (output.data != nullptr &&
                  pointer_cast<std::uintptr_t>(output.data) % alignof(frame_type) == 0));
      if (frame_count == 0) return;
      const std::span<frame_type> frames{
          detail::frame_array<frame_type>(output.data, frame_count), frame_count};
      if constexpr (TFormat == PcmFormat::Type::U8) {
        constexpr std::byte u8_silence{128};
        std::ranges::fill(std::span<std::byte>(output.data, output.size), u8_silence);
      } else {
        std::ranges::fill(std::span<std::byte>(output.data, output.size), std::byte{0});
      }
      std::uint32_t index = m_head;
      while (index != SoundId::invalid_slot) {
        PF_REQUIRE(index < pool.capacity());
        VoiceSlot* const slot = pool.slot(index);
        index = mix_into(pool, slot, frames);
      }
    });
  }

  void
  stop_all(VoicePool& pool) PF_NOEXCEPT {
    while (m_head != SoundId::invalid_slot) {
      stop_playing_(pool, pool.slot(m_head).get());
    }
  }

private:
  std::uint32_t m_head{SoundId::invalid_slot};
  float m_global_gain{1.0F};

  void
  insert_head_(VoicePool& pool, VoiceSlot* slot, std::uint32_t index) PF_NOEXCEPT {
    slot->prev = SoundId::invalid_slot;
    if (m_head == SoundId::invalid_slot) {
      slot->next = SoundId::invalid_slot;
    } else {
      pool.slot(m_head)->prev = index;
      slot->next = m_head;
    }
    m_head = index;
  }

  void
  remove_(VoicePool& pool, VoiceSlot* slot) PF_NOEXCEPT {
    const std::uint32_t prev = slot->prev;
    const std::uint32_t next = slot->next;
    if (prev == SoundId::invalid_slot) {
      m_head = next;
    } else {
      pool.slot(prev)->next = next;
    }
    if (next != SoundId::invalid_slot) {
      pool.slot(next)->prev = prev;
    }
  }

  void
  stop_playing_(VoicePool& pool, VoiceSlot* slot) PF_NOEXCEPT {
    if (!slot->is_playing()) return;
    remove_(pool, slot);
    slot->mark_as_stopped_playing();
  }
};

export struct EngineConfig {
  static constexpr std::size_t default_command_capacity = 64;
  static constexpr std::size_t default_voice_capacity = 64;
  static constexpr std::size_t default_frames_per_voice = 1024;
  static constexpr std::size_t default_stream_frames_per_chunk = 256;

  DeviceConfig device{};
  Context* context{nullptr};
  std::size_t command_capacity{default_command_capacity};
  std::size_t voice_capacity{default_voice_capacity};
  std::size_t frames_per_voice{default_frames_per_voice};
  // 0 disables the stream queue; otherwise power of two >= 2
  std::size_t stream_capacity{0};
  std::size_t stream_frames_per_chunk{default_stream_frames_per_chunk};
};

// Templated so atomic operations are instantiated in the consuming translation
// unit, where TSAN can instrument them.
export template <typename = void>
class EngineImpl {
public:
  static constexpr std::size_t max_commands_per_drain = 64;

  EngineImpl(const EngineConfig& config, PF_LIFETIMEBOUND Buffer storage)
    : m_command_queue(command_storage_(config, storage)),
      m_voice_pool(
          voice_storage_(config, storage),
          config.voice_capacity,
          config.frames_per_voice,
          frame_size_in_bytes(config.device.format.type, config.device.format.channels)),
      m_stream_queue(make_stream_queue_(config, storage)),
      m_device(make_device_config_(config.device, this), config.context) {}

  // NOLINTNEXTLINE(bugprone-exception-escape) - member destructors use PF_REQUIRE
  ~EngineImpl() PF_NOEXCEPT {
    try {
      m_device.stop();
      // NOLINTNEXTLINE(bugprone-empty-catch) - teardown must not throw
    } catch (...) {
    }
    while (m_command_queue.size() > 0) {
      (void) m_command_queue.try_pop();
    }
    m_audio_trd_ctx.stop_all(m_voice_pool);
  }

  PF_DELETE_COPY_CONSTRUCTOR(EngineImpl);
  PF_DELETE_MOVE_CONSTRUCTOR(EngineImpl);

  /**
   *@brief Storage size and alignment required by the Engine constructor
   */
  [[nodiscard]] static constexpr BufferSpec
  buffer_spec(const EngineConfig& config) {
    PF_REQUIRE(config.frames_per_voice >= config.device.period_size_frames,
               "voice frame count must be at least the requested device period size");
    const std::size_t voice_bytes = VoicePool::required_storage_size(
        config.voice_capacity,
        config.frames_per_voice,
        frame_size_in_bytes(config.device.format.type, config.device.format.channels));
    const std::size_t offset = voice_offset(config);
    PF_REQUIRE(voice_bytes <= std::numeric_limits<std::size_t>::max() - offset);
    std::size_t total = offset + voice_bytes;
    if (config.stream_capacity > 0) {
      const std::size_t stream_frame_bytes =
          frame_size_in_bytes(config.device.format.type, config.device.format.channels);
      PF_REQUIRE(stream_frame_bytes > 0);
      PF_REQUIRE(config.stream_frames_per_chunk > 0);
      PF_REQUIRE(config.stream_frames_per_chunk <=
                 SPSCPcmChunkQueue::max_chunk_bytes / stream_frame_bytes);
      const auto stream_spec = SPSCPcmChunkQueue::buffer_spec(config.stream_capacity);
      const std::size_t stream_offset = stream_slot_offset(config);
      PF_REQUIRE(stream_spec.size <=
                 std::numeric_limits<std::size_t>::max() - stream_offset);
      total = stream_offset + stream_spec.size;
    }
    return {.size = total,
            .alignment = std::max(PF_CACHE_LINE_SIZE, SPSCPcmChunkQueue::alignment)};
  }

#ifdef PIXELFORGE_TEST
  [[nodiscard]] static DataCallback
  audio_callback_for_test() PF_NOEXCEPT {
    return &EngineImpl::audio_callback_;
  }
#endif

  [[nodiscard]]
  bool
  submit_command(const Command& command) PF_NOEXCEPT {
    return m_command_queue.try_push(command);
  }

  [[nodiscard]] std::size_t
  frames_per_voice() const PF_NOEXCEPT {
    return m_voice_pool.frames_per_slot();
  }

  [[nodiscard]] SoundId
  acquire() PF_NOEXCEPT {
    return m_voice_pool.acquire();
  }

  bool
  release(const SoundId& id) PF_NOEXCEPT {
    return m_voice_pool.release(id);
  }

  /**
   *@brief Voice properties for @p id; returns nullptr for stale epochs
   */
  [[nodiscard]] Voice*
  voice(const SoundId& id) PF_NOEXCEPT {
    VoiceSlot* const slot = m_voice_pool.slot(id);
    if (slot == nullptr) return nullptr;
    return &slot->voice;
  }

  [[nodiscard]] const Voice*
  voice(const SoundId& id) const PF_NOEXCEPT {
    const VoiceSlot* const slot = m_voice_pool.slot(id);
    if (slot == nullptr) return nullptr;
    return &slot->voice;
  }

  [[nodiscard]] NonNull<const Voice*>
  voice(std::uint32_t id) const PF_NOEXCEPT {
    return NonNull<const Voice*>(&m_voice_pool.slot(id)->voice);
  }

  [[nodiscard]] NonNull<Voice*>
  voice(std::uint32_t id) PF_NOEXCEPT {
    return NonNull<Voice*>(&m_voice_pool.slot(id)->voice);
  }

  PcmFormat
  format() const PF_NOEXCEPT {
    return m_device.format();
  }

  SoundStatus
  sound_status(const SoundId& id) const PF_NOEXCEPT {
    PF_REQUIRE(id.slot < m_voice_pool.capacity());
    return m_voice_pool.slot(id.slot)->status(id.epoch);
  }

  void
  start() {
    m_device.start();
  }

  void
  stop() {
    m_device.stop();
  }

  [[nodiscard]] bool
  is_started() const PF_NOEXCEPT {
    return m_device.is_started();
  }

  void
  set_master_volume(float volume) {
    m_device.set_master_volume(volume);
  }

  [[nodiscard]] float
  master_volume() {
    return m_device.master_volume();
  }

  /**
   *@brief Stream queue for feeding long sounds; null when stream_capacity == 0
   */
  [[nodiscard]] SPSCPcmChunkQueue*
  stream_queue() PF_NOEXCEPT {
    return m_stream_queue.has_value() ? &*m_stream_queue : nullptr;
  }

  [[nodiscard]] const SPSCPcmChunkQueue*
  stream_queue() const PF_NOEXCEPT {
    return m_stream_queue.has_value() ? &*m_stream_queue : nullptr;
  }

  /**
   *@brief Consume a refill request raised by the audio thread
   */
  [[nodiscard]] bool
  take_stream_refill() PF_NOEXCEPT {
    if (!m_stream_queue.has_value()) return false;
    const std::uint64_t current = m_stream_queue->refill_generation();
    std::uint64_t seen = m_stream_refill_seen.load(std::memory_order::acquire);
    while (current != seen) {
      if (m_stream_refill_seen.compare_exchange_weak(
              seen, current, std::memory_order::acq_rel, std::memory_order::acquire)) {
        return true;
      }
    }
    return false;
  }

private:
  /**
   *@brief Device audio callback; @p user_data must point to an Engine
   */
  static void
  audio_callback_(DeviceHandle,
                  void* output,
                  const void*,
                  std::uint32_t frame_count,
                  void* user_data) PF_NOEXCEPT {
    auto* const self = static_cast<EngineImpl*>(user_data);
    const PcmFormat format = self->format();
    const std::size_t frame_bytes = frame_size_in_bytes(format.type, format.channels);
    self->play_all_(Buffer::from(pointer_cast<std::byte*>(output),
                                 static_cast<std::size_t>(frame_count) * frame_bytes));
  }

  [[nodiscard]] static constexpr std::size_t
  voice_offset(const EngineConfig& config) {
    PF_REQUIRE(std::has_single_bit(config.command_capacity));
    PF_REQUIRE(config.command_capacity <=
               std::numeric_limits<std::size_t>::max() / sizeof(Command));
    return mem::align_up_checked(config.command_capacity * sizeof(Command),
                                 PF_CACHE_LINE_SIZE);
  }

  [[nodiscard]] static ObjectStorage<Command>
  command_storage_(const EngineConfig& config, Buffer storage) {
    const BufferSpec spec = buffer_spec(config);
    PF_REQUIRE(spec.is_satisfied_by(storage),
               "Engine storage does not meet its size and alignment requirements");
    return {.data = storage.data, .size = config.command_capacity};
  }

  [[nodiscard]] static Buffer
  voice_storage_(const EngineConfig& config, Buffer storage) {
    const std::size_t offset = voice_offset(config);
    return Buffer::from(storage.data + offset, storage.size - offset);
  }

  [[nodiscard]] static constexpr std::size_t
  stream_slot_offset(const EngineConfig& config) {
    const std::size_t voice_bytes = VoicePool::required_storage_size(
        config.voice_capacity,
        config.frames_per_voice,
        frame_size_in_bytes(config.device.format.type, config.device.format.channels));
    const std::size_t offset = voice_offset(config);
    PF_REQUIRE(voice_bytes <= std::numeric_limits<std::size_t>::max() - offset);
    return mem::align_up_checked(offset + voice_bytes, SPSCPcmChunkQueue::alignment);
  }

  [[nodiscard]] static Buffer
  stream_storage_(const EngineConfig& config, Buffer storage) {
    const std::size_t offset = stream_slot_offset(config);
    PF_REQUIRE(storage.size >= offset);
    return Buffer::from(storage.data + offset, storage.size - offset);
  }

  [[nodiscard]] static std::optional<SPSCPcmChunkQueue>
  make_stream_queue_(const EngineConfig& config, Buffer storage) {
    if (config.stream_capacity == 0) return std::nullopt;
    return std::optional<SPSCPcmChunkQueue>{
        std::in_place,
        stream_storage_(config, storage),
        config.stream_capacity,
        config.stream_frames_per_chunk,
        frame_size_in_bytes(config.device.format.type, config.device.format.channels)};
  }

  [[nodiscard]] static DeviceConfig
  make_device_config_(const DeviceConfig& config, EngineImpl* self) {
    PF_REQUIRE(config.data_callback == nullptr, "Engine owns the device data callback");
    PF_REQUIRE(config.user_data == nullptr, "Engine owns the device callback user data");
    DeviceConfig result = config;
    result.data_callback = &EngineImpl::audio_callback_;
    result.user_data = self;
    return result;
  }

  /**
   *@brief Audio-thread-only drain of all pending commands in bounded batches
   */
  void
  drain_commands_() PF_NOEXCEPT {
    while (m_command_queue.size() > 0) {
      const std::size_t count = std::min(m_command_queue.size(), max_commands_per_drain);
      std::array<Command, max_commands_per_drain> buffer;
      const std::span<Command> batch{buffer.data(), count};
      if (!m_command_queue.try_pop_range(batch)) return;

      for (const Command& command : batch) {
        m_audio_trd_ctx.process_command(m_voice_pool, command);
      }
    }
  }

  /**
   *@brief Drain all pending commands and play all active sounds into @p output
   *
   * @p output holds interleaved frames in format() aligned to the frame type.
   */
  void
  play_all_(Buffer output) PF_NOEXCEPT {
    drain_commands_();
    m_audio_trd_ctx.mix_all(m_voice_pool, m_device.format(), output);
    mix_stream_(output);
  }

  void
  mix_stream_(Buffer output) PF_NOEXCEPT {
    if (!m_stream_queue.has_value()) return;
    const PcmFormat format = m_device.format();
    const std::size_t frame_bytes = frame_size_in_bytes(format.type, format.channels);
    PF_REQUIRE(frame_bytes > 0);
    const std::size_t frame_count = output.size / frame_bytes;
    if (frame_count == 0) return;
    const float gain = m_audio_trd_ctx.global_gain();

    dispatch_pcm_format(format, [&]<PcmFormat::Type TFormat, std::uint32_t TChannels>() {
      using frame_type = PcmFrame<TFormat, TChannels>;
      const std::span<frame_type> frames{
          detail::frame_array<frame_type>(output.data, frame_count), frame_count};
      std::size_t written = 0;
      while (written < frames.size()) {
        if (!m_stream_carry.has_value()) {
          auto slot = m_stream_queue->try_pop();
          if (!slot.has_value()) break;
          m_stream_carry = *slot;
          m_stream_carry_frame = 0;
        }
        const std::size_t available =
            m_stream_carry->descriptor.frame_count - m_stream_carry_frame;
        if (available == 0) {
          m_stream_carry.reset();
          m_stream_carry_frame = 0;
          continue;
        }
        const std::size_t count = std::min(frames.size() - written, available);
        const std::span<const frame_type> src =
            m_stream_carry
                ->frame_span<TFormat, TChannels>(m_stream_carry->descriptor.frame_count)
                .subspan(m_stream_carry_frame, count);
        mix_into(frames.subspan(written, count), src, gain);
        written += count;
        m_stream_carry_frame += static_cast<std::uint32_t>(count);
        if (m_stream_carry_frame == m_stream_carry->descriptor.frame_count) {
          m_stream_carry.reset();
          m_stream_carry_frame = 0;
        }
      }
      (void) m_stream_queue->needs_refill(1);
    });
  }

  adapters::MPSCRingQueue<Command> m_command_queue;
  AudioThreadContext m_audio_trd_ctx;
  VoicePool m_voice_pool;
  std::optional<SPSCPcmChunkQueue> m_stream_queue;
  std::optional<SPSCPcmChunkQueue::ChunkSlot> m_stream_carry;
  std::uint32_t m_stream_carry_frame{0};
  std::atomic<std::uint64_t> m_stream_refill_seen{0};
  Device m_device;
};

// NOLINTNEXTLINE(readability-identifier-naming)
export using Engine = EngineImpl<>;

}
