#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <thread>
#include <type_traits>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.containers;
import PixelForge.core;

using pf::adapters::SPSCRingQueue;
using pf::audio::Command;
using pf::audio::CommandType;
using pf::audio::SoundId;

namespace {

constexpr std::array<CommandType, 8> all_command_types{
    CommandType::LoadPcm,
    CommandType::LoadDecoder,
    CommandType::Play,
    CommandType::Stop,
    CommandType::SetGain,
    CommandType::Seek,
    CommandType::SetLooping,
    CommandType::Release,
};

constexpr int pcm_owner = 0;
constexpr int decoder_owner = 0;

Command
make_command(std::uint64_t seq) {
  Command command;
  command.type =
      all_command_types[static_cast<std::size_t>(seq % all_command_types.size())];
  command.id = SoundId{.slot = static_cast<std::uint32_t>(seq),
                       .generation = static_cast<std::uint32_t>(seq >> 16U)};
  switch (command.type) {
  case CommandType::LoadPcm:
    command.load_pcm = {.source = static_cast<const void*>(&pcm_owner),
                        .frame_count = seq * 3U};
    break;
  case CommandType::LoadDecoder:
    command.load_decoder = {.source = static_cast<const void*>(&decoder_owner)};
    break;
  case CommandType::Play:
    command.play = {.start_frame = seq};
    break;
  case CommandType::SetGain:
    command.set_gain = {.gain = static_cast<float>(seq % 100) * 0.01F};
    break;
  case CommandType::Seek:
    command.seek = {.frame = seq * 3U};
    break;
  case CommandType::SetLooping:
    command.set_looping = {.looping = (seq % 2U) == 0U};
    break;
  case CommandType::Stop:
  case CommandType::Release:
    break;
  }
  return command;
}

void
check_command_equal(const Command& actual, const Command& expected) {
  CHECK(actual.type == expected.type);
  CHECK(actual.id == expected.id);
  switch (actual.type) {
  case CommandType::LoadPcm:
    CHECK(actual.load_pcm.source == expected.load_pcm.source);
    CHECK(actual.load_pcm.frame_count == expected.load_pcm.frame_count);
    break;
  case CommandType::LoadDecoder:
    CHECK(actual.load_decoder.source == expected.load_decoder.source);
    break;
  case CommandType::Play:
    CHECK(actual.play.start_frame == expected.play.start_frame);
    break;
  case CommandType::SetGain:
    CHECK(actual.set_gain.gain == expected.set_gain.gain);
    break;
  case CommandType::Seek:
    CHECK(actual.seek.frame == expected.seek.frame);
    break;
  case CommandType::SetLooping:
    CHECK(actual.set_looping.looping == expected.set_looping.looping);
    break;
  case CommandType::Stop:
  case CommandType::Release:
    break;
  }
}

}

PF_TEST_CASE("SoundId and Command are trivially copyable", "[audio]") {
  STATIC_REQUIRE(std::is_trivially_copyable_v<SoundId>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<Command>);
  STATIC_REQUIRE(std::is_default_constructible_v<Command>);
  STATIC_REQUIRE(SoundId{1U, 2U} == SoundId{1U, 2U});
  STATIC_REQUIRE(SoundId{1U, 2U} != SoundId{1U, 3U});
}

PF_TEST_CASE("command ring preserves FIFO order and payload across wraps", "[audio]") {
  constexpr std::size_t capacity = 16;
  alignas(Command) std::array<std::byte, capacity * sizeof(Command)> buf{};
  const auto storage = pf::Buffer::from(buf).as_objects<Command>(capacity);
  SPSCRingQueue<Command> queue(storage);

  REQUIRE(queue.capacity() == capacity);
  REQUIRE(queue.empty());
  REQUIRE(!queue.try_pop().has_value());

  for (std::uint64_t seq = 0; seq < all_command_types.size(); ++seq) {
    REQUIRE(queue.try_push(make_command(seq)));
  }
  REQUIRE(queue.size() == all_command_types.size());

  for (std::uint64_t seq = all_command_types.size(); seq < capacity; ++seq) {
    REQUIRE(queue.try_push(make_command(seq)));
  }
  REQUIRE(queue.full());
  REQUIRE(!queue.try_push(make_command(99U)));

  for (std::uint64_t seq = 0; seq < capacity; ++seq) {
    const auto popped = queue.try_pop();
    REQUIRE(popped.has_value());
    check_command_equal(*popped, make_command(seq));
  }
  REQUIRE(queue.empty());
  REQUIRE(!queue.try_pop().has_value());

  for (std::uint64_t base = 0; base < 3U; ++base) {
    for (std::uint64_t i = 0; i < capacity; ++i) {
      REQUIRE(queue.try_push(make_command(base * capacity + i)));
    }
    REQUIRE(!queue.try_push(make_command(base * capacity + capacity)));

    for (std::uint64_t i = 0; i < capacity; ++i) {
      const auto popped = queue.try_pop();
      REQUIRE(popped.has_value());
      check_command_equal(*popped, make_command(base * capacity + i));
    }
    REQUIRE(queue.empty());
  }
}

PF_TEST_CASE("command ring transfers every command between concurrent threads",
             "[audio]") {
  constexpr std::size_t capacity = 128;
  constexpr std::uint64_t count = 20000;

  alignas(Command) std::array<std::byte, capacity * sizeof(Command)> buf{};
  const auto storage = pf::Buffer::from(buf).as_objects<Command>(capacity);
  SPSCRingQueue<Command> queue(storage);
  std::vector<Command> consumed;
  consumed.reserve(count);

  std::thread producer([&queue] {
    for (std::uint64_t seq = 0; seq < count; ++seq) {
      while (!queue.try_push(make_command(seq))) {
        std::this_thread::yield();
      }
    }
  });

  std::thread consumer([&queue, &consumed] {
    for (std::uint64_t seq = 0; seq < count; ++seq) {
      std::optional<Command> cmd = queue.try_pop();
      while (!cmd.has_value()) {
        std::this_thread::yield();
        cmd = queue.try_pop();
      }
      consumed.push_back(*cmd);
    }
  });

  producer.join();
  consumer.join();

  REQUIRE(consumed.size() == count);
  for (std::uint64_t seq = 0; seq < count; ++seq) {
    check_command_equal(consumed[static_cast<std::size_t>(seq)], make_command(seq));
  }
  REQUIRE(queue.empty());
}
