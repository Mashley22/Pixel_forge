#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <thread>
#include <type_traits>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>
#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::RequireFail;

using pf::audio::AudioThreadContext;
using pf::audio::PcmFormat;
using pf::audio::PcmFrame;
using pf::audio::SoundId;
using pf::audio::Ticket;
using pf::audio::Voice;
using pf::audio::VoicePool;
using pf::audio::VoiceSlot;

namespace {

constexpr std::size_t pool_capacity = 8;
constexpr std::size_t frames_per_slot = 8;
constexpr std::size_t frame_bytes = 16;
constexpr std::uint32_t invalid_slot = std::numeric_limits<std::uint32_t>::max();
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
    CHECK(ctx.m_head == invalid_slot);
    return;
  }
  CHECK(ctx.m_head == expected.front());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    VoiceSlot* const slot = active_slot(pool, expected[i]);
    const std::uint32_t prev = i == 0 ? invalid_slot : expected[i - 1];
    const std::uint32_t next = i + 1 < expected.size() ? expected[i + 1] : invalid_slot;
    CHECK(slot->prev == prev);
    CHECK(slot->next == next);
  }
}

}

static_assert(std::is_base_of_v<Ticket, VoiceSlot>);
static_assert(std::is_convertible_v<const VoiceSlot*, const Ticket*>);

PF_TEST_CASE("VoiceSlot inherits Ticket state starting not playing at generation zero",
             "[audio][VoicePool]") {
  const VoiceSlot slot{};
  CHECK(!slot.is_playing());
  CHECK(slot.generation() == 0U);

  VoiceSlot mutable_slot{};
  const auto generation = mutable_slot.try_acquire();
  REQUIRE(generation.has_value());
  CHECK(mutable_slot.generation() == *generation);
  CHECK(!mutable_slot.is_playing());
  CHECK(mutable_slot.start_playing());
  CHECK(static_cast<const Ticket&>(mutable_slot).is_playing());
  CHECK(mutable_slot.mark_as_stopped_playing());
  CHECK(mutable_slot.release(*generation));
  CHECK(mutable_slot.generation() == *generation + 1U);
}

PF_TEST_CASE("Ticket bumps generation on acquire without claiming playback",
             "[audio][VoicePool]") {
  Ticket ticket;
  CHECK(!ticket.is_playing());
  CHECK(ticket.generation() == 0U);

  const auto first = ticket.try_acquire();
  REQUIRE(first.has_value());
  CHECK(*first == 1U);
  CHECK(ticket.generation() == *first);
  CHECK(!ticket.is_playing());

  const auto second = ticket.try_acquire();
  REQUIRE(second.has_value());
  CHECK(*second == 2U);
  CHECK(ticket.generation() == *second);
  CHECK(!ticket.is_playing());
}

PF_TEST_CASE("Ticket start_playing claims playback once and preserves generation",
             "[audio][Ticket]") {
  Ticket fresh;
  CHECK(fresh.start_playing());
  CHECK(fresh.is_playing());
  CHECK(fresh.generation() == 0U);
  CHECK(!fresh.start_playing());
  CHECK(fresh.is_playing());
  CHECK(fresh.generation() == 0U);

  Ticket ticket;
  const auto generation = ticket.try_acquire();
  REQUIRE(generation.has_value());
  CHECK(!ticket.is_playing());

  CHECK(ticket.start_playing());
  CHECK(ticket.is_playing());
  CHECK(ticket.generation() == *generation);
  CHECK(!ticket.start_playing());
  CHECK(ticket.is_playing());
  CHECK(ticket.generation() == *generation);
}

PF_TEST_CASE(
    "Ticket mark_as_stopped_playing clears playback once and preserves generation",
    "[audio][Ticket]") {
  Ticket ticket;
  CHECK(!ticket.mark_as_stopped_playing());
  CHECK(!ticket.is_playing());

  const auto generation = ticket.try_acquire();
  REQUIRE(generation.has_value());
  CHECK(!ticket.mark_as_stopped_playing());
  CHECK(ticket.generation() == *generation);

  REQUIRE(ticket.start_playing());
  CHECK(ticket.mark_as_stopped_playing());
  CHECK(!ticket.is_playing());
  CHECK(ticket.generation() == *generation);
  CHECK(!ticket.mark_as_stopped_playing());
  CHECK(ticket.generation() == *generation);
}

PF_TEST_CASE("Ticket playback flags interoperate with release and try_acquire",
             "[audio][Ticket]") {
  Ticket ticket;
  const auto first = ticket.try_acquire();
  REQUIRE(first.has_value());

  REQUIRE(ticket.start_playing());
  CHECK(!ticket.release(*first));
  REQUIRE_PF_REQUIRE_FAIL(ticket.try_acquire());
  CHECK(ticket.is_playing());
  CHECK(ticket.generation() == *first);
  REQUIRE(ticket.mark_as_stopped_playing());

  REQUIRE(ticket.release(*first));
  CHECK(ticket.generation() == *first + 1U);
  CHECK(!ticket.release(*first));

  const auto second = ticket.try_acquire();
  REQUIRE(second.has_value());
  CHECK(*second == *first + 2U);
  REQUIRE(ticket.start_playing());
  CHECK(ticket.generation() == *second);
  REQUIRE(ticket.mark_as_stopped_playing());
  CHECK(!ticket.is_playing());
  CHECK(ticket.generation() == *second);
}

PF_TEST_CASE("Ticket concurrent playback toggles preserve release generation bumps",
             "[audio][Ticket]") {
  constexpr std::size_t playback_iterations = 10000;
  Ticket ticket;
  const auto initial = ticket.try_acquire();
  REQUIRE(initial.has_value());

  std::atomic<std::size_t> starts{0};
  std::atomic<std::size_t> stops{0};
  std::atomic<std::size_t> bumps{0};
  std::atomic<bool> stop_releaser{false};

  std::thread audio_thread([&] {
    for (std::size_t i = 0; i < playback_iterations; ++i) {
      if (ticket.start_playing()) starts.fetch_add(1, std::memory_order::relaxed);
      if (ticket.mark_as_stopped_playing())
        stops.fetch_add(1, std::memory_order::relaxed);
    }
    stop_releaser.store(true, std::memory_order::release);
  });

  std::thread owner_thread([&] {
    while (!stop_releaser.load(std::memory_order::acquire)) {
      if (ticket.release(ticket.generation())) {
        bumps.fetch_add(1, std::memory_order::relaxed);
      }
    }
  });

  audio_thread.join();
  owner_thread.join();

  CHECK(starts.load() == playback_iterations);
  CHECK(stops.load() == playback_iterations);
  CHECK(bumps.load() > 0U);
  CHECK(ticket.generation() == *initial + static_cast<std::uint32_t>(bumps.load()));
  CHECK(!ticket.is_playing());
}

PF_TEST_CASE("Ticket release validates generation and bumps it", "[audio][VoicePool]") {
  Ticket ticket;
  const auto first = ticket.try_acquire();
  REQUIRE(first.has_value());
  CHECK(!ticket.release(0U));
  CHECK(ticket.generation() == *first);

  REQUIRE(ticket.release(*first));
  CHECK(ticket.generation() == *first + 1U);
  CHECK(!ticket.release(*first));

  const auto second = ticket.try_acquire();
  REQUIRE(second.has_value());
  CHECK(*second == *first + 2U);
}

PF_TEST_CASE(
    "VoicePool acquires all slots and reuses released slots with new generations",
    "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);

  std::vector<SoundId> ids;
  for (std::size_t i = 0; i < pool_capacity; ++i) {
    const auto id = pool.acquire();
    REQUIRE(id.has_value());
    CHECK(id->slot == i);
    CHECK(id->generation == 1U);
    ids.push_back(*id);
  }
  CHECK(!pool.acquire().has_value());

  CHECK(!pool.release(SoundId{.slot = 0U, .generation = 999U}));
  CHECK(!pool.acquire().has_value());

  CHECK(pool.release(ids[0]));
  const auto reused = pool.acquire();
  REQUIRE(reused.has_value());
  CHECK(reused->slot == 0U);
  CHECK(reused->generation == 3U);
  CHECK(!pool.acquire().has_value());

  CHECK(!pool.release(ids[0]));
  CHECK(!pool.acquire().has_value());

  CHECK(pool.release(*reused));
  const auto reused_again = pool.acquire();
  REQUIRE(reused_again.has_value());
  CHECK(reused_again->slot == 0U);
  CHECK(reused_again->generation == 5U);
  CHECK(!pool.acquire().has_value());
}

PF_TEST_CASE("VoicePool derives record geometry from caller-provided storage",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  const auto id = pool.acquire();
  REQUIRE(id.has_value());
  CHECK(id->slot == 0U);

  CHECK(pool.capacity() == pool_capacity);
  CHECK(pool.frames_per_slot() == frames_per_slot);
  CHECK(pool.frame_bytes() == frame_bytes);
  CHECK(pool.frame_bytes_per_slot() == frames_per_slot * frame_bytes);
  CHECK(pool.stride() == PF_CACHE_LINE_SIZE + frames_per_slot * frame_bytes);
  CHECK(pool.storage().data == storage.bytes.data());
  CHECK(pool.storage().size == pool_capacity * pool.stride());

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
        const auto id = pool.acquire();
        if (!id.has_value()) break;
        acquired[t].push_back(*id);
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
      CHECK(id.generation == 1U);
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
        const auto id = pool.acquire();
        if (!id.has_value()) continue;
        if (id->slot >= pool_capacity || id->generation == 0U || !pool.release(*id)) {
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

PF_TEST_CASE("VoicePool voice_view exposes read-only voice properties",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  const auto id = pool.acquire();
  REQUIRE(id.has_value());

  static_assert(
      std::is_same_v<decltype(pool.voice_view(*id)), std::optional<const Voice>>);
  const auto view = pool.voice_view(*id);
  REQUIRE(view.has_value());
  CHECK(view->data == storage.bytes.data() + PF_CACHE_LINE_SIZE);
  CHECK(view->frame_count == 0U);
  CHECK(view->current_frame == 0U);
  CHECK(view->gain == 1.0F);
  CHECK(!view->looping);
}

PF_TEST_CASE("VoicePool voice writes are visible through voice_view",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  const auto id = pool.acquire();
  REQUIRE(id.has_value());

  static_assert(std::is_same_v<decltype(pool.voice(*id)), Voice*>);
  Voice* voice = pool.voice(*id);
  REQUIRE(voice != nullptr);
  voice->frame_count = 4800U;
  voice->current_frame = 120U;
  voice->gain = 0.5F;
  voice->looping = true;

  const auto view = pool.voice_view(*id);
  REQUIRE(view.has_value());
  CHECK(view->data == voice->data);
  CHECK(view->frame_count == 4800U);
  CHECK(view->current_frame == 120U);
  CHECK(view->gain == 0.5F);
  CHECK(view->looping);
}

PF_TEST_CASE(
    "VoicePool voice_view returns nullopt and voice asserts on stale generations",
    "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  const auto id = pool.acquire();
  REQUIRE(id.has_value());

  CHECK_FALSE(pool.voice_view(SoundId{.slot = id->slot, .generation = 0U}).has_value());
  REQUIRE_PF_REQUIRE_FAIL(pool.voice(SoundId{.slot = id->slot, .generation = 0U}));

  REQUIRE(pool.release(*id));
  const auto reused = pool.acquire();
  REQUIRE(reused.has_value());
  CHECK(reused->generation != id->generation);

  CHECK_FALSE(pool.voice_view(*id).has_value());
  REQUIRE_PF_REQUIRE_FAIL(pool.voice(*id));

  REQUIRE(pool.voice(*reused) != nullptr);
  CHECK(pool.voice(*reused)->gain == 1.0F);
}

PF_TEST_CASE(
    "VoicePool voice_view returns nullopt and voice asserts on out-of-range slots",
    "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);

  const SoundId out_of_range{.slot = pool_capacity, .generation = 1U};
  CHECK_FALSE(pool.voice_view(out_of_range).has_value());
  REQUIRE_PF_REQUIRE_FAIL(pool.voice(out_of_range));

  const SoundId max_slot{.slot = std::numeric_limits<std::uint32_t>::max(),
                         .generation = 1U};
  CHECK_FALSE(pool.voice_view(max_slot).has_value());
  REQUIRE_PF_REQUIRE_FAIL(pool.voice(max_slot));
}

PF_TEST_CASE("each voice slot owns distinct frame data immediately behind it",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);

  std::vector<SoundId> ids;
  for (std::size_t i = 0; i < pool_capacity; ++i) {
    const auto id = pool.acquire();
    REQUIRE(id.has_value());
    ids.push_back(*id);
  }

  for (const auto& id : ids) {
    std::byte* const expected =
        storage.bytes.data() + id.slot * pool.stride() + PF_CACHE_LINE_SIZE;
    CHECK(pool.voice_view(id)->data == expected);
    CHECK(pool.voice(id)->data == expected);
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

PF_TEST_CASE("frame storage rounds capacity to cache lines and checks generations",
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
  const auto id = pool.acquire();
  REQUIRE(id.has_value());

  CHECK(pool.stride() == expected_stride);
  CHECK(pool.frame_bytes_per_slot() == frames * bytes);
  CHECK(pool.frame_data(*id).size() == frames * bytes);
  CHECK(pool.frame_span<PcmFormat::Type::F32, 3>(*id).size() == frames);

  const SoundId stale{.slot = id->slot, .generation = 0U};
  const SoundId out_of_range{.slot = slots, .generation = 1U};
  REQUIRE_PF_REQUIRE_FAIL(pool.frame_data(stale));
  REQUIRE_PF_REQUIRE_FAIL(pool.frame_data(out_of_range));
  REQUIRE_PF_REQUIRE_FAIL((pool.frame_span<PcmFormat::Type::F32, 3>(stale)));
  REQUIRE_PF_REQUIRE_FAIL((pool.frame_span<PcmFormat::Type::F32, 4>(*id)));
}

// The playing bit has no public setter, so the !is_playing() requirement in
// voice() is not reachable as a failure through the public API.

PF_TEST_CASE("AudioThreadContext inserts slots at the head of the active list",
             "[audio][Engine]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  AudioThreadContext ctx;
  check_active_list(ctx, pool, {});

  ctx.insert_head(pool, active_slot(pool, 2U), 2U);
  check_active_list(ctx, pool, {2U});

  ctx.insert_head(pool, active_slot(pool, 5U), 5U);
  check_active_list(ctx, pool, {5U, 2U});

  ctx.insert_head(pool, active_slot(pool, 1U), 1U);
  check_active_list(ctx, pool, {1U, 5U, 2U});
}

PF_TEST_CASE("AudioThreadContext removes the only active slot", "[audio][Engine]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  AudioThreadContext ctx;

  ctx.insert_head(pool, active_slot(pool, 3U), 3U);
  ctx.remove(pool, active_slot(pool, 3U));
  check_active_list(ctx, pool, {});

  ctx.insert_head(pool, active_slot(pool, 4U), 4U);
  check_active_list(ctx, pool, {4U});
}

PF_TEST_CASE("AudioThreadContext removes the active list head", "[audio][Engine]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  AudioThreadContext ctx;

  ctx.insert_head(pool, active_slot(pool, 2U), 2U);
  ctx.insert_head(pool, active_slot(pool, 5U), 5U);
  ctx.insert_head(pool, active_slot(pool, 1U), 1U);

  ctx.remove(pool, active_slot(pool, 1U));
  check_active_list(ctx, pool, {5U, 2U});

  ctx.remove(pool, active_slot(pool, 5U));
  check_active_list(ctx, pool, {2U});

  ctx.remove(pool, active_slot(pool, 2U));
  check_active_list(ctx, pool, {});
}

PF_TEST_CASE("AudioThreadContext removes a middle active slot", "[audio][Engine]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  AudioThreadContext ctx;

  ctx.insert_head(pool, active_slot(pool, 2U), 2U);
  ctx.insert_head(pool, active_slot(pool, 5U), 5U);
  ctx.insert_head(pool, active_slot(pool, 1U), 1U);

  ctx.remove(pool, active_slot(pool, 5U));
  check_active_list(ctx, pool, {1U, 2U});
}

PF_TEST_CASE("AudioThreadContext removes the active list tail", "[audio][Engine]") {
  PoolStorage storage;
  VoicePool pool(storage.buffer(), pool_capacity, frames_per_slot, frame_bytes);
  AudioThreadContext ctx;

  ctx.insert_head(pool, active_slot(pool, 2U), 2U);
  ctx.insert_head(pool, active_slot(pool, 5U), 5U);
  ctx.insert_head(pool, active_slot(pool, 1U), 1U);

  ctx.remove(pool, active_slot(pool, 2U));
  check_active_list(ctx, pool, {1U, 5U});
}
