#include <array>
#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>
#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::audio::PcmFormat;
using pf::audio::PcmFrame;
using pf::audio::SlotAllocator;
using pf::audio::SoundId;
using pf::audio::Voice;
using pf::audio::VoicePool;

using VoiceFrame = PcmFrame<PcmFormat::Type::F32, 2>;

namespace {

template <std::size_t TCapacity>
class VoicePoolFixture {
public:
  VoicePoolFixture()
    : m_pool(pf::Buffer::from(m_voices).template as_objects<Voice>(TCapacity)) {}

  [[nodiscard]] VoicePool&
  pool() PF_NOEXCEPT {
    return m_pool;
  }

private:
  alignas(Voice) std::array<std::byte, TCapacity * sizeof(Voice)> m_voices{};
  VoicePool m_pool;
};

template <std::size_t TCapacity>
class SlotAllocatorFixture {
public:
  SlotAllocatorFixture()
    : m_allocator(
          pf::Buffer::from(m_slots).template as_objects<std::uint32_t>(TCapacity)) {}

  [[nodiscard]] SlotAllocator&
  allocator() PF_NOEXCEPT {
    return m_allocator;
  }

private:
  alignas(
      std::uint32_t) std::array<std::byte, TCapacity * sizeof(std::uint32_t)> m_slots{};
  SlotAllocator m_allocator;
};

}

PF_TEST_CASE("SlotAllocator hands out every slot then reports full", "[audio]") {
  constexpr std::size_t capacity = 4;
  SlotAllocatorFixture<capacity> fixture;
  auto& allocator = fixture.allocator();
  REQUIRE(allocator.capacity() == capacity);

  std::array<bool, capacity> seen{};
  for (std::size_t i = 0; i < capacity; ++i) {
    const auto id = allocator.acquire();
    REQUIRE(id.has_value());
    REQUIRE(id->slot < capacity);
    CHECK(!seen[id->slot]);
    seen[id->slot] = true;
  }
  CHECK(!allocator.acquire().has_value());
}

PF_TEST_CASE("SlotAllocator reuses released slots", "[audio]") {
  constexpr std::size_t capacity = 3;
  constexpr std::uint32_t cycles = 20;
  SlotAllocatorFixture<capacity> fixture;
  auto& allocator = fixture.allocator();

  for (std::uint32_t cycle = 0; cycle < cycles; ++cycle) {
    std::array<SoundId, capacity> ids{};
    for (std::size_t i = 0; i < capacity; ++i) {
      const auto id = allocator.acquire();
      REQUIRE(id.has_value());
      ids[i] = *id;
    }
    CHECK(!allocator.acquire().has_value());
    for (const auto& id : ids) {
      allocator.release(id);
    }
  }
}

PF_TEST_CASE("Voice defaults and slot routing into the pool", "[audio]") {
  constexpr std::size_t capacity = 2;
  std::array<VoiceFrame, 4> decoded_pcm{};
  decoded_pcm[0] = VoiceFrame{.samples = {0.25F, -0.25F}};
  VoicePoolFixture<capacity> pool_fixture;
  SlotAllocatorFixture<capacity> alloc_fixture;
  auto& pool = pool_fixture.pool();
  auto& allocator = alloc_fixture.allocator();

  const auto id = allocator.acquire();
  REQUIRE(id.has_value());
  auto& voice = pool[id->slot];
  CHECK(voice.id == SoundId{});
  CHECK(voice.pcm.empty());
  CHECK(voice.cursor == 0U);
  CHECK(voice.gain == 1.0F);
  CHECK(!voice.looping);
  CHECK(!voice.playing);

  voice.id = *id;
  voice.pcm = decoded_pcm;
  voice.cursor = 2U;
  voice.gain = 0.5F;
  voice.looping = true;
  voice.playing = true;

  CHECK(pool[id->slot].id == *id);
  CHECK(pool[id->slot].pcm.data() == decoded_pcm.data());
  CHECK(pool[id->slot].pcm.size() == decoded_pcm.size());
  CHECK(pool[id->slot].cursor == 2U);
  CHECK(pool[id->slot].gain == 0.5F);
  CHECK(pool[id->slot].looping);
  CHECK(pool[id->slot].playing);

  allocator.release(*id);
  const auto reused = allocator.acquire();
  REQUIRE(reused.has_value());
  CHECK(reused->slot == id->slot);

  pool.reset();
  CHECK(pool[reused->slot].id == SoundId{});
  CHECK(pool[reused->slot].pcm.empty());
  CHECK(pool[reused->slot].cursor == 0U);
  CHECK(pool[reused->slot].gain == 1.0F);
  CHECK(!pool[reused->slot].looping);
  CHECK(!pool[reused->slot].playing);
}
