#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <new>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <thread>

#include <miniaudio.h>

import PixelForge.audio;
import PixelForge.core;

using pf::audio::Context;
using pf::audio::Decoder;
using pf::audio::DeviceId;
using pf::audio::DeviceInfo;
using pf::audio::Engine;
using pf::audio::EngineConfig;
using pf::audio::MiniaudioError;
using pf::audio::PcmFormat;
using pf::audio::Sound;
using pf::audio::SoundStatus;

namespace {

constexpr PcmFormat output_format{
    .type = PcmFormat::Type::F32,
    .channels = 2U,
    .sample_rate = 48000U,
};
constexpr std::uint32_t period_size_frames = 256U;
constexpr std::uint64_t default_voice_frames = 480000U;
constexpr std::size_t max_devices = 64U;
constexpr auto startup_grace = std::chrono::milliseconds(50);
constexpr auto timeout_grace = std::chrono::seconds(3);
constexpr auto poll_interval = std::chrono::milliseconds(10);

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
  EngineStorage(EngineStorage&&) = delete;
  EngineStorage&
  operator=(EngineStorage&&) = delete;

  [[nodiscard]] pf::Buffer
  buffer() const noexcept {
    return pf::Buffer::from(m_data, m_size);
  }

private:
  std::size_t m_size;
  std::size_t m_alignment;
  std::byte* m_data;
};

void
print_devices(std::span<const DeviceInfo> devices, std::size_t found) {
  std::println("Playback devices ({}):", found);
  for (std::size_t i = 0; i < devices.size(); ++i) {
    std::println("  [{}] {}", i, devices[i].name);
  }
}

[[nodiscard]] std::optional<std::size_t>
parse_index(std::string_view text, std::size_t count) {
  std::size_t index = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), index);
  if (error != std::errc{} || end != text.data() + text.size() || index >= count) {
    return std::nullopt;
  }
  return index;
}

} // namespace

int
main(int argc, char** argv) {
  if (argc < 2 || argc > 3 || std::string_view(argv[1]) == "--list") {
    if (argc == 2 && std::string_view(argv[1]) == "--list") {
      try {
        Context context;
        std::array<DeviceInfo, max_devices> devices{};
        const std::size_t found = context.playback_devices(devices);
        print_devices(
            std::span<const DeviceInfo>(devices.data(), std::min(found, devices.size())),
            found);
        return 0;
      } catch (const MiniaudioError& error) {
        std::println(stderr, "Audio error: {}", ma_result_description(error.result()));
        return 1;
      }
    }
    std::println(stderr, "Usage: play_file <audio-file> [device-index]");
    std::println(stderr, "       play_file --list");
    return 1;
  }

  const char* const path = argv[1];
  try {
    Context context;
    std::array<DeviceInfo, max_devices> devices{};
    const std::size_t found = context.playback_devices(devices);
    const std::size_t shown = std::min(found, devices.size());

    std::optional<std::size_t> selection;
    if (argc == 3) {
      selection = parse_index(argv[2], shown);
      if (!selection.has_value()) {
        std::println(stderr, "Invalid device index '{}'", argv[2]);
        return 1;
      }
    } else {
      print_devices(std::span<const DeviceInfo>(devices.data(), shown), found);
      std::println("Select playback device [0-{}, Enter for default]:",
                   shown > 0U ? shown - 1U : 0U);
      std::string line;
      if (std::getline(std::cin, line) && !line.empty()) {
        selection = parse_index(line, shown);
        if (!selection.has_value()) {
          std::println(stderr, "Invalid device selection '{}'", line);
          return 1;
        }
      }
    }

    std::optional<DeviceId> device_id;
    if (selection.has_value()) {
      device_id = devices[*selection].device_id;
      std::println("Opening '{}'", devices[*selection].name);
    }

    Decoder decoder(path, output_format);
    const std::uint64_t voice_frames =
        std::max(default_voice_frames, decoder.length_in_pcm_frames());
    const EngineConfig config{
        .device = {.format = output_format,
                   .period_size_frames = period_size_frames,
                   .device_id = device_id},
        .context = &context,
        .frames_per_voice = static_cast<std::size_t>(voice_frames + period_size_frames),
    };
    const EngineStorage storage(Engine::buffer_spec(config));
    Engine engine(config, storage.buffer());
    if (engine.format() != output_format) {
      std::println(stderr, "Device negotiated an unexpected PCM format");
      return 1;
    }
    Sound sound(engine);

    const std::uint64_t loaded = sound.load(decoder);
    if (!sound.submit_play_command()) {
      std::println(stderr, "Command queue full");
      return 1;
    }

    engine.start();
    std::this_thread::sleep_for(startup_grace);
    const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::duration<double>(
            pf::audio::frames_to_milliseconds(loaded, output_format.sample_rate) /
            1000.0));
    const auto deadline = std::chrono::steady_clock::now() + duration + timeout_grace;
    while (sound.status() == SoundStatus::Playing &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(poll_interval);
    }
    engine.stop();

    if (sound.status() == SoundStatus::Playing) {
      std::println(stderr, "Playback timed out");
      return 1;
    }
    std::println("Played '{}' ({} frames)", path, loaded);
    return 0;
  } catch (const MiniaudioError& error) {
    std::println(stderr, "Audio error: {}", ma_result_description(error.result()));
    return 1;
  } catch (const pf::Exception& error) {
    std::println(stderr, "Audio error: {}", error.what());
    return 1;
  } catch (...) {
    std::println(stderr, "Audio playback failed");
    return 1;
  }
}
