#include <chrono>
#include <concepts>
#include <cstddef>
#include <string>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.logging;

namespace {

struct CaptureBackend {
  pf::log::Record last{};
  std::string last_msg{};
  std::size_t calls{0};
  pf::log::Level min_level{pf::log::Level::TRACE};

  void
  log(const pf::log::Record& record) {
    last = record;
    last_msg.assign(record.msg);
    last.msg = last_msg;
    ++calls;
  }
};

struct NoThresholdBackend {
  pf::log::Record last{};
  std::size_t calls{0};

  void
  log(const pf::log::Record& record) {
    last = record;
    ++calls;
  }
};

struct StaticThresholdBackend {
  static constexpr pf::log::Level min_level = pf::log::Level::WARNING;
  std::size_t calls{0};

  void
  log(const pf::log::Record&) {
    ++calls;
  }
};

struct MethodThresholdBackend {
  pf::log::Level threshold{pf::log::Level::ERROR};
  std::size_t calls{0};

  [[nodiscard]] pf::log::Level
  min_level() const {
    return threshold;
  }

  void
  log(const pf::log::Record&) {
    ++calls;
  }
};

void
emit_through_ref(pf::log::LoggerRef logger) {
  logger.info("answer {}", 42);
}

}

PF_TEST_CASE("LoggerRef accepts Backend_c implementations", "[log][logger_ref]") {
  STATIC_REQUIRE(pf::log::Backend_c<CaptureBackend>);
  STATIC_REQUIRE(pf::log::Backend_c<pf::log::LoggerRef>);
  STATIC_REQUIRE(!std::constructible_from<pf::log::LoggerRef, int>);
  STATIC_REQUIRE(!std::constructible_from<pf::log::LoggerRef, const CaptureBackend&>);

  CaptureBackend backend;
  pf::log::LoggerRef logger = backend;
  REQUIRE(logger.min_level() == pf::log::Level::TRACE);
  REQUIRE(logger.should_log(pf::log::Level::TRACE));

  logger.log(pf::log::Record{
      .time = std::chrono::system_clock::now(),
      .level = pf::log::Level::DEBUG,
      .id = 7,
      .msg = "record",
  });

  REQUIRE(backend.calls == 1);
  REQUIRE(backend.last.id == 7);
  REQUIRE(backend.last.msg == "record");
}

PF_TEST_CASE("LoggerRef formatting helpers log through the erased reference",
             "[log][logger_ref]") {
  CaptureBackend backend;
  emit_through_ref(backend);

  REQUIRE(backend.calls == 1);
  REQUIRE(backend.last.level == pf::log::Level::INFO);
  REQUIRE(backend.last.msg == "answer 42");

  pf::log::LoggerRef logger = backend;
  logger.log(pf::log::Level::DEBUG, "value {}", 7);
  REQUIRE(backend.calls == 2);
  REQUIRE(backend.last.level == pf::log::Level::DEBUG);
  REQUIRE(backend.last.msg == "value 7");

  logger.trace("trace");
  logger.debug("debug");
  logger.info("info");
  logger.warning("warning");
  logger.error("error");

  REQUIRE(backend.calls == 7);
  REQUIRE(backend.last.level == pf::log::Level::ERROR);
  REQUIRE(backend.last.msg == "error");

  logger.info("{}", std::string_view{});
  REQUIRE(backend.calls == 7);

  const std::string long_message(600, 'x');
  logger.info("{}", long_message);
  REQUIRE(backend.calls == 8);
  REQUIRE(backend.last.msg.size() == pf::log::LoggerRef::message_buf_size);
  REQUIRE(backend.last.msg ==
          std::string_view(long_message).substr(0, pf::log::LoggerRef::message_buf_size));
}

PF_TEST_CASE("LoggerRef skips records below the referenced min_level",
             "[log][logger_ref]") {
  CaptureBackend backend;
  backend.min_level = pf::log::Level::WARNING;
  pf::log::LoggerRef logger = backend;

  REQUIRE(logger.min_level() == pf::log::Level::WARNING);
  REQUIRE(!logger.should_log(pf::log::Level::INFO));
  REQUIRE(logger.should_log(pf::log::Level::WARNING));

  logger.info("filtered {}", 1);
  logger.warning("emitted {}", 2);

  REQUIRE(backend.calls == 1);
  REQUIRE(backend.last.level == pf::log::Level::WARNING);
  REQUIRE(backend.last.msg == "emitted 2");

  backend.min_level = pf::log::Level::ERROR;
  REQUIRE(logger.min_level() == pf::log::Level::ERROR);
  logger.warning("filtered again");
  logger.log(pf::log::Record{
      .time = std::chrono::system_clock::now(),
      .level = pf::log::Level::WARNING,
      .id = 7,
      .msg = "filtered record",
  });
  REQUIRE(backend.calls == 1);
}

PF_TEST_CASE("LoggerRef supports static and method min_level forms",
             "[log][logger_ref]") {
  StaticThresholdBackend static_backend;
  pf::log::LoggerRef static_logger = static_backend;
  REQUIRE(static_logger.min_level() == pf::log::Level::WARNING);
  static_logger.info("skip");
  static_logger.warning("keep");
  REQUIRE(static_backend.calls == 1);

  MethodThresholdBackend method_backend;
  pf::log::LoggerRef method_logger = method_backend;
  REQUIRE(method_logger.min_level() == pf::log::Level::ERROR);
  method_logger.warning("skip");
  method_backend.threshold = pf::log::Level::INFO;
  REQUIRE(method_logger.min_level() == pf::log::Level::INFO);
  method_logger.info("keep");
  REQUIRE(method_backend.calls == 1);

  NoThresholdBackend no_threshold;
  pf::log::LoggerRef no_threshold_logger = no_threshold;
  REQUIRE(no_threshold_logger.min_level() == pf::log::Level::TRACE);
  no_threshold_logger.trace("keep");
  REQUIRE(no_threshold.calls == 1);

  no_threshold_logger.log(pf::log::Record{
      .time = std::chrono::system_clock::now(),
      .level = pf::log::Level::WARNING,
      .id = 7,
      .msg = "direct",
  });
  REQUIRE(no_threshold.calls == 2);
  REQUIRE(no_threshold.last.msg == "direct");
}

PF_TEST_CASE("LoggerRef over CombinedBackend folds min_level", "[log][logger_ref]") {
  CaptureBackend a;
  CaptureBackend b;
  a.min_level = pf::log::Level::WARNING;
  b.min_level = pf::log::Level::ERROR;
  pf::log::CombinedBackend combined(a, b);
  REQUIRE(combined.min_level() == pf::log::Level::WARNING);

  pf::log::LoggerRef logger = combined;
  REQUIRE(logger.min_level() == pf::log::Level::WARNING);
  logger.info("filtered");
  REQUIRE(a.calls == 0);
  REQUIRE(b.calls == 0);

  logger.warning("only a");
  REQUIRE(a.calls == 1);
  REQUIRE(b.calls == 0);

  a.min_level = pf::log::Level::ERROR;
  b.min_level = pf::log::Level::WARNING;
  REQUIRE(combined.min_level() == pf::log::Level::WARNING);
  logger.warning("only b");
  REQUIRE(a.calls == 1);
  REQUIRE(b.calls == 1);
}
