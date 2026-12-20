#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.logging;

namespace pf::log {

namespace {

Record
makeRecord(Level lvl, std::string_view msg) {
  return {.time = std::chrono::system_clock::now(), .level = lvl, .id = 0xAB, .msg = msg};
}

}

PF_TEST_CASE("CombinedBackend satisfies Backend_c", "[log][combined]") {
  ConsoleBackend a;
  ConsoleBackend b;
  CombinedBackend combined(a, b);
  STATIC_REQUIRE(Backend_c<CombinedBackend<ConsoleBackend, ConsoleBackend>>);
  combined.log(makeRecord(Level::INFO, "hi"));
}

PF_TEST_CASE("CombinedBackend fans out to every backend", "[log][combined]") {
  std::ostringstream captured;
  auto* const oldOut = std::cout.rdbuf(captured.rdbuf());
  auto* const oldErr = std::cerr.rdbuf(captured.rdbuf());

  ConsoleBackend a;
  ConsoleBackend b;
  CombinedBackend combined(a, b);
  combined.log(makeRecord(Level::INFO, "fanout"));

  std::cout.rdbuf(oldOut);
  std::cerr.rdbuf(oldErr);

  // two backends => two lines
  std::istringstream stream(captured.str());
  std::string line;
  std::size_t lines = 0;
  while (std::getline(stream, line)) {
    if (!line.empty()) ++lines;
  }
  REQUIRE(lines == 2);
}

PF_TEST_CASE("min_level skips formatting work", "[log][combined]") {
  std::ostringstream captured;
  auto* const oldOut = std::cout.rdbuf(captured.rdbuf());
  auto* const oldErr = std::cerr.rdbuf(captured.rdbuf());

  ConsoleBackend backend;
  backend.min_level = Level::ERROR;
  backend.log(makeRecord(Level::INFO, "should-not-appear"));

  std::cout.rdbuf(oldOut);
  std::cerr.rdbuf(oldErr);

  REQUIRE(captured.str().empty());
}

PF_TEST_CASE("CombinedBackend skips backends below their min_level", "[log][combined]") {
  std::ostringstream captured;
  auto* const oldOut = std::cout.rdbuf(captured.rdbuf());
  auto* const oldErr = std::cerr.rdbuf(captured.rdbuf());

  ConsoleBackend a;
  a.min_level = Level::ERROR;
  ConsoleBackend b;
  b.min_level = Level::TRACE;
  CombinedBackend combined(a, b);
  combined.log(makeRecord(Level::INFO, "partial"));

  std::cout.rdbuf(oldOut);
  std::cerr.rdbuf(oldErr);

  std::istringstream stream(captured.str());
  std::string line;
  std::size_t lines = 0;
  while (std::getline(stream, line)) {
    if (!line.empty()) ++lines;
  }
  REQUIRE(lines == 1);
}

}
