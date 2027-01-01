#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <span>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>
#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::RequireFail;

using pf::audio::AudioThreadContext;
using pf::audio::Command;
using pf::audio::CommandType;
using pf::audio::DataCallback;
using pf::audio::DeviceHandle;
using pf::audio::Engine;
using pf::audio::EngineConfig;
using pf::audio::PcmFormat;
using pf::audio::PcmFrame;
using pf::audio::SoundId;
using Slot = pf::audio::SPSCPcmChunkQueue::ChunkSlot;
using pf::audio::SoundStatus;
using pf::audio::Ticket;
using pf::audio::Voice;
using pf::audio::VoicePool;
using pf::audio::VoiceSlot;

static_assert(std::is_same_v<decltype(Engine::audio_callback_for_test()), DataCallback>);

namespace {

constexpr std::size_t pool_capacity = 8;
constexpr std::size_t frames_per_slot = 8;
constexpr std::size_t frame_bytes = 16;
using StereoF32 = PcmFrame<PcmFormat::Type::F32, 2>;

struct PoolStorage {
  alignas(PF_CACHE_LINE_SIZE)
      std::array<std::byte,
                 VoicePool::required_storage_size(
                     pool_capacity, frames_per_slot, frame_bytes)> bytes{};

  [[nodiscard]] pf::Buffer
  buffer() {
    return pf::Buffer::from(bytes);
  }
};

[[nodiscard]] VoiceSlot*
active_slot(VoicePool& pool, std::uint32_t index) {
  return pool.slot(index).get();
}

void
check_active_list(AudioThreadContext& ctx,
                  VoicePool& pool,
                  const std::vector<std::uint32_t>& expected) {
  if (expected.empty()) {
    CHECK(ctx.head() == SoundId::invalid_slot);
    return;
  }
  CHECK(ctx.head() == expected.front());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    VoiceSlot* const slot = active_slot(pool, expected[i]);
    const std::uint32_t prev = i == 0 ? SoundId::invalid_slot : expected[i - 1];
    const std::uint32_t next =
        i + 1 < expected.size() ? expected[i + 1] : SoundId::invalid_slot;
    CHECK(slot->prev == prev);
    CHECK(slot->next == next);
  }
}

Command
make_command(CommandType type, SoundId id) {
  Command command;
  command.type = type;
  command.id = id;
  return command;
}

struct AudioThreadHarness {
  PoolStorage storage;
  VoicePool pool{storage.buffer(), pool_capacity, frames_per_slot, frame_bytes};
  AudioThreadContext ctx;
  std::array<SoundId, pool_capacity> ids{};

  AudioThreadHarness() {
    for (auto& id : ids) {
      id = pool.acquire();
      REQUIRE(!id.is_null());
    }
  }

  ~AudioThreadHarness() {
    for (const auto& id : ids) {
      ctx.process_command(pool, make_command(CommandType::Stop, id));
    }
  }

  void
  play(std::uint32_t index, std::uint64_t start_frame = 0U) {
    Command command = make_command(CommandType::Play, ids[index]);
    command.play.start_frame = start_frame;
    ctx.process_command(pool, command);
  }

  void
  stop(std::uint32_t index) {
    ctx.process_command(pool, make_command(CommandType::Stop, ids[index]));
  }
};

void
activate_voice(AudioThreadHarness& h,
               std::uint32_t index,
               std::uint64_t frame_count,
               float gain = 1.0F,
               bool looping = false,
               std::uint64_t start_frame = 0U) {
  VoiceSlot* const slot = active_slot(h.pool, index);
  slot->voice.frame_count = frame_count;
  slot->voice.gain = gain;
  slot->voice.looping = looping;
  h.play(index, start_frame);
}

void
write_frames(VoiceSlot* slot, std::span<const StereoF32> frames) {
  StereoF32* const data = pf::pointer_cast<StereoF32*>(slot->voice.data);
  for (std::size_t i = 0; i < frames.size(); ++i) {
    data[i] = frames[i];
  }
}

}

static_assert(std::is_base_of_v<Ticket, VoiceSlot>);
static_assert(std::is_convertible_v<const VoiceSlot*, const Ticket*>);

PF_TEST_CASE("VoiceSlot inherits Ticket state starting not playing at epoch zero",
             "[audio][VoicePool]") {
  const VoiceSlot slot{};
  CHECK(!slot.is_playing());
  CHECK(slot.epoch() == 0U);
  CHECK(slot.status(0U) == SoundStatus::NotPlaying);
  CHECK(slot.status(1U) == SoundStatus::Expired);

  VoiceSlot mutable_slot{};
  const std::uint32_t epoch = mutable_slot.try_acquire();
  REQUIRE(epoch != SoundId::invalid_epoch);
  CHECK(mutable_slot.epoch() == epoch);
  CHECK(!mutable_slot.is_playing());
  CHECK(mutable_slot.status(epoch) == SoundStatus::NotPlaying);
  CHECK(mutable_slot.start_playing());
  CHECK(static_cast<const Ticket&>(mutable_slot).is_playing());
  CHECK(static_cast<const Ticket&>(mutable_slot).status(epoch) == SoundStatus::Playing);
  CHECK(mutable_slot.status(SoundId::invalid_epoch) == SoundStatus::Expired);
  CHECK(mutable_slot.mark_as_stopped_playing());
  CHECK(mutable_slot.status(epoch) == SoundStatus::NotPlaying);
  CHECK(mutable_slot.release(epoch));
  CHECK(mutable_slot.epoch() == epoch + 1U);
  CHECK(mutable_slot.status(epoch) == SoundStatus::Expired);
  CHECK(mutable_slot.status(epoch + 1U) == SoundStatus::NotPlaying);
}

PF_TEST_CASE("Ticket status covers expired, not playing and playing states",
             "[audio][Ticket]") {
  Ticket ticket;
  CHECK(ticket.status(0U) == SoundStatus::NotPlaying);
  CHECK(ticket.status(1U) == SoundStatus::Expired);

  const std::uint32_t epoch = ticket.try_acquire();
  REQUIRE(epoch != SoundId::invalid_epoch);
  CHECK(ticket.status(epoch) == SoundStatus::NotPlaying);

  REQUIRE(ticket.start_playing());
  CHECK(ticket.status(epoch) == SoundStatus::Playing);
  CHECK(!ticket.start_playing());
  CHECK(ticket.status(epoch) == SoundStatus::Playing);
  CHECK(ticket.status(epoch - 1U) == SoundStatus::Expired);

  REQUIRE(ticket.mark_as_stopped_playing());
  CHECK(ticket.status(epoch) == SoundStatus::NotPlaying);
  CHECK(!ticket.mark_as_stopped_playing());
  CHECK(ticket.status(epoch) == SoundStatus::NotPlaying);

  REQUIRE(ticket.release(epoch));
  CHECK(ticket.status(epoch) == SoundStatus::Expired);
  CHECK(ticket.status(epoch + 1U) == SoundStatus::NotPlaying);
}

PF_TEST_CASE("Ticket bumps epoch on acquire without claiming playback",
             "[audio][VoicePool]") {
  Ticket ticket;
  CHECK(!ticket.is_playing());
  CHECK(ticket.epoch() == 0U);

  const std::uint32_t first = ticket.try_acquire();
  REQUIRE(first != SoundId::invalid_epoch);
  CHECK(first == 1U);
  CHECK(ticket.epoch() == first);
  CHECK(!ticket.is_playing());

  const std::uint32_t second = ticket.try_acquire();
  REQUIRE(second != SoundId::invalid_epoch);
  CHECK(second == 2U);
  CHECK(ticket.epoch() == second);
  CHECK(!ticket.is_playing());
}

PF_TEST_CASE("Ticket start_playing claims playback once and preserves epoch",
             "[audio][Ticket]") {
  Ticket fresh;
  CHECK(fresh.start_playing());
  CHECK(fresh.is_playing());
  CHECK(fresh.epoch() == 0U);
  CHECK(!fresh.start_playing());
  CHECK(fresh.is_playing());
  CHECK(fresh.epoch() == 0U);

  Ticket ticket;
  const std::uint32_t epoch = ticket.try_acquire();
  REQUIRE(epoch != SoundId::invalid_epoch);
  CHECK(!ticket.is_playing());

  CHECK(ticket.start_playing());
  CHECK(ticket.is_playing());
  CHECK(ticket.epoch() == epoch);
  CHECK(!ticket.start_playing());
  CHECK(ticket.is_playing());
  CHECK(ticket.epoch() == epoch);
}

PF_TEST_CASE("Ticket mark_as_stopped_playing clears playback once and preserves epoch",
             "[audio][Ticket]") {
  Ticket ticket;
  CHECK(!ticket.mark_as_stopped_playing());
  CHECK(!ticket.is_playing());

  const std::uint32_t epoch = ticket.try_acquire();
  REQUIRE(epoch != SoundId::invalid_epoch);
  CHECK(!ticket.mark_as_stopped_playing());
  CHECK(ticket.epoch() == epoch);

  REQUIRE(ticket.start_playing());
  CHECK(ticket.mark_as_stopped_playing());
  CHECK(!ticket.is_playing());
  CHECK(ticket.epoch() == epoch);
  CHECK(!ticket.mark_as_stopped_playing());
  CHECK(ticket.epoch() == epoch);
}

PF_TEST_CASE("Ticket playback flags interoperate with release and try_acquire",
             "[audio][Ticket]") {
  Ticket ticket;
  const std::uint32_t first = ticket.try_acquire();
  REQUIRE(first != SoundId::invalid_epoch);

  REQUIRE(ticket.start_playing());
  CHECK(!ticket.release(first));
  REQUIRE_PF_REQUIRE_FAIL(ticket.try_acquire());
  CHECK(ticket.is_playing());
  CHECK(ticket.epoch() == first);
  REQUIRE(ticket.mark_as_stopped_playing());

  REQUIRE(ticket.release(first));
  CHECK(ticket.epoch() == first + 1U);
  CHECK(!ticket.release(first));

  const std::uint32_t second = ticket.try_acquire();
  CHECK(second == first + 2U);
  REQUIRE(ticket.start_playing());
  CHECK(ticket.epoch() == second);
  REQUIRE(ticket.mark_as_stopped_playing());
  CHECK(!ticket.is_playing());
  CHECK(ticket.epoch() == second);
}

PF_TEST_CASE("Ticket concurrent playback toggles preserve release epoch bumps",
             "[audio][Ticket]") {
  constexpr std::size_t playback_iterations = 10000;
  Ticket ticket;
  const std::uint32_t initial = ticket.try_acquire();
  REQUIRE(initial != SoundId::invalid_epoch);

  std::atomic<std::size_t> starts{0};
  std::atomic<std::size_t> stops{0};
  std::atomic<std::size_t> bumps{0};
  std::atomic<bool> stop_releaser{false};

  std::thread audio_thread([&] {
    for (std::size_t i = 0; i < playback_iterations; ++i) {
      if (i == playback_iterations / 2) {
        while (bumps.load(std::memory_order::acquire) == 0U) {
          std::this_thread::yield();
        }
      }
      if (ticket.start_playing()) starts.fetch_add(1, std::memory_order::relaxed);
      if (ticket.mark_as_stopped_playing())
        stops.fetch_add(1, std::memory_order::relaxed);
    }
    stop_releaser.store(true, std::memory_order::release);
  });

  std::thread owner_thread([&] {
    while (!stop_releaser.load(std::memory_order::acquire)) {
      if (ticket.release(ticket.epoch())) {
        bumps.fetch_add(1, std::memory_order::relaxed);
      }
    }
  });

  audio_thread.join();
  owner_thread.join();

  CHECK(starts.load() == playback_iterations);
  CHECK(stops.load() == playback_iterations);
  CHECK(bumps.load() > 0U);
  CHECK(ticket.epoch() == initial + static_cast<std::uint32_t>(bumps.load()));
  CHECK(!ticket.is_playing());
}

PF_TEST_CASE("Ticket release validates epoch and bumps it", "[audio][VoicePool]") {
  Ticket ticket;
  const std::uint32_t first = ticket.try_acquire();
  REQUIRE(first != SoundId::invalid_epoch);
  CHECK(!ticket.release(0U));
  CHECK(ticket.epoch() == first);

  REQUIRE(ticket.release(first));
  CHECK(ticket.epoch() == first + 1U);
  CHECK(!ticket.release(first));

  const std::uint32_t second = ticket.try_acquire();
  CHECK(second == first + 2U);
}

PF_TEST_CASE("VoicePool acquires all slots and reuses released slots with new epochs",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);

  std::vector<SoundId> ids;
  for (std::size_t i = 0; i < pool_capacity; ++i) {
    const SoundId id = pool.acquire();
    REQUIRE(!id.is_null());
    CHECK(id.slot == i);
    CHECK(id.epoch == 1U);
    ids.push_back(id);
  }
  CHECK(pool.acquire().is_null());
  CHECK(pool.acquire() == SoundId{SoundId::invalid_slot, SoundId::invalid_epoch});

  CHECK(!pool.release(SoundId{.slot = 0U, .epoch = 999U}));
  CHECK(pool.acquire().is_null());

  CHECK(pool.release(ids[0]));
  const SoundId reused = pool.acquire();
  REQUIRE(!reused.is_null());
  CHECK(reused.slot == 0U);
  CHECK(reused.epoch == 3U);
  CHECK(pool.acquire().is_null());

  CHECK(!pool.release(ids[0]));
  CHECK(pool.acquire().is_null());

  CHECK(pool.release(reused));
  const SoundId reused_again = pool.acquire();
  REQUIRE(!reused_again.is_null());
  CHECK(reused_again.slot == 0U);
  CHECK(reused_again.epoch == 5U);
  CHECK(pool.acquire().is_null());
}

PF_TEST_CASE("VoicePool derives record geometry from caller-provided storage",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  const SoundId id = pool.acquire();
  REQUIRE(!id.is_null());
  CHECK(id.slot == 0U);

  CHECK(pool.capacity() == pool_capacity);
  CHECK(pool.frames_per_slot() == frames_per_slot);
  CHECK(pool.frame_bytes() == frame_bytes);
  CHECK(pool.frame_bytes_per_slot() == frames_per_slot * frame_bytes);
  CHECK(pool.stride() == PF_CACHE_LINE_SIZE + frames_per_slot * frame_bytes);
  CHECK(pool.stride() * pool_capacity == storage.bytes.size());

  REQUIRE_PF_REQUIRE_FAIL(VoicePool(storage.buffer(), 3, frames_per_slot, frame_bytes));
  REQUIRE_PF_REQUIRE_FAIL(VoicePool(pf::Buffer::null(), pool_capacity, 1U, 1U));
  REQUIRE_PF_REQUIRE_FAIL(
      VoicePool(pf::Buffer::from(storage.bytes), pool_capacity, 0U, frame_bytes));
  REQUIRE_PF_REQUIRE_FAIL(
      VoicePool(pf::Buffer::from(storage.bytes), pool_capacity, frames_per_slot, 0U));
  REQUIRE_PF_REQUIRE_FAIL(VoicePool(
      pf::Buffer::from(storage.bytes), 2U * pool_capacity, frames_per_slot, frame_bytes));
  REQUIRE_PF_REQUIRE_FAIL(
      VoicePool(pf::Buffer::from(storage.bytes.data() + 1U, storage.bytes.size() - 1U),
                pool_capacity,
                frames_per_slot,
                frame_bytes));
}

PF_TEST_CASE("VoicePool concurrent acquires return unique slots", "[audio][VoicePool]") {
  constexpr std::size_t thread_count = 4;
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);

  std::array<std::vector<SoundId>, thread_count> acquired{};
  std::array<std::thread, thread_count> threads{};
  for (std::size_t t = 0; t < thread_count; ++t) {
    threads[t] = std::thread([&, t] {
      for (;;) {
        const SoundId id = pool.acquire();
        if (id.is_null()) break;
        acquired[t].push_back(id);
      }
    });
  }
  for (auto& thread : threads)
    thread.join();

  std::array<bool, pool_capacity> seen_slots{};
  std::size_t total = 0;
  for (const auto& ids : acquired) {
    for (const auto& id : ids) {
      REQUIRE(id.slot < pool_capacity);
      CHECK(!seen_slots[id.slot]);
      seen_slots[id.slot] = true;
      CHECK(id.epoch == 1U);
      ++total;
    }
  }
  CHECK(total == pool_capacity);
}

PF_TEST_CASE("VoicePool concurrent acquire/release churn keeps handles unique",
             "[audio][VoicePool]") {
  constexpr std::size_t thread_count = 4;
  constexpr std::size_t iterations = 500;
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);

  std::atomic<std::size_t> failures{0};
  std::atomic<std::size_t> successes{0};
  std::array<std::thread, thread_count> threads{};
  for (std::size_t t = 0; t < thread_count; ++t) {
    threads[t] = std::thread([&] {
      for (std::size_t i = 0; i < iterations; ++i) {
        const SoundId id = pool.acquire();
        if (id.is_null()) continue;
        if (id.slot >= pool_capacity || id.epoch == 0U || !pool.release(id)) {
          failures.fetch_add(1, std::memory_order::relaxed);
        } else {
          successes.fetch_add(1, std::memory_order::relaxed);
        }
      }
    });
  }
  for (auto& thread : threads)
    thread.join();

  CHECK(failures.load() == 0U);
  CHECK(successes.load() > 0U);
}

PF_TEST_CASE("VoicePool slots expose read-only voice properties", "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  const SoundId id = pool.acquire();
  REQUIRE(!id.is_null());

  const VoicePool& const_pool = pool;
  static_assert(std::is_same_v<decltype(const_pool.slot(id)), const VoiceSlot*>);
  const VoiceSlot* slot = const_pool.slot(id);
  REQUIRE(slot != nullptr);
  CHECK(slot->voice.data == storage.bytes.data() + PF_CACHE_LINE_SIZE);
  CHECK(slot->voice.frame_count == 0U);
  CHECK(slot->voice.current_frame == 0U);
  CHECK(slot->voice.gain == 1.0F);
  CHECK(!slot->voice.looping);
}

PF_TEST_CASE("VoicePool slot voice writes are visible through a const slot",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  const SoundId id = pool.acquire();
  REQUIRE(!id.is_null());

  static_assert(std::is_same_v<decltype(pool.slot(id)), VoiceSlot*>);
  Voice* voice = &pool.slot(id)->voice;
  voice->frame_count = 4800U;
  voice->current_frame = 120U;
  voice->gain = 0.5F;
  voice->looping = true;

  const VoiceSlot* view = std::as_const(pool).slot(id);
  REQUIRE(view != nullptr);
  CHECK(view->voice.data == voice->data);
  CHECK(view->voice.frame_count == 4800U);
  CHECK(view->voice.current_frame == 120U);
  CHECK(view->voice.gain == 0.5F);
  CHECK(view->voice.looping);
}

PF_TEST_CASE("VoicePool slot returns nullptr on stale epochs", "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  const SoundId id = pool.acquire();
  REQUIRE(!id.is_null());

  CHECK(pool.slot(SoundId{.slot = id.slot, .epoch = 0U}) == nullptr);

  REQUIRE(pool.release(id));
  const SoundId reused = pool.acquire();
  REQUIRE(!reused.is_null());
  CHECK(reused.epoch != id.epoch);

  CHECK(pool.slot(id) == nullptr);
  const VoiceSlot* reused_slot = pool.slot(reused);
  REQUIRE(reused_slot != nullptr);
  CHECK(reused_slot->voice.gain == 1.0F);
}

PF_TEST_CASE("VoicePool slot requires in-range slots", "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);

  const SoundId out_of_range{.slot = pool_capacity, .epoch = 1U};
  REQUIRE_PF_REQUIRE_FAIL(pool.slot(out_of_range));

  const SoundId max_slot{.slot = SoundId::invalid_slot, .epoch = 1U};
  REQUIRE_PF_REQUIRE_FAIL(pool.slot(max_slot));
}

PF_TEST_CASE("each voice slot owns distinct frame data immediately behind it",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);

  std::vector<SoundId> ids;
  for (std::size_t i = 0; i < pool_capacity; ++i) {
    const SoundId id = pool.acquire();
    REQUIRE(!id.is_null());
    ids.push_back(id);
  }

  for (const auto& id : ids) {
    std::byte* const expected =
        storage.bytes.data() + id.slot * pool.stride() + PF_CACHE_LINE_SIZE;
    CHECK(pool.slot(id)->voice.data == expected);
    CHECK(std::as_const(pool).slot(id)->voice.data == expected);
    CHECK(pool.frame_data(id).size() == frames_per_slot * frame_bytes);
    CHECK(pf::pointer_cast<std::uintptr_t>(expected) % alignof(StereoF32) == 0U);

    const auto frames = pool.frame_span<PcmFormat::Type::F32, 2>(id);
    REQUIRE(frames.size() == frames_per_slot);
    for (std::size_t frame = 0; frame < frames.size(); ++frame) {
      for (std::uint32_t ch = 0; ch < StereoF32::channel_count; ++ch) {
        frames[frame][ch] = static_cast<float>(id.slot * 1000U + frame * 16U + ch + 1U);
      }
    }
  }

  for (const auto& id : ids) {
    const auto frames = pool.frame_span<PcmFormat::Type::F32, 2>(id);
    for (std::size_t frame = 0; frame < frames.size(); ++frame) {
      for (std::uint32_t ch = 0; ch < StereoF32::channel_count; ++ch) {
        CHECK(frames[frame][ch] ==
              static_cast<float>(id.slot * 1000U + frame * 16U + ch + 1U));
      }
    }
    REQUIRE(pool.release(id));
  }
}

PF_TEST_CASE("frame storage rounds capacity to cache lines and checks epochs",
             "[audio][VoicePool]") {
  constexpr std::size_t slots = 4;
  constexpr std::size_t frames = 3;
  constexpr std::size_t bytes = 12;
  constexpr std::size_t expected_stride = 2U * PF_CACHE_LINE_SIZE;
  static_assert(VoicePool::required_storage_size(slots, frames, bytes) ==
                slots * expected_stride);

  alignas(PF_CACHE_LINE_SIZE) std::array<std::byte, slots * expected_stride>
      bytes_storage{};
  VoicePool pool(pf::Buffer::from(bytes_storage), slots, frames, bytes);
  const SoundId id = pool.acquire();
  REQUIRE(!id.is_null());

  CHECK(pool.stride() == expected_stride);
  CHECK(pool.frame_bytes_per_slot() == frames * bytes);
  CHECK(pool.frame_data(id).size() == frames * bytes);
  CHECK(pool.frame_span<PcmFormat::Type::F32, 3>(id).size() == frames);

  const SoundId stale{.slot = id.slot, .epoch = 0U};
  const SoundId out_of_range{.slot = slots, .epoch = 1U};
  REQUIRE_PF_REQUIRE_FAIL(pool.frame_data(stale));
  REQUIRE_PF_REQUIRE_FAIL(pool.frame_data(out_of_range));
  REQUIRE_PF_REQUIRE_FAIL((pool.frame_span<PcmFormat::Type::F32, 3>(stale)));
  REQUIRE_PF_REQUIRE_FAIL((pool.frame_span<PcmFormat::Type::F32, 4>(id)));
}

// The playing bit has no public setter, so the !is_playing() requirement in
// frame_data() is not reachable as a failure through the public API.

PF_TEST_CASE("AudioThreadContext inserts slots at the head of the active list",
             "[audio][Engine]") {
  AudioThreadHarness h;
  check_active_list(h.ctx, h.pool, {});

  h.play(2U);
  check_active_list(h.ctx, h.pool, {2U});

  h.play(5U);
  check_active_list(h.ctx, h.pool, {5U, 2U});

  h.play(1U);
  check_active_list(h.ctx, h.pool, {1U, 5U, 2U});
}

PF_TEST_CASE("AudioThreadContext removes the only active slot", "[audio][Engine]") {
  AudioThreadHarness h;

  h.play(3U);
  h.stop(3U);
  check_active_list(h.ctx, h.pool, {});

  h.play(4U);
  check_active_list(h.ctx, h.pool, {4U});
}

PF_TEST_CASE("AudioThreadContext removes the active list head", "[audio][Engine]") {
  AudioThreadHarness h;

  h.play(2U);
  h.play(5U);
  h.play(1U);

  h.stop(1U);
  check_active_list(h.ctx, h.pool, {5U, 2U});

  h.stop(5U);
  check_active_list(h.ctx, h.pool, {2U});

  h.stop(2U);
  check_active_list(h.ctx, h.pool, {});
}

PF_TEST_CASE("AudioThreadContext removes a middle active slot", "[audio][Engine]") {
  AudioThreadHarness h;

  h.play(2U);
  h.play(5U);
  h.play(1U);

  h.stop(5U);
  check_active_list(h.ctx, h.pool, {1U, 2U});
}

PF_TEST_CASE("AudioThreadContext removes the active list tail", "[audio][Engine]") {
  AudioThreadHarness h;

  h.play(2U);
  h.play(5U);
  h.play(1U);

  h.stop(2U);
  check_active_list(h.ctx, h.pool, {1U, 5U});
}

PF_TEST_CASE("AudioThreadContext applies voice and global commands", "[audio][Engine]") {
  AudioThreadHarness h;
  CHECK(h.ctx.global_gain() == 1.0F);

  Command global_gain = make_command(CommandType::SetGlobalGain, h.ids[3]);
  global_gain.set_global_gain.gain = 0.5F;
  h.ctx.process_command(h.pool, global_gain);
  CHECK(h.ctx.global_gain() == 0.5F);
  check_active_list(h.ctx, h.pool, {});

  Command set_gain = make_command(CommandType::SetGain, h.ids[3]);
  set_gain.set_gain.gain = 0.25F;
  h.ctx.process_command(h.pool, set_gain);

  Command seek = make_command(CommandType::Seek, h.ids[3]);
  seek.seek.frame = 120U;
  h.ctx.process_command(h.pool, seek);

  Command set_looping = make_command(CommandType::SetLooping, h.ids[3]);
  set_looping.set_looping.looping = true;
  h.ctx.process_command(h.pool, set_looping);

  VoiceSlot* const slot = active_slot(h.pool, 3U);
  CHECK(slot->voice.gain == 0.25F);
  CHECK(slot->voice.current_frame == 120U);
  CHECK(slot->voice.looping);
  check_active_list(h.ctx, h.pool, {});

  h.ctx.process_command(
      h.pool, make_command(CommandType::Play, SoundId{.slot = 3U, .epoch = 0U}));
  check_active_list(h.ctx, h.pool, {});
  CHECK(!slot->is_playing());
}

PF_TEST_CASE("AudioThreadContext Play starts at a non-zero frame and defaults to zero",
             "[audio][Engine]") {
  AudioThreadHarness h;
  VoiceSlot* const slot = active_slot(h.pool, 0U);
  const std::array<StereoF32, frames_per_slot> src{StereoF32{{{0.1F, -0.1F}}},
                                                   StereoF32{{{0.2F, -0.2F}}},
                                                   StereoF32{{{0.3F, -0.3F}}},
                                                   StereoF32{{{0.4F, -0.4F}}},
                                                   StereoF32{{{0.5F, -0.5F}}},
                                                   StereoF32{{{0.6F, -0.6F}}},
                                                   StereoF32{{{0.7F, -0.7F}}},
                                                   StereoF32{{{0.8F, -0.8F}}}};
  write_frames(slot, src);

  const PcmFormat format{.type = PcmFormat::Type::F32, .channels = 2U};
  activate_voice(h, 0U, src.size(), 1.0F, false, 3U);
  CHECK(slot->voice.current_frame == 3U);
  CHECK(slot->status(h.ids[0].epoch) == SoundStatus::Playing);
  check_active_list(h.ctx, h.pool, {0U});

  alignas(StereoF32) std::array<std::byte, StereoF32::size_in_bytes * 3U> first_bytes{};
  h.ctx.mix_all(h.pool, format, pf::Buffer::from(first_bytes));
  const auto* const first = pf::pointer_cast<const StereoF32*>(first_bytes.data());
  for (std::size_t i = 0; i < 3U; ++i)
    CHECK(first[i] == src[3U + i]);
  CHECK(slot->voice.current_frame == 6U);
  CHECK(slot->is_playing());
  check_active_list(h.ctx, h.pool, {0U});

  h.play(0U, 0U);
  CHECK(slot->voice.current_frame == 6U);

  alignas(StereoF32) std::array<std::byte, StereoF32::size_in_bytes * 3U> tail_bytes{};
  tail_bytes.fill(std::byte{0xFF});
  h.ctx.mix_all(h.pool, format, pf::Buffer::from(tail_bytes));
  const auto* const tail = pf::pointer_cast<const StereoF32*>(tail_bytes.data());
  CHECK(tail[0] == src[6U]);
  CHECK(tail[1] == src[7U]);
  CHECK(tail[2] == StereoF32{});
  CHECK(slot->voice.current_frame == 8U);
  CHECK(slot->status(h.ids[0].epoch) == SoundStatus::NotPlaying);
  check_active_list(h.ctx, h.pool, {});

  activate_voice(h, 0U, src.size());
  CHECK(slot->voice.current_frame == 0U);
  CHECK(slot->status(h.ids[0].epoch) == SoundStatus::Playing);
  check_active_list(h.ctx, h.pool, {0U});
  alignas(StereoF32) std::array<std::byte, StereoF32::size_in_bytes> zero_bytes{};
  zero_bytes.fill(std::byte{0xFF});
  h.ctx.mix_all(h.pool, format, pf::Buffer::from(zero_bytes));
  CHECK(pf::pointer_cast<const StereoF32*>(zero_bytes.data())[0] == src[0]);
}

PF_TEST_CASE("AudioThreadContext Play honors start_frame for looping voices",
             "[audio][Engine]") {
  const std::array<StereoF32, 4> src{StereoF32{{{0.25F, -0.25F}}},
                                     StereoF32{{{0.5F, -0.5F}}},
                                     StereoF32{{{0.75F, -0.75F}}},
                                     StereoF32{{{1.0F, -1.0F}}}};
  const PcmFormat format{.type = PcmFormat::Type::F32, .channels = 2U};

  for (const std::uint64_t start_frame : {2U, 4U, 6U}) {
    AudioThreadHarness h;
    VoiceSlot* const slot = active_slot(h.pool, 0U);
    write_frames(slot, src);
    activate_voice(h, 0U, src.size(), 1.0F, true, start_frame);
    CHECK(slot->is_playing());
    check_active_list(h.ctx, h.pool, {0U});

    alignas(StereoF32) std::array<std::byte, StereoF32::size_in_bytes * 5U> bytes{};
    h.ctx.mix_all(h.pool, format, pf::Buffer::from(bytes));
    const auto* const output = pf::pointer_cast<const StereoF32*>(bytes.data());
    const std::size_t offset =
        start_frame < src.size() ? static_cast<std::size_t>(start_frame) : 0U;
    for (std::size_t i = 0; i < 5U; ++i)
      CHECK(output[i] == src[(offset + i) % src.size()]);
    CHECK(slot->voice.current_frame == (offset + 5U) % src.size());
    CHECK(slot->is_playing());
    check_active_list(h.ctx, h.pool, {0U});
  }
}

PF_TEST_CASE("AudioThreadContext Play stops non-looping voices past frame_count",
             "[audio][Engine]") {
  const std::array<StereoF32, 4> src{StereoF32{{{0.25F, -0.25F}}},
                                     StereoF32{{{0.5F, -0.5F}}},
                                     StereoF32{{{0.75F, -0.75F}}},
                                     StereoF32{{{1.0F, -1.0F}}}};
  const PcmFormat format{.type = PcmFormat::Type::F32, .channels = 2U};

  for (const std::uint64_t start_frame : {4U, 7U}) {
    AudioThreadHarness h;
    VoiceSlot* const slot = active_slot(h.pool, 0U);
    write_frames(slot, src);
    activate_voice(h, 0U, src.size(), 1.0F, false, start_frame);
    CHECK(slot->is_playing());
    check_active_list(h.ctx, h.pool, {0U});

    alignas(StereoF32) std::array<std::byte, StereoF32::size_in_bytes * 2U> bytes{};
    bytes.fill(std::byte{0xFF});
    h.ctx.mix_all(h.pool, format, pf::Buffer::from(bytes));
    const auto* const output = pf::pointer_cast<const StereoF32*>(bytes.data());
    CHECK(output[0] == StereoF32{});
    CHECK(output[1] == StereoF32{});
    CHECK(slot->voice.current_frame == start_frame);
    CHECK(slot->status(h.ids[0].epoch) == SoundStatus::NotPlaying);
    check_active_list(h.ctx, h.pool, {});
  }
}

PF_TEST_CASE("AudioThreadContext Release stops an active voice and frees its slot",
             "[audio][Engine]") {
  AudioThreadHarness h;
  h.play(2U);
  h.play(5U);
  h.play(1U);
  check_active_list(h.ctx, h.pool, {1U, 5U, 2U});

  const SoundId released = h.ids[5];
  h.ctx.process_command(h.pool, make_command(CommandType::Release, released));
  check_active_list(h.ctx, h.pool, {1U, 2U});
  CHECK(active_slot(h.pool, 5U)->status(released.epoch) == SoundStatus::Expired);
  CHECK(h.pool.slot(released) == nullptr);

  const SoundId reused = h.pool.acquire();
  REQUIRE(!reused.is_null());
  CHECK(reused.slot == 5U);
  CHECK(reused.epoch != released.epoch);
  CHECK(active_slot(h.pool, 5U)->status(reused.epoch) == SoundStatus::NotPlaying);
}

PF_TEST_CASE("AudioThreadContext Release handles active list head and tail",
             "[audio][Engine]") {
  AudioThreadHarness h;
  h.play(0U);
  h.play(2U);
  h.play(4U);
  check_active_list(h.ctx, h.pool, {4U, 2U, 0U});

  h.ctx.process_command(h.pool, make_command(CommandType::Release, h.ids[4]));
  check_active_list(h.ctx, h.pool, {2U, 0U});
  h.ctx.process_command(h.pool, make_command(CommandType::Release, h.ids[0]));
  check_active_list(h.ctx, h.pool, {2U});
  CHECK(active_slot(h.pool, 2U)->is_playing());
}

PF_TEST_CASE("AudioThreadContext Release frees an idle voice and ignores stale handles",
             "[audio][Engine]") {
  AudioThreadHarness h;
  const SoundId released = h.ids[3];
  h.ctx.process_command(h.pool, make_command(CommandType::Release, released));
  CHECK(h.pool.slot(released) == nullptr);

  const SoundId reused = h.pool.acquire();
  REQUIRE(reused.slot == 3U);
  CHECK(reused.epoch != released.epoch);

  h.ctx.process_command(h.pool, make_command(CommandType::Play, released));
  check_active_list(h.ctx, h.pool, {});
  h.ctx.process_command(h.pool, make_command(CommandType::Release, released));
  CHECK(h.pool.slot(reused) != nullptr);
  CHECK(active_slot(h.pool, 3U)->status(reused.epoch) == SoundStatus::NotPlaying);

  h.ctx.process_command(h.pool, make_command(CommandType::Play, reused));
  check_active_list(h.ctx, h.pool, {3U});
  h.ctx.process_command(h.pool, make_command(CommandType::Release, reused));
  check_active_list(h.ctx, h.pool, {});
  CHECK(h.pool.slot(reused) == nullptr);

  h.ctx.process_command(h.pool, make_command(CommandType::Release, reused));
  const SoundId after_double_release = h.pool.acquire();
  CHECK(after_double_release.slot == 3U);
  CHECK(h.pool.acquire().is_null());
}

PF_TEST_CASE("AudioThreadContext mixes one voice with voice and global gain",
             "[audio][Engine]") {
  AudioThreadHarness h;
  h.ctx.set_global_gain(0.5F);
  VoiceSlot* const slot = active_slot(h.pool, 0U);
  activate_voice(h, 0U, 6U, 0.5F);

  std::array<StereoF32, 6> src{};
  for (auto& frame : src)
    frame = StereoF32{{{0.4F, -0.8F}}};
  write_frames(slot, src);

  std::array<StereoF32, 4> output{};
  for (auto& frame : output)
    frame = StereoF32{{{0.1F, 0.2F}}};
  CHECK(h.ctx.mix_into(h.pool, slot, std::span<StereoF32>(output)) ==
        SoundId::invalid_slot);

  for (const auto& frame : output) {
    CHECK(frame[0] == Catch::Approx(0.2F).margin(1e-6F));
    CHECK(frame[1] == Catch::Approx(0.0F).margin(1e-6F));
  }
  CHECK(slot->voice.current_frame == 4U);
  CHECK(slot->is_playing());
  CHECK(h.ctx.head() == 0U);
}

PF_TEST_CASE("AudioThreadContext loops voice frames until output is filled",
             "[audio][Engine]") {
  AudioThreadHarness h;
  VoiceSlot* const slot = active_slot(h.pool, 0U);
  activate_voice(h, 0U, 4U, 1.0F, true);

  const std::array<StereoF32, 4> src{StereoF32{{{0.25F, -0.25F}}},
                                     StereoF32{{{0.5F, -0.5F}}},
                                     StereoF32{{{0.75F, -0.75F}}},
                                     StereoF32{{{1.0F, -1.0F}}}};
  write_frames(slot, src);

  std::array<StereoF32, 6> output{};
  CHECK(h.ctx.mix_into(h.pool, slot, std::span<StereoF32>(output)) ==
        SoundId::invalid_slot);
  for (std::size_t i = 0; i < output.size(); ++i) {
    CHECK(output[i] == src[i % src.size()]);
  }
  CHECK(slot->voice.current_frame == 2U);
  CHECK(slot->is_playing());
  CHECK(h.ctx.head() == 0U);
}

PF_TEST_CASE("AudioThreadContext stops and unlinks voices at end of source",
             "[audio][Engine]") {
  AudioThreadHarness h;
  activate_voice(h, 1U, 8U);
  activate_voice(h, 0U, 4U);
  check_active_list(h.ctx, h.pool, {0U, 1U});

  VoiceSlot* const slot = active_slot(h.pool, 0U);
  const std::array<StereoF32, 4> src{StereoF32{{{0.25F, -0.25F}}},
                                     StereoF32{{{0.5F, -0.5F}}},
                                     StereoF32{{{0.75F, -0.75F}}},
                                     StereoF32{{{1.0F, -1.0F}}}};
  write_frames(slot, src);

  std::array<StereoF32, 6> output{};
  CHECK(h.ctx.mix_into(h.pool, slot, std::span<StereoF32>(output)) == 1U);
  for (std::size_t i = 0; i < src.size(); ++i)
    CHECK(output[i] == src[i]);
  for (std::size_t i = src.size(); i < output.size(); ++i) {
    CHECK(output[i] == StereoF32{});
  }
  CHECK(!slot->is_playing());
  CHECK(h.ctx.head() == 1U);
  check_active_list(h.ctx, h.pool, {1U});
}

PF_TEST_CASE("AudioThreadContext returns the next active slot while playing",
             "[audio][Engine]") {
  AudioThreadHarness h;
  activate_voice(h, 1U, 8U);
  activate_voice(h, 0U, 8U);

  VoiceSlot* const slot = active_slot(h.pool, 0U);
  std::array<StereoF32, 2> output{};
  CHECK(h.ctx.mix_into(h.pool, slot, std::span<StereoF32>(output)) == 1U);
  CHECK(slot->is_playing());
  CHECK(slot->voice.current_frame == 2U);
  check_active_list(h.ctx, h.pool, {0U, 1U});
}

PF_TEST_CASE("AudioThreadContext stops zero-frame voices and clamps gain",
             "[audio][Engine]") {
  AudioThreadHarness h;
  VoiceSlot* const slot = active_slot(h.pool, 0U);
  activate_voice(h, 0U, 1U, 2.0F);
  write_frames(slot, std::array<StereoF32, 1>{StereoF32{{{0.8F, -0.8F}}}});

  std::array<StereoF32, 1> output{};
  CHECK(h.ctx.mix_into(h.pool, slot, std::span<StereoF32>(output)) ==
        SoundId::invalid_slot);
  CHECK(output[0] == StereoF32{{{1.0F, -1.0F}}});
  CHECK(!slot->is_playing());
  CHECK(h.ctx.head() == SoundId::invalid_slot);

  activate_voice(h, 0U, 0U, 1.0F, true);
  output[0] = StereoF32{};
  CHECK(h.ctx.mix_into(h.pool, slot, std::span<StereoF32>(output)) ==
        SoundId::invalid_slot);
  CHECK(output[0] == StereoF32{});
  CHECK(!slot->is_playing());
  CHECK(h.ctx.head() == SoundId::invalid_slot);
}

PF_TEST_CASE("AudioThreadContext mix_into rejects null slots and overlarge sources",
             "[audio][Engine]") {
  AudioThreadHarness h;
  VoiceSlot* const slot = active_slot(h.pool, 0U);
  const std::uint64_t max_frames =
      h.pool.frame_bytes_per_slot() / StereoF32::size_in_bytes;
  activate_voice(h, 0U, max_frames + 1U);
  std::array<StereoF32, 2> output{};

  REQUIRE_PF_REQUIRE_FAIL(
      (h.ctx.mix_into<PcmFormat::Type::F32, 2>(h.pool, nullptr, output)));
  REQUIRE_PF_REQUIRE_FAIL(h.ctx.mix_into(h.pool, slot, std::span<StereoF32>(output)));

  h.stop(0U);
  REQUIRE_PF_REQUIRE_FAIL(h.ctx.mix_into(h.pool, slot, std::span<StereoF32>(output)));
}

PF_TEST_CASE("AudioThreadContext mix_into handles integer frames and empty output",
             "[audio][Engine]") {
  using StereoS16 = PcmFrame<PcmFormat::Type::S16, 2>;
  AudioThreadHarness h;
  h.ctx.set_global_gain(0.5F);
  VoiceSlot* const slot = active_slot(h.pool, 0U);
  activate_voice(h, 0U, 2U, 0.5F);

  const std::array<StereoS16, 2> src{StereoS16{{{1000, -1000}}},
                                     StereoS16{{{2000, -2000}}}};
  StereoS16* const data = pf::pointer_cast<StereoS16*>(slot->voice.data);
  for (std::size_t i = 0; i < src.size(); ++i)
    data[i] = src[i];

  std::array<StereoS16, 2> output{};
  CHECK(h.ctx.mix_into(h.pool, slot, std::span<StereoS16>(output)) ==
        SoundId::invalid_slot);
  CHECK(output[0] == StereoS16{{{250, -250}}});
  CHECK(output[1] == StereoS16{{{500, -500}}});
  CHECK(!slot->is_playing());
  CHECK(h.ctx.head() == SoundId::invalid_slot);

  activate_voice(h, 0U, 0U);
  CHECK(h.ctx.mix_into(h.pool, slot, std::span<StereoS16>()) == SoundId::invalid_slot);
  CHECK(!slot->is_playing());
  CHECK(h.ctx.head() == SoundId::invalid_slot);
}

PF_TEST_CASE("AudioThreadContext stops a middle active slot via mix_into",
             "[audio][Engine]") {
  AudioThreadHarness h;
  activate_voice(h, 1U, 8U);
  activate_voice(h, 0U, 2U);
  activate_voice(h, 2U, 8U);
  check_active_list(h.ctx, h.pool, {2U, 0U, 1U});

  VoiceSlot* const slot = active_slot(h.pool, 0U);
  std::array<StereoF32, 2> output{};
  CHECK(h.ctx.mix_into(h.pool, slot, std::span<StereoF32>(output)) == 1U);
  CHECK(!slot->is_playing());
  check_active_list(h.ctx, h.pool, {2U, 1U});
}

PF_TEST_CASE("AudioThreadContext accumulates F32 voices unclipped until the last slot",
             "[audio][Engine]") {
  AudioThreadHarness h;
  activate_voice(h, 1U, 1U);
  activate_voice(h, 0U, 1U);
  check_active_list(h.ctx, h.pool, {0U, 1U});

  write_frames(active_slot(h.pool, 0U),
               std::array<StereoF32, 1>{StereoF32{{{0.8F, -0.8F}}}});
  write_frames(active_slot(h.pool, 1U),
               std::array<StereoF32, 1>{StereoF32{{{-0.8F, 0.8F}}}});

  std::array<StereoF32, 1> output{StereoF32{{{0.5F, -0.5F}}}};
  CHECK(h.ctx.mix_into(h.pool, active_slot(h.pool, 0U), std::span<StereoF32>(output)) ==
        1U);
  CHECK(output[0][0] == Catch::Approx(1.3F).margin(1e-6F));
  CHECK(output[0][1] == Catch::Approx(-1.3F).margin(1e-6F));

  CHECK(h.ctx.mix_into(h.pool, active_slot(h.pool, 1U), std::span<StereoF32>(output)) ==
        SoundId::invalid_slot);
  CHECK(output[0][0] == Catch::Approx(0.5F).margin(1e-6F));
  CHECK(output[0][1] == Catch::Approx(-0.5F).margin(1e-6F));
}

PF_TEST_CASE("AudioThreadContext mix_all plays every active voice from silence",
             "[audio][Engine]") {
  AudioThreadHarness h;
  activate_voice(h, 1U, 1U);
  activate_voice(h, 0U, 1U);
  check_active_list(h.ctx, h.pool, {0U, 1U});

  write_frames(active_slot(h.pool, 0U),
               std::array<StereoF32, 1>{StereoF32{{{0.8F, -0.8F}}}});
  write_frames(active_slot(h.pool, 1U),
               std::array<StereoF32, 1>{StereoF32{{{-0.3F, 0.3F}}}});

  alignas(StereoF32) std::array<std::byte, StereoF32::size_in_bytes * 2U> output_bytes;
  output_bytes.fill(std::byte{0xFF});
  const PcmFormat format{.type = PcmFormat::Type::F32, .channels = 2U};
  h.ctx.mix_all(h.pool, format, pf::Buffer::from(output_bytes));

  const auto* const frames = pf::pointer_cast<const StereoF32*>(output_bytes.data());
  CHECK(frames[0][0] == Catch::Approx(0.5F).margin(1e-6F));
  CHECK(frames[0][1] == Catch::Approx(-0.5F).margin(1e-6F));
  CHECK(frames[1] == StereoF32{});
  check_active_list(h.ctx, h.pool, {});
}

PF_TEST_CASE("AudioThreadContext mix_all initializes U8 silence and mixes S16 frames",
             "[audio][Engine]") {
  AudioThreadHarness h;
  std::array<std::byte, 2U * sizeof(std::uint8_t) * 2U> u8_bytes{};
  const PcmFormat u8{.type = PcmFormat::Type::U8, .channels = 2U};
  h.ctx.mix_all(h.pool, u8, pf::Buffer::from(u8_bytes));
  for (const std::byte byte : u8_bytes)
    CHECK(byte == std::byte{128});

  using StereoS16 = PcmFrame<PcmFormat::Type::S16, 2>;
  activate_voice(h, 2U, 1U);
  StereoS16* const data =
      pf::pointer_cast<StereoS16*>(active_slot(h.pool, 2U)->voice.data);
  data[0] = StereoS16{{{1000, -1000}}};

  alignas(StereoS16) std::array<std::byte, StereoS16::size_in_bytes * 2U> s16_bytes;
  s16_bytes.fill(std::byte{0xFF});
  const PcmFormat s16{.type = PcmFormat::Type::S16, .channels = 2U};
  h.ctx.mix_all(h.pool, s16, pf::Buffer::from(s16_bytes));

  const auto* const frames = pf::pointer_cast<const StereoS16*>(s16_bytes.data());
  CHECK(frames[0] == StereoS16{{{1000, -1000}}});
  CHECK(frames[1] == StereoS16{});
}

PF_TEST_CASE("AudioThreadContext mix_all rejects invalid formats and output sizes",
             "[audio][Engine]") {
  AudioThreadHarness h;
  std::array<std::byte, StereoF32::size_in_bytes> output_bytes{};
  REQUIRE_PF_REQUIRE_FAIL(
      h.ctx.mix_all(h.pool,
                    PcmFormat{.type = PcmFormat::Type::Unknown, .channels = 2U},
                    pf::Buffer::from(output_bytes)));
  REQUIRE_PF_REQUIRE_FAIL(
      h.ctx.mix_all(h.pool,
                    PcmFormat{.type = PcmFormat::Type::F32, .channels = 2U},
                    pf::Buffer::from(output_bytes.data(), output_bytes.size() - 1U)));

  alignas(StereoF32) std::array<std::byte, StereoF32::size_in_bytes + 1U>
      misaligned_bytes{};
  REQUIRE_PF_REQUIRE_FAIL(h.ctx.mix_all(
      h.pool,
      PcmFormat{.type = PcmFormat::Type::F32, .channels = 2U},
      pf::Buffer::from(misaligned_bytes.data() + 1U, StereoF32::size_in_bytes)));

  activate_voice(h, 0U, 2U);
  h.ctx.mix_all(h.pool,
                PcmFormat{.type = PcmFormat::Type::F32, .channels = 2U},
                pf::Buffer::null());
  CHECK(active_slot(h.pool, 0U)->is_playing());
  check_active_list(h.ctx, h.pool, {0U});
}

PF_TEST_CASE("Voice frame_span matches VoicePool frame_span for the same slot",
             "[audio][Voice]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  const auto id = pool.acquire();
  REQUIRE(!id.is_null());

  Voice& voice = pool.slot(id)->voice;
  voice.frame_count = frames_per_slot;
  for (std::size_t i = 0; i < frames_per_slot; ++i) {
    voice.frame_span<PcmFormat::Type::F32, 2>()[i] =
        StereoF32{{{static_cast<float>(i), -static_cast<float>(i)}}};
  }

  const auto frames = pool.frame_span<PcmFormat::Type::F32, 2>(id);
  REQUIRE(frames.size() == frames_per_slot);
  for (std::size_t i = 0; i < frames.size(); ++i) {
    CHECK(frames[i][0] == static_cast<float>(i));
    CHECK(frames[i][1] == -static_cast<float>(i));
  }
}

namespace {

struct EngineStorage {
  explicit EngineStorage(const pf::BufferSpec& spec)
    : m_size(spec.size), m_alignment(spec.alignment),
      m_data(static_cast<std::byte*>(
          ::operator new(spec.size, std::align_val_t{m_alignment}))) {
    std::memset(m_data, 0, m_size);
  }

  ~EngineStorage() { ::operator delete(m_data, std::align_val_t{m_alignment}); }

  EngineStorage(const EngineStorage&) = delete;
  EngineStorage&
  operator=(const EngineStorage&) = delete;

  [[nodiscard]] pf::Buffer
  buffer() PF_NOEXCEPT {
    return pf::Buffer::from(m_data, m_size);
  }

private:
  std::size_t m_size;
  std::size_t m_alignment;
  std::byte* m_data;
};

[[nodiscard]] EngineConfig
make_engine_config() {
  EngineConfig config;
  config.device =
      pf::audio::DeviceConfig{.format = {.type = PcmFormat::Type::F32, .channels = 2U},
                              .period_size_frames = 16U,
                              .null_backend = true};
  config.command_capacity = 128U;
  config.voice_capacity = 8U;
  config.frames_per_voice = 64U;
  return config;
}

void
noop_device_callback(DeviceHandle, void*, const void*, std::uint32_t, void*) {}

std::atomic<std::uint32_t> stream_refill_calls{0};
void* stream_refill_user_data{nullptr};

void
record_stream_refill(void* user_data) {
  stream_refill_calls.fetch_add(1, std::memory_order::relaxed);
  stream_refill_user_data = user_data;
}

} // namespace

PF_TEST_CASE("Engine constructs from EngineConfig and forwards device control",
             "[audio][Engine]") {
  const EngineConfig config = make_engine_config();
  const pf::BufferSpec spec = Engine::buffer_spec(config);
  CHECK(spec.alignment == static_cast<std::size_t>(PF_CACHE_LINE_SIZE));
  CHECK(spec.size > 0U);

  EngineStorage storage(spec);
  Engine engine(config, storage.buffer());
  CHECK_FALSE(engine.is_started());
  CHECK(engine.format() == config.device.format);
  CHECK(Engine::audio_callback_for_test() != nullptr);

  engine.start();
  CHECK(engine.is_started());
  engine.stop();
  CHECK_FALSE(engine.is_started());
}

PF_TEST_CASE("Engine rejects invalid storage, callback config and short voice slots",
             "[audio][Engine]") {
  const EngineConfig config = make_engine_config();
  const pf::BufferSpec spec = Engine::buffer_spec(config);
  EngineStorage storage(spec);

  REQUIRE_PF_REQUIRE_FAIL(Engine(config, pf::Buffer::null()));
  REQUIRE_PF_REQUIRE_FAIL(
      Engine(config, pf::Buffer::from(storage.buffer().data, spec.size - 1U)));
  REQUIRE_PF_REQUIRE_FAIL(
      Engine(config, pf::Buffer::from(storage.buffer().data + 1U, spec.size - 1U)));

  EngineConfig with_callback = config;
  with_callback.device.data_callback = noop_device_callback;
  REQUIRE_PF_REQUIRE_FAIL(Engine(with_callback, storage.buffer()));

  EngineConfig with_user_data = config;
  with_user_data.device.user_data = &storage;
  REQUIRE_PF_REQUIRE_FAIL(Engine(with_user_data, storage.buffer()));

  EngineConfig short_slots = config;
  short_slots.frames_per_voice = short_slots.device.period_size_frames - 1U;
  REQUIRE_PF_REQUIRE_FAIL(Engine::buffer_spec(short_slots));
  REQUIRE_PF_REQUIRE_FAIL(Engine(short_slots, storage.buffer()));
}

PF_TEST_CASE("Engine audio callback drains all commands before mixing",
             "[audio][Engine]") {
  const EngineConfig config = make_engine_config();
  EngineStorage storage(Engine::buffer_spec(config));
  Engine engine(config, storage.buffer());

  const SoundId id = engine.acquire();
  REQUIRE(!id.is_null());
  Voice* const voice = engine.voice(id);
  REQUIRE(voice != nullptr);
  constexpr std::uint64_t source_frames = 4U;
  voice->frame_count = source_frames;
  for (auto& frame : voice->frame_span<PcmFormat::Type::F32, 2>()) {
    frame = StereoF32{{{0.5F, -0.5F}}};
  }

  REQUIRE(engine.submit_command(make_command(CommandType::Play, id)));
  for (std::size_t i = 0; i < Engine::max_commands_per_drain + 1U; ++i) {
    Command command = make_command(CommandType::SetGain, id);
    command.set_gain.gain = 0.25F;
    REQUIRE(engine.submit_command(command));
  }
  Command final_gain = make_command(CommandType::SetGain, id);
  final_gain.set_gain.gain = 0.5F;
  REQUIRE(engine.submit_command(final_gain));

  alignas(PF_CACHE_LINE_SIZE)
      std::array<std::byte, StereoF32::size_in_bytes * source_frames>
          output_bytes;
  output_bytes.fill(std::byte{0xFF});
  Engine::audio_callback_for_test()(DeviceHandle{nullptr},
                                    output_bytes.data(),
                                    nullptr,
                                    static_cast<std::uint32_t>(source_frames),
                                    &engine);

  const auto* const frames = pf::pointer_cast<const StereoF32*>(output_bytes.data());
  for (std::size_t i = 0; i < source_frames; ++i) {
    CHECK(frames[i][0] == Catch::Approx(0.25F).margin(1e-6F));
    CHECK(frames[i][1] == Catch::Approx(-0.25F).margin(1e-6F));
  }
  SoundId status_id = id;
  CHECK(engine.sound_status(status_id) == SoundStatus::NotPlaying);
}

PF_TEST_CASE("Engine destruction stops active voices and discards pending commands",
             "[audio][Engine]") {
  const EngineConfig config = make_engine_config();
  EngineStorage storage(Engine::buffer_spec(config));
  {
    Engine engine(config, storage.buffer());
    const SoundId id = engine.acquire();
    REQUIRE(!id.is_null());
    Voice* const voice = engine.voice(id);
    REQUIRE(voice != nullptr);
    voice->frame_count = config.frames_per_voice;
    voice->looping = true;
    REQUIRE(engine.submit_command(make_command(CommandType::Play, id)));

    alignas(PF_CACHE_LINE_SIZE) std::array<std::byte, StereoF32::size_in_bytes>
        output_bytes{};
    Engine::audio_callback_for_test()(
        DeviceHandle{nullptr}, output_bytes.data(), nullptr, 1U, &engine);
    SoundId status_id = id;
    CHECK(engine.sound_status(status_id) == SoundStatus::Playing);
    REQUIRE(engine.submit_command(make_command(CommandType::SetGain, id)));
  }
}

PF_TEST_CASE("Engine requires a valid stream capacity", "[audio][Engine][stream]") {
  const EngineConfig config = make_engine_config();
  const pf::BufferSpec spec = Engine::buffer_spec(config);
  CHECK(spec.alignment == static_cast<std::size_t>(PF_CACHE_LINE_SIZE));
  CHECK(spec.size > 0U);

  for (std::size_t invalid : {std::size_t{0}, std::size_t{1}, std::size_t{3}}) {
    EngineConfig bad = config;
    bad.stream_capacity = invalid;
    REQUIRE_PF_REQUIRE_FAIL(Engine::buffer_spec(bad));
  }

  EngineStorage storage(spec);
  Engine engine(config, storage.buffer());
  CHECK(engine.stream_queue().capacity() == config.stream_capacity);
  REQUIRE_PF_REQUIRE_FAIL(
      Engine(config, pf::Buffer::from(storage.buffer().data, spec.size - 1U)));
}

PF_TEST_CASE("Engine mixes stream chunks alongside voices", "[audio][Engine][stream]") {
  EngineConfig config = make_engine_config();
  config.device.period_size_frames = 2U;
  config.frames_per_voice = 4U;
  config.stream_capacity = 4U;
  config.stream_frames_per_chunk = 4U;

  EngineStorage storage(Engine::buffer_spec(config));
  Engine engine(config, storage.buffer());
  auto& queue = engine.stream_queue();
  CHECK(queue.capacity() == config.stream_capacity);
  CHECK(queue.frames_per_chunk() == config.stream_frames_per_chunk);

  auto slot = queue.make_slot();
  slot.descriptor.source_frame = 0U;
  slot.descriptor.frame_count = 4U;
  const auto frames = slot.frame_span<PcmFormat::Type::F32, 2>(4U);
  for (std::size_t i = 0; i < 4U; ++i) {
    frames[i] = {0.25F + static_cast<float>(i) * 0.1F, -0.25F};
  }
  REQUIRE(queue.try_push(slot));

  const SoundId id = engine.acquire();
  REQUIRE(!id.is_null());
  Voice* const voice = engine.voice(id);
  REQUIRE(voice != nullptr);
  voice->frame_count = 4U;
  for (auto& frame : voice->frame_span<PcmFormat::Type::F32, 2>()) {
    frame = StereoF32{{{0.1F, 0.1F}}};
  }
  REQUIRE(engine.submit_command(make_command(CommandType::Play, id)));

  alignas(PF_CACHE_LINE_SIZE) std::array<std::byte, StereoF32::size_in_bytes * 2U>
      output_bytes{};
  for (std::size_t period = 0; period < 3U; ++period) {
    output_bytes.fill(std::byte{0});
    Engine::audio_callback_for_test()(
        DeviceHandle{nullptr}, output_bytes.data(), nullptr, 2U, &engine);
    const auto* const out = pf::pointer_cast<const StereoF32*>(output_bytes.data());
    for (std::size_t i = 0; i < 2U; ++i) {
      const std::size_t frame_index = period * 2U + i;
      if (frame_index < 4U) {
        CHECK(out[i][0] ==
              Catch::Approx(0.1F + 0.25F + static_cast<float>(frame_index) * 0.1F)
                  .margin(1e-6F));
        CHECK(out[i][1] == Catch::Approx(0.1F - 0.25F).margin(1e-6F));
      } else {
        CHECK(out[i][0] == Catch::Approx(0.0F).margin(1e-6F));
        CHECK(out[i][1] == Catch::Approx(0.0F).margin(1e-6F));
      }
    }
  }
}

PF_TEST_CASE("Engine rejects invalid stream configuration and handles empty callbacks",
             "[audio][Engine][stream]") {
  const EngineConfig base = make_engine_config();
  EngineConfig invalid_capacity = base;
  invalid_capacity.stream_capacity = 3U;
  REQUIRE_PF_REQUIRE_FAIL(Engine::buffer_spec(invalid_capacity));

  EngineConfig zero_frames = base;
  zero_frames.stream_capacity = 2U;
  zero_frames.stream_frames_per_chunk = 0U;
  REQUIRE_PF_REQUIRE_FAIL(Engine::buffer_spec(zero_frames));

  EngineConfig oversized = base;
  oversized.stream_capacity = 2U;
  oversized.stream_frames_per_chunk =
      pf::audio::SPSCPcmChunkQueue::max_chunk_bytes / StereoF32::size_in_bytes + 1U;
  REQUIRE_PF_REQUIRE_FAIL(Engine::buffer_spec(oversized));

  EngineConfig valid = base;
  valid.stream_capacity = 2U;
  valid.stream_frames_per_chunk =
      pf::audio::SPSCPcmChunkQueue::max_chunk_bytes / StereoF32::size_in_bytes;
  EngineStorage storage(Engine::buffer_spec(valid));
  Engine engine(valid, storage.buffer());
  Engine::audio_callback_for_test()(DeviceHandle{nullptr}, nullptr, nullptr, 0U, &engine);
}

PF_TEST_CASE("Engine applies global gain to stream chunks", "[audio][Engine][stream]") {
  EngineConfig config = make_engine_config();
  config.stream_capacity = 2U;
  config.stream_frames_per_chunk = 2U;
  EngineStorage storage(Engine::buffer_spec(config));
  Engine engine(config, storage.buffer());
  auto& queue = engine.stream_queue();

  Command gain = make_command(CommandType::SetGlobalGain, SoundId{});
  gain.set_global_gain.gain = 0.5F;
  REQUIRE(engine.submit_command(gain));

  auto slot = queue.make_slot();
  slot.descriptor.frame_count = 2U;
  for (auto& frame : slot.frame_span<PcmFormat::Type::F32, 2>(2U)) {
    frame = StereoF32{{{0.8F, -0.8F}}};
  }
  REQUIRE(queue.try_push(slot));

  alignas(PF_CACHE_LINE_SIZE) std::array<std::byte, StereoF32::size_in_bytes * 2U>
      output_bytes{};
  Engine::audio_callback_for_test()(
      DeviceHandle{nullptr}, output_bytes.data(), nullptr, 2U, &engine);
  const auto* const out = pf::pointer_cast<const StereoF32*>(output_bytes.data());
  for (std::size_t i = 0; i < 2U; ++i) {
    CHECK(out[i][0] == Catch::Approx(0.4F).margin(1e-6F));
    CHECK(out[i][1] == Catch::Approx(-0.4F).margin(1e-6F));
  }
}

PF_TEST_CASE("Engine stream producer and callback run concurrently",
             "[audio][Engine][stream][concurrency]") {
  constexpr std::uint32_t total_chunks = 128U;
  constexpr std::uint32_t frames_per_chunk = 2U;

  EngineConfig config = make_engine_config();
  config.stream_capacity = 4U;
  config.stream_frames_per_chunk = frames_per_chunk;
  EngineStorage storage(Engine::buffer_spec(config));
  Engine engine(config, storage.buffer());
  auto& queue = engine.stream_queue();

  std::thread producer([&] {
    for (std::uint32_t chunk = 0; chunk < total_chunks;) {
      auto slot = queue.make_slot();
      while (queue.full())
        std::this_thread::yield();
      slot.descriptor.source_frame = chunk;
      slot.descriptor.frame_count = frames_per_chunk;
      const auto frames = slot.frame_span<PcmFormat::Type::F32, 2>(frames_per_chunk);
      for (std::size_t i = 0; i < frames_per_chunk; ++i) {
        const float value = static_cast<float>(chunk) * 0.005F;
        frames[i] = {value, value};
      }
      if (queue.try_push(slot)) ++chunk;
    }
  });

  alignas(PF_CACHE_LINE_SIZE) std::array<std::byte, StereoF32::size_in_bytes * 2U>
      output_bytes{};
  std::uint32_t next_chunk = 0;
  while (next_chunk < total_chunks) {
    output_bytes.fill(std::byte{0});
    Engine::audio_callback_for_test()(
        DeviceHandle{nullptr}, output_bytes.data(), nullptr, frames_per_chunk, &engine);
    const auto* const out = pf::pointer_cast<const StereoF32*>(output_bytes.data());
    const float expected = static_cast<float>(next_chunk) * 0.005F;
    if (out[0][0] == Catch::Approx(expected).margin(1e-6F) &&
        out[1][0] == Catch::Approx(expected).margin(1e-6F)) {
      CHECK(out[0][1] == Catch::Approx(expected).margin(1e-6F));
      CHECK(out[1][1] == Catch::Approx(expected).margin(1e-6F));
      ++next_chunk;
    }
  }
  producer.join();
}

PF_TEST_CASE("Engine invokes stream refill callback when chunks are low",
             "[audio][Engine][stream]") {
  stream_refill_calls.store(0);
  stream_refill_user_data = nullptr;
  int token = 7;

  EngineConfig config = make_engine_config();
  config.device.period_size_frames = 2U;
  config.frames_per_voice = 2U;
  config.stream_capacity = 4U;
  config.stream_frames_per_chunk = 2U;
  config.stream_refill_callback = &record_stream_refill;
  config.stream_refill_user_data = &token;

  EngineStorage storage(Engine::buffer_spec(config));
  Engine engine(config, storage.buffer());
  auto& queue = engine.stream_queue();
  for (std::uint32_t i = 0; i < 3U; ++i) {
    Slot slot = queue.make_slot();
    slot.descriptor.frame_count = 2U;
    REQUIRE(queue.try_push(slot));
  }
  CHECK(stream_refill_calls.load() == 0);

  alignas(PF_CACHE_LINE_SIZE) std::array<std::byte, StereoF32::size_in_bytes * 2U>
      output_bytes{};
  for (std::size_t period = 0; period < 3U; ++period) {
    Engine::audio_callback_for_test()(
        DeviceHandle{nullptr}, output_bytes.data(), nullptr, 2U, &engine);
    CHECK(stream_refill_calls.load() == (period >= 1U ? period : 0U));
  }
  CHECK(stream_refill_user_data == &token);
}
