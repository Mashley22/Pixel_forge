#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>

#include <catch2/catch_assertion_info.hpp>
#include <catch2/catch_config.hpp>
#include <catch2/interfaces/catch_interfaces_capture.hpp>
#include <catch2/internal/catch_assertion_handler.hpp>
#include <catch2/internal/catch_context.hpp>
#include <catch2/internal/catch_result_type.hpp>
#include <catch2/internal/catch_source_line_info.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

import PixelForge.gpu;

namespace {

constexpr std::size_t max_pending_errors = 64;
constexpr std::size_t max_error_message_size = 512;

void
report_validation_error(std::string_view message) {
  if (Catch::getCurrentContext().getResultCapture() == nullptr) {
    return;
  }
  try {
    Catch::AssertionInfo info{.macroName = "VulkanValidationError",
                              .lineInfo = CATCH_INTERNAL_LINEINFO,
                              .capturedExpression = "Vulkan validation layer",
                              .resultDisposition =
                                  Catch::ResultDisposition::ContinueOnFailure};
    Catch::AssertionReaction reaction{};
    Catch::getResultCapture().handleMessage(info,
                                            Catch::ResultWas::ExplicitFailure,
                                            "Vulkan validation error: " +
                                                std::string{message},
                                            reaction);
    // NOLINTNEXTLINE(bugprone-empty-catch): Catch2 must not unwind into Vulkan
  } catch (...) {
  }
}

void
report_unattributed_error(std::string_view message) {
  std::cerr << "Vulkan validation error (outside test case): " << message << '\n';
}

class PendingErrorQueue {
public:
  void
  push(std::string_view message) noexcept {
    try {
      const std::lock_guard lock(m_mutex);
      if (m_count == max_pending_errors) {
        ++m_dropped;
        return;
      }
      auto& slot = m_slots[(m_head + m_count) % max_pending_errors];
      slot.size = std::min(message.size(), slot.text.size());
      std::copy_n(message.begin(), slot.size, slot.text.data());
      ++m_count;
      // NOLINTNEXTLINE(bugprone-empty-catch): cannot unwind through Vulkan C ABI
    } catch (...) {
    }
  }

  template <typename Sink>
  void
  flush(Sink&& sink) {
    for (;;) {
      std::string message;
      {
        const std::lock_guard lock(m_mutex);
        if (m_count == 0) {
          if (m_dropped == 0) {
            return;
          }
          message = std::to_string(m_dropped) +
                    " Vulkan validation error messages dropped (queue full)";
          m_dropped = 0;
        } else {
          const auto& slot = m_slots[m_head];
          message.assign(slot.text.data(), slot.size);
          m_head = (m_head + 1) % max_pending_errors;
          --m_count;
        }
      }
      sink(message);
    }
  }

private:
  struct Message {
    std::array<char, max_error_message_size> text{};
    std::size_t size{0};
  };

  std::mutex m_mutex;
  std::array<Message, max_pending_errors> m_slots{};
  std::size_t m_head{0};
  std::size_t m_count{0};
  std::size_t m_dropped{0};
};

PendingErrorQueue g_pending_errors;

void
enqueue_validation_error(std::string_view message) noexcept {
  g_pending_errors.push(message);
}

class VulkanValidationListener final : public Catch::EventListenerBase {
public:
  explicit VulkanValidationListener(Catch::IConfig const* config)
    : EventListenerBase(config) {
    m_previous = pf::gpu::set_validation_error_handler(&enqueue_validation_error);
    pf::gpu::reset_validation_error_count();
  }

  ~VulkanValidationListener() override {
    flush_unattributed();
    pf::gpu::set_validation_error_handler(m_previous);
  }

  void
  testCaseStarting(Catch::TestCaseInfo const&) override {
    // Errors left from the previous test case's teardown cannot be attributed
    // to the upcoming test case, so drain them before its fixture is built.
    flush_unattributed();
  }

  void
  sectionStarting(Catch::SectionInfo const&) override {
    ++m_active_sections;
  }

  void
  sectionEnded(Catch::SectionStats const&) override {
    if (m_active_sections == 0) {
      return;
    }
    --m_active_sections;
    // Listeners run before reporters for sectionEnded, so the cumulative
    // reporter still has the current test's section on its stack and attributes
    // these assertion failures to the right test case.
    g_pending_errors.flush(
        [](std::string_view message) { report_validation_error(message); });
    pf::gpu::reset_validation_error_count();
  }

  void
  testCasePartialEnded(Catch::TestCaseStats const&, std::uint64_t) override {
    flush_unattributed();
  }

  void
  testRunEnded(Catch::TestRunStats const&) override {
    flush_unattributed();
  }

private:
  static void
  flush_unattributed() {
    g_pending_errors.flush(
        [](std::string_view message) { report_unattributed_error(message); });
    pf::gpu::reset_validation_error_count();
  }

  pf::gpu::ValidationErrorHandler m_previous{nullptr};
  std::size_t m_active_sections{0};
};

CATCH_REGISTER_LISTENER(VulkanValidationListener);

} // namespace
