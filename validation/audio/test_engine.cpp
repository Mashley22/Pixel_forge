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

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::Exception;
using pf::RequireFail;

using pf::audio::InvalidSoundIdError;
using pf::audio::SoundId;
using pf::audio::Ticket;
using pf::audio::Voice;
using pf::audio::VoicePool;
using pf::audio::VoiceSlot;

static_assert(std::is_base_of_v<Exception, InvalidSoundIdError>);

namespace {

constexpr std::size_t pool_capacity = 8;

struct PoolStorage {
  alignas(VoiceSlot) std::array<std::byte, pool_capacity * sizeof(VoiceSlot)> bytes{};

  [[nodiscard]] pf::ObjectStorage<VoiceSlot>
  objects() {
    return pf::Buffer::from(bytes).as_objects<VoiceSlot>(pool_capacity);
  }
};

}

PF_TEST_CASE("VoiceSlot tickets start not playing at generation zero",
             "[audio][VoicePool]") {
  const VoiceSlot slot{};
  CHECK(!slot.ticket.is_playing());
  CHECK(slot.ticket.generation() == 0U);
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

// The playing bit is audio-thread-owned and has no public setter yet, so tests
// can only check the cleared state after mark_as_stopped_playing().
PF_TEST_CASE("Ticket stop notification preserves generation", "[audio][VoicePool]") {
  Ticket ticket;
  const auto generation = ticket.try_acquire();
  REQUIRE(generation.has_value());
  ticket.mark_as_stopped_playing();
  CHECK(!ticket.is_playing());
  CHECK(ticket.generation() == *generation);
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
  VoicePool pool(storage.objects());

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

PF_TEST_CASE("VoicePool supports buffer storage and requires power-of-two capacity",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(pf::Buffer::from(storage.bytes), pool_capacity);
  const auto id = pool.acquire();
  REQUIRE(id.has_value());
  CHECK(id->slot == 0U);

  REQUIRE_PF_REQUIRE_FAIL(
      VoicePool(pf::ObjectStorage<VoiceSlot>{storage.objects().data, 3}));
}

PF_TEST_CASE("VoicePool concurrent acquires return unique slots", "[audio][VoicePool]") {
  constexpr std::size_t thread_count = 4;
  PoolStorage storage;
  VoicePool pool(storage.objects());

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
  VoicePool pool(storage.objects());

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
  VoicePool pool(storage.objects());
  const auto id = pool.acquire();
  REQUIRE(id.has_value());

  static_assert(
      std::is_same_v<decltype(pool.voice_view(*id)), std::optional<const Voice>>);
  const auto view = pool.voice_view(*id);
  REQUIRE(view.has_value());
  CHECK(view->data == nullptr);
  CHECK(view->frame_count == 0U);
  CHECK(view->current_frame == 0U);
  CHECK(view->gain == 1.0F);
  CHECK(!view->looping);
}

PF_TEST_CASE("VoicePool voice writes are visible through voice_view",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.objects());
  const auto id = pool.acquire();
  REQUIRE(id.has_value());

  static_assert(std::is_same_v<decltype(pool.voice(*id)), Voice*>);
  Voice* voice = pool.voice(*id);
  REQUIRE(voice != nullptr);
  voice->data = storage.bytes.data();
  voice->frame_count = 4800U;
  voice->current_frame = 120U;
  voice->gain = 0.5F;
  voice->looping = true;

  const auto view = pool.voice_view(*id);
  REQUIRE(view.has_value());
  CHECK(view->data == storage.bytes.data());
  CHECK(view->frame_count == 4800U);
  CHECK(view->current_frame == 120U);
  CHECK(view->gain == 0.5F);
  CHECK(view->looping);
}

PF_TEST_CASE("VoicePool voice_view returns nullopt and voice throws on stale generations",
             "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.objects());
  const auto id = pool.acquire();
  REQUIRE(id.has_value());

  CHECK_FALSE(pool.voice_view(SoundId{.slot = id->slot, .generation = 0U}).has_value());
  REQUIRE_THROWS_AS(pool.voice(SoundId{.slot = id->slot, .generation = 0U}),
                    InvalidSoundIdError);

  REQUIRE(pool.release(*id));
  const auto reused = pool.acquire();
  REQUIRE(reused.has_value());
  CHECK(reused->generation != id->generation);

  CHECK_FALSE(pool.voice_view(*id).has_value());
  REQUIRE_THROWS_AS(pool.voice(*id), Exception);
  REQUIRE_THROWS_AS(pool.voice(*id), InvalidSoundIdError);

  REQUIRE(pool.voice(*reused) != nullptr);
  CHECK(pool.voice(*reused)->gain == 1.0F);
}

PF_TEST_CASE(
    "VoicePool voice_view returns nullopt and voice throws on out-of-range slots",
    "[audio][VoicePool]") {
  PoolStorage storage;
  VoicePool pool(storage.objects());

  const SoundId out_of_range{.slot = pool_capacity, .generation = 1U};
  CHECK_FALSE(pool.voice_view(out_of_range).has_value());
  REQUIRE_THROWS_AS(pool.voice(out_of_range), InvalidSoundIdError);

  const SoundId max_slot{.slot = std::numeric_limits<std::uint32_t>::max(),
                         .generation = 1U};
  CHECK_FALSE(pool.voice_view(max_slot).has_value());
  REQUIRE_THROWS_AS(pool.voice(max_slot), InvalidSoundIdError);
}

// The playing bit has no public setter, so the !is_playing() requirement in
// voice() is not reachable as a failure through the public API.
