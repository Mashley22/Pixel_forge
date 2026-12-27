#include <concepts>
#include <cstdint>
#include <optional>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::audio::Engine;
using pf::audio::PcmFormat;
using pf::audio::Sound;
using pf::audio::SoundId;
using pf::audio::SoundStatus;
using pf::audio::Voice;

namespace {

template <typename T>
concept PlayCommandSubmitter = requires(T& sound, std::uint64_t frame) {
  { sound.submit_play_command(frame) } -> std::same_as<bool>;
};

template <typename T>
concept SoundLoader = requires(T& sound, pf::audio::Decoder& decoder) {
  { sound.load(decoder) } -> std::same_as<std::uint64_t>;
};

template <typename T>
concept ControlCommandSubmitter =
    requires(T& sound, float gain, std::uint64_t frame, bool looping) {
      { sound.submit_stop_command() } -> std::same_as<bool>;
      { sound.submit_set_gain_command(gain) } -> std::same_as<bool>;
      { sound.submit_seek_command(frame) } -> std::same_as<bool>;
      { sound.submit_set_looping_command(looping) } -> std::same_as<bool>;
    };

} // namespace

PF_TEST_CASE("Sound exposes an owning movable handle API", "[audio][Sound]") {
  STATIC_REQUIRE(std::is_base_of_v<pf::Exception, Sound::EngineExhaustedError>);
  STATIC_REQUIRE(!std::is_default_constructible_v<Sound>);
  STATIC_REQUIRE(!std::is_copy_constructible_v<Sound>);
  STATIC_REQUIRE(!std::is_copy_assignable_v<Sound>);
  STATIC_REQUIRE(std::is_move_constructible_v<Sound>);
  STATIC_REQUIRE(std::is_move_assignable_v<Sound>);
  STATIC_REQUIRE(std::is_constructible_v<Sound, Engine&>);
  STATIC_REQUIRE(std::is_constructible_v<Sound, Engine&, pf::log::LoggerRef>);
  STATIC_REQUIRE(std::is_constructible_v<Sound, Engine&, pf::log::DiscardLogger>);
  STATIC_REQUIRE(std::same_as<decltype(Sound::try_create(std::declval<Engine&>())),
                              std::optional<Sound>>);
  STATIC_REQUIRE(
      std::same_as<decltype(Sound::try_create(std::declval<Engine&>(),
                                              std::declval<pf::log::LoggerRef>())),
                   std::optional<Sound>>);
  STATIC_REQUIRE(
      std::same_as<decltype(std::declval<const Sound&>().id()), const SoundId&>);
  STATIC_REQUIRE(std::same_as<decltype(std::declval<const Sound&>().is_null()), bool>);
  STATIC_REQUIRE(
      std::same_as<decltype(std::declval<const Sound&>().status()), SoundStatus>);
  STATIC_REQUIRE(
      std::same_as<decltype(std::declval<const Sound&>().format()), PcmFormat>);
  STATIC_REQUIRE(std::same_as<decltype(std::declval<Sound&>().voice()), Voice*>);
  STATIC_REQUIRE(
      std::same_as<decltype(std::declval<const Sound&>().voice()), const Voice*>);
  STATIC_REQUIRE(PlayCommandSubmitter<Sound>);
  STATIC_REQUIRE(SoundLoader<Sound>);
  STATIC_REQUIRE(ControlCommandSubmitter<Sound>);
}
