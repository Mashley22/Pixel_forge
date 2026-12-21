import Benchpp;
import PixelForge.core;
import PixelForge.logging.backends.fast;

#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <new>
#include <string>
#include <string_view>

#include <catch2/catch_all.hpp>

#include <PixelForge/core/macros.hpp>

// Baseline (before-numbers) for the fast log backend hot path: auditor M5
// notes Block::add_record walks the payload chain more than once per
// record (max_remaining_payload_capacity -> last_payload, then again to
// link the new payload), so filling a block costs O(records^2) chain steps
// per block. These benches measure that cost as-is; no optimisation is
// applied here. Re-run after the planned tail-cache change to compare.
//
// ConsoleBackend::log is deliberately NOT benched: it takes a mutex and
// writes to stdout/stderr, so it would measure I/O (and spam output).
// ConsoleBackend::format_line is the pure comparator: the formatting cost
// the fast path avoids by storing the raw message bytes.
//
// Results are machine- and build-flag-dependent; re-run on the same machine
// to compare before/after.

namespace pf::log::fast_backend {

namespace {

constexpr std::size_t blocks_per_run = 10000;
constexpr std::size_t run_count = 5;
constexpr std::size_t warmup_iterations = 100;

class BlockFixture {
public:
  BlockFixture() = default;
  BlockFixture(const BlockFixture&) = delete;
  BlockFixture&
  operator=(const BlockFixture&) = delete;
  BlockFixture(BlockFixture&&) = delete;
  BlockFixture&
  operator=(BlockFixture&&) = delete;

  Block*
  raw() noexcept {
    return pf::pointer_cast<Block*>(m_storage.data());
  }

  void
  reset() noexcept {
    if (m_constructed) {
      std::destroy_at(raw());
    }
    std::construct_at(raw());
    m_constructed = true;
  }

  ~BlockFixture() {
    if (m_constructed) {
      std::destroy_at(raw());
    }
  }

private:
  alignas(Block) std::array<std::byte, block_size> m_storage{};
  bool m_constructed = false;
};

struct FillResult {
  std::size_t records = 0;
  std::uint64_t sink = 0;
};

// Accumulates returned byte counts and the block's first payload size
// into `sink` to defeat dead-code elimination.
[[nodiscard]] FillResult
fill_block(Block& block, const Record& record) {
  FillResult result{};
  while (true) {
    const std::size_t recorded = block.add_record(record);
    if (recorded == 0) {
      break;
    }
    result.sink += recorded;
    ++result.records;
  }
  result.sink += block.first()->size;
  return result;
}

Record
make_record(std::string_view msg) {
  return Record{.time = std::chrono::system_clock::time_point{},
                .level = Level::Info,
                .id = 1,
                .msg = msg};
}

void
print_result(std::string_view label,
             std::size_t msg_size,
             std::size_t records_per_block,
             std::size_t total_records,
             const benchpp::Timer& timer,
             std::uint64_t sink) {
  const auto stats = benchpp::Stats<benchpp::TimeCount_t>::generate(timer.times());
  const double records_sec =
      static_cast<double>(total_records) * 1'000'000'000.0 / stats.mean / run_count;
  const double ns_per_record =
      stats.mean * static_cast<double>(run_count) / static_cast<double>(total_records);

  std::cout << "[pv_fast_block] " << label << " msg_bytes=" << msg_size
            << " block_bytes=" << block_size << " records_per_block=" << records_per_block
            << " records_per_run=" << total_records / run_count << " runs=" << run_count
            << " mean_ns_per_run=" << stats.mean << " ns_per_record=" << ns_per_record
            << " records_sec=" << records_sec << " sink=" << sink << '\n';
}

void
bench_add_record(std::string_view label, const std::string& msg) {
  const Record record = make_record(msg);
  BlockFixture fixture{};

  // Untimed probe for per-block records/sink to validate the timed sink.
  fixture.reset();
  const FillResult probe = fill_block(*fixture.raw(), record);
  REQUIRE(probe.records > 0);

  // Warm-up so first-touch costs are not charged to the timed runs.
  for (std::size_t i = 0; i < warmup_iterations; ++i) {
    fixture.reset();
    (void) fill_block(*fixture.raw(), record);
  }

  benchpp::Timer timer{};
  std::uint64_t sink = 0;
  for (std::size_t run = 0; run < run_count; ++run) {
    timer.start();
    for (std::size_t i = 0; i < blocks_per_run; ++i) {
      fixture.reset();
      const FillResult filled = fill_block(*fixture.raw(), record);
      sink += filled.sink;
    }
    timer.stop();
    timer.recordAndReset();
  }

  const std::uint64_t expected_sink =
      static_cast<std::uint64_t>(run_count * blocks_per_run) * probe.sink;
  REQUIRE(sink == expected_sink);

  print_result(label,
               msg.size(),
               probe.records,
               run_count * blocks_per_run * probe.records,
               timer,
               sink);
}

void
bench_format_line(const std::string& msg, std::size_t records_per_block) {
  const Record record = make_record(msg);
  const std::size_t records_per_run = blocks_per_run * records_per_block;

  std::array<char, ConsoleBackend::line_buf_size> buf{};

  benchpp::Timer timer{};
  std::uint64_t sink = 0;
  for (std::size_t run = 0; run < run_count; ++run) {
    timer.start();
    for (std::size_t i = 0; i < records_per_run; ++i) {
      const std::size_t written = ConsoleBackend::format_line(record, buf);
      sink += written;
      sink += static_cast<unsigned char>(buf.front());
    }
    timer.stop();
    timer.recordAndReset();
  }

  REQUIRE(sink > 0);
  print_result("ConsoleBackend::format_line",
               msg.size(),
               records_per_block,
               run_count * records_per_run,
               timer,
               sink);
}

// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
TEST_CASE("Block::add_record baseline", "[log][backends][fast][perf]") {
  const std::string msg_1(1, 'x');
  const std::string msg_8(8, 'x');
  const std::string msg_64(64, 'x');

  bench_add_record("Block::add_record 1-byte (many payloads)", msg_1);
  bench_add_record("Block::add_record 8-byte", msg_8);
  bench_add_record("Block::add_record 64-byte", msg_64);
}

// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
TEST_CASE("ConsoleBackend::format_line comparator", "[log][perf]") {
  const std::string msg_1(1, 'x');
  const std::string msg_8(8, 'x');
  const std::string msg_64(64, 'x');

  // Match add_record's records-per-block so runs are comparable.
  const auto records_per_block = [](const std::string& msg) {
    BlockFixture fixture{};
    fixture.reset();
    return fill_block(*fixture.raw(), make_record(msg)).records;
  };

  bench_format_line(msg_1, records_per_block(msg_1));
  bench_format_line(msg_8, records_per_block(msg_8));
  bench_format_line(msg_64, records_per_block(msg_64));
}

}

}
