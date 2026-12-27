#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <new>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>
#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::audio::Decoder;
using pf::audio::DeviceHandle;
using pf::audio::Engine;
using pf::audio::EngineConfig;
using pf::audio::PcmFormat;
using pf::audio::PcmFrame;
using pf::audio::Sound;
using pf::audio::SoundStatus;

using StereoF32 = PcmFrame<PcmFormat::Type::F32, 2>;

namespace {

class EngineStorage {
public:
  explicit EngineStorage(const pf::BufferSpec& spec)
    : m_size(spec.size), m_alignment(spec.alignment),
      m_data(static_cast<std::byte*>(
          ::operator new(spec.size, std::align_val_t{spec.alignment}))) {}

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
make_config(std::size_t frames_per_voice) {
  return EngineConfig{
      .device = {.format = {.type = PcmFormat::Type::F32,
                            .channels = 2U,
                            .sample_rate = 48000U},
                 .period_size_frames = 64U,
                 .null_backend = true},
      .command_capacity = 32U,
      .voice_capacity = 4U,
      .frames_per_voice = frames_per_voice,
  };
}

[[nodiscard]] bool
has_signal(const StereoF32* frames, std::size_t count) {
  return std::any_of(frames, frames + count, [](const StereoF32& frame) {
    return frame[0] != 0.0F || frame[1] != 0.0F;
  });
}

template <typename TFn>
bool
wait_until(TFn&& predicate) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!predicate() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return predicate();
}

} // namespace

PF_TEST_CASE("Sound loads a WAV file and renders it through the engine callback",
             "[audio][Sound][playback]") {
  const EngineConfig config = make_config(8192U);
  EngineStorage storage(Engine::buffer_spec(config));
  Engine engine(config, storage.buffer());
  Sound sound(engine);
  Decoder decoder(PF_AUDIO_TEST_SOUND_PATH, engine.format());

  const std::uint64_t loaded = sound.load(decoder);
  CHECK(loaded > 64U);
  CHECK(loaded <= engine.frames_per_voice());
  REQUIRE(sound.voice() != nullptr);
  CHECK(sound.voice()->frame_count == loaded);
  CHECK(sound.status() == SoundStatus::NotPlaying);

  REQUIRE(sound.submit_play_command());
  alignas(PF_CACHE_LINE_SIZE) std::array<StereoF32, 8192U> output{};

  Engine::audio_callback_for_test()(
      DeviceHandle{nullptr}, output.data(), nullptr, 64U, &engine);
  CHECK(sound.status() == SoundStatus::Playing);
  CHECK(has_signal(output.data(), 64U));

  const auto remaining = static_cast<std::uint32_t>(loaded - 64U);
  output.fill(StereoF32{});
  Engine::audio_callback_for_test()(
      DeviceHandle{nullptr}, output.data(), nullptr, remaining, &engine);
  CHECK(sound.status() == SoundStatus::NotPlaying);
  CHECK(has_signal(output.data(), remaining));
}

PF_TEST_CASE("Sound truncates decoding at voice capacity", "[audio][Sound][playback]") {
  const EngineConfig config = make_config(512U);
  EngineStorage storage(Engine::buffer_spec(config));
  Engine engine(config, storage.buffer());
  Sound sound(engine);
  Decoder decoder(PF_AUDIO_TEST_SOUND_PATH, engine.format());

  const std::uint64_t loaded = sound.load(decoder);
  CHECK(loaded == config.frames_per_voice);
  REQUIRE(sound.voice() != nullptr);
  CHECK(sound.voice()->frame_count == config.frames_per_voice);

  REQUIRE(sound.submit_play_command());
  alignas(PF_CACHE_LINE_SIZE) std::array<StereoF32, 512U> output{};
  Engine::audio_callback_for_test()(
      DeviceHandle{nullptr}, output.data(), nullptr, 512U, &engine);
  CHECK(sound.status() == SoundStatus::NotPlaying);
  CHECK(has_signal(output.data(), output.size()));
}

PF_TEST_CASE("Sound::load throws on format mismatch, playing sound, or moved-from handle",
             "[audio][Sound][playback]") {
  const EngineConfig config = make_config(8192U);
  EngineStorage storage(Engine::buffer_spec(config));
  Engine engine(config, storage.buffer());
  Sound sound(engine);
  Decoder decoder(PF_AUDIO_TEST_SOUND_PATH, engine.format());
  Decoder mismatched(
      PF_AUDIO_TEST_SOUND_PATH,
      {.type = PcmFormat::Type::S16, .channels = 1U, .sample_rate = 8000U});

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_THROWS_AS(sound.load(mismatched), pf::RequireFail);
#endif
  CHECK(sound.load(decoder) > 0U);
  REQUIRE(sound.submit_play_command());
  alignas(PF_CACHE_LINE_SIZE) std::array<StereoF32, 64U> output{};
  Engine::audio_callback_for_test()(
      DeviceHandle{nullptr}, output.data(), nullptr, 64U, &engine);
  REQUIRE(sound.status() == SoundStatus::Playing);

  Decoder while_playing(PF_AUDIO_TEST_SOUND_PATH, engine.format());
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_THROWS_AS(sound.load(while_playing), pf::RequireFail);
#endif

  Sound moved(std::move(sound));
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_THROWS_AS(sound.load(while_playing), pf::RequireFail);
#endif
  CHECK(moved.status() == SoundStatus::Playing);
  REQUIRE(moved.submit_stop_command());
  Engine::audio_callback_for_test()(
      DeviceHandle{nullptr}, output.data(), nullptr, 64U, &engine);
  CHECK(moved.status() == SoundStatus::NotPlaying);
}

PF_TEST_CASE("Engine null backend plays a loaded looping sound on the audio thread",
             "[audio][Sound][playback]") {
  const EngineConfig config = make_config(8192U);
  EngineStorage storage(Engine::buffer_spec(config));
  Engine engine(config, storage.buffer());
  Sound sound(engine);
  Decoder decoder(PF_AUDIO_TEST_SOUND_PATH, engine.format());

  CHECK(sound.load(decoder) > 0U);
  REQUIRE(sound.submit_set_looping_command(true));
  REQUIRE(sound.submit_play_command());

  engine.start();
  CHECK(wait_until([&] { return sound.status() == SoundStatus::Playing; }));
  REQUIRE(sound.submit_stop_command());
  CHECK(wait_until([&] { return sound.status() == SoundStatus::NotPlaying; }));
  engine.stop();
}
