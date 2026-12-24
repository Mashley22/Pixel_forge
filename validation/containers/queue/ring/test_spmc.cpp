#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.containers;
import PixelForge.core;

import PixelForge.validation_helpers;

namespace pf::adapters {

namespace {

constexpr std::size_t BUF_SIZE = 128;

static_assert(
    CompatibleInputRange_c<SPMCRingQueue<std::uint32_t>, std::vector<std::uint32_t>>);
static_assert(
    CompatibleOutputRange_c<SPMCRingQueue<std::uint32_t>, std::vector<std::uint32_t>&>);

static_assert(!CompatibleNothrowOutputRange_c<SPMCRingQueue<pf_vh::ThrowOnMoveAssign>,
                                              std::vector<pf_vh::ThrowOnMoveAssign>&>);
static_assert(CompatibleNothrowOutputRange_c<SPMCRingQueue<std::uint32_t>,
                                             std::vector<std::uint32_t>&>);

} // namespace

PF_TEST_CASE("construction and type traits", "[containers][SPMCRingQueue]") {
  using Queue = SPMCRingQueue<std::uint32_t>;

  SECTION("Traits") {
    static_assert(std::is_same_v<Queue::value_type, std::uint32_t>);
    static_assert(std::is_same_v<Queue::size_type, std::size_t>);
    static_assert(std::is_same_v<Queue::difference_type, std::ptrdiff_t>);
    static_assert(std::is_same_v<Queue::reference, std::uint32_t&>);
    static_assert(std::is_same_v<Queue::const_reference, const std::uint32_t&>);
    static_assert(std::is_same_v<Queue::pointer, std::uint32_t*>);
    static_assert(std::is_same_v<Queue::const_pointer, const std::uint32_t*>);
    static_assert(std::is_same_v<Queue::storage_type, std::uint32_t>);
    static_assert(std::is_same_v<SPMCRingQueue<std::uint32_t>, Queue>);
    static_assert(!std::is_default_constructible_v<Queue>);
    static_assert(!std::is_copy_constructible_v<Queue>);
    static_assert(!std::is_copy_assignable_v<Queue>);
    static_assert(!std::is_move_constructible_v<Queue>);
    static_assert(!std::is_move_assignable_v<Queue>);
  }

  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  Queue queue(storage);

  REQUIRE(queue.capacity() == BUF_SIZE);
  REQUIRE(queue.size() == 0);
  REQUIRE(queue.remaining() == BUF_SIZE);
  REQUIRE(queue.empty());
  REQUIRE_FALSE(queue.full());

  for (const std::byte ele : buf) {
    REQUIRE(ele == std::byte{});
  }

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  SECTION("invalid storage is rejected") {
    auto nullStorage = ObjectStorage<std::uint32_t>{.data = nullptr, .size = BUF_SIZE};
    auto make_null_queue = [&] { Queue candidateQueue(nullStorage); };
    REQUIRE_PF_REQUIRE_FAIL(make_null_queue());

    auto emptyStorage = ObjectStorage<std::uint32_t>{.data = storage.data, .size = 0};
    auto makeEmptyQueue = [&] { Queue candidateQueue(emptyStorage); };
    REQUIRE_PF_REQUIRE_FAIL(makeEmptyQueue());

    alignas(std::uint32_t) std::array<std::byte, 3 * sizeof(std::uint32_t)> oddBuf{};
    auto oddStorage = Buffer::from(oddBuf).as_objects<std::uint32_t>(3);
    auto makeOddQueue = [&] { Queue candidateQueue(oddStorage); };
    REQUIRE_PF_REQUIRE_FAIL(makeOddQueue());
  }
#endif
}

PF_TEST_CASE("try_push and try_pop", "[containers][SPMCRingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, 8 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(8);
  SPMCRingQueue<std::uint32_t> queue(storage);

  REQUIRE_FALSE(queue.try_pop().has_value());

  for (std::uint32_t i = 0; i < 8; ++i) {
    REQUIRE(queue.try_push(i));
  }

  REQUIRE(queue.full());
  REQUIRE(queue.size() == 8);
  REQUIRE(queue.remaining() == 0);
  REQUIRE_FALSE(queue.try_push(99));

  for (std::uint32_t i = 0; i < 8; ++i) {
    const auto popped = queue.try_pop();
    REQUIRE(popped.has_value());
    REQUIRE(*popped == i);
  }

  REQUIRE(queue.empty());
  REQUIRE(queue.size() == 0);
  REQUIRE_FALSE(queue.try_pop().has_value());

  for (std::uint32_t i = 0; i < 24; ++i) {
    REQUIRE(queue.try_push(i));
    const auto popped = queue.try_pop();
    REQUIRE(popped.has_value());
    REQUIRE(*popped == i);
  }
}

PF_TEST_CASE("wait_push and wait_pop", "[containers][SPMCRingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, 8 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(8);
  SPMCRingQueue<std::uint32_t> queue(storage);

  for (std::uint32_t i = 0; i < 8; ++i) {
    REQUIRE(queue.wait_push(i));
  }

  REQUIRE(queue.full());

  std::atomic<bool> poppedAll{false};
  std::atomic<bool> popFailed{false};
  std::thread consumer([&] {
    for (std::uint32_t i = 0; i < 12; ++i) {
      auto popped = queue.wait_pop();
      if (!popped) {
        popFailed.store(true, std::memory_order_release);
        return;
      }
      if (*popped != (i >= 8 ? i - 8 : i)) {
        popFailed.store(true, std::memory_order_release);
        return;
      }
    }
    poppedAll.store(true, std::memory_order_release);
  });

  REQUIRE_FALSE(poppedAll.load(std::memory_order_acquire));
  for (std::uint32_t i = 0; i < 4; ++i) {
    REQUIRE(queue.wait_push(i));
  }

  consumer.join();
  REQUIRE_FALSE(popFailed.load(std::memory_order_acquire));
  REQUIRE(poppedAll.load(std::memory_order_acquire));
  REQUIRE(queue.empty());
}

PF_TEST_CASE("move only values", "[containers][SPMCRingQueue]") {
  alignas(std::unique_ptr<int>) std::array<std::byte, 4 * sizeof(std::unique_ptr<int>)>
      buf{};
  auto storage = Buffer::from(buf).as_objects<std::unique_ptr<int>>(4);
  SPMCRingQueue<std::unique_ptr<int>> queue(storage);

  auto source = std::make_unique<int>(42);
  REQUIRE(queue.try_push(std::move(source)));
  REQUIRE_FALSE(source);

  auto popped = queue.try_pop();
  REQUIRE(popped.has_value());
  REQUIRE(*popped != nullptr);
  REQUIRE(**popped == 42);

  REQUIRE(queue.wait_push(std::make_unique<int>(7)));
  auto waited = queue.wait_pop();
  REQUIRE(waited.has_value());
  REQUIRE(**waited == 7);
  REQUIRE(queue.empty());
}

PF_TEST_CASE("multiple consumers with try_", "[containers][SPMCRingQueue]") {
  constexpr std::size_t consumerCount = 4;
  constexpr std::size_t perProducer = 2000;
  constexpr std::size_t total = perProducer;

  alignas(std::uint32_t) std::array<std::byte, 64 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(64);
  SPMCRingQueue<std::uint32_t> queue(storage);

  std::atomic<bool> start{false};
  std::atomic<std::size_t> popped{0};
  std::vector<std::vector<std::uint32_t>> consumed(consumerCount);

  std::vector<std::thread> consumers;
  consumers.reserve(consumerCount);
  for (std::size_t c = 0; c < consumerCount; ++c) {
    consumers.emplace_back([&, c] {
      std::vector<std::uint32_t>& mine = consumed[c];
      mine.reserve(total / consumerCount);

      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      while (popped.load(std::memory_order_acquire) < total) {
        if (auto popped_ = queue.try_pop()) {
          mine.push_back(*popped_);
          popped.fetch_add(1, std::memory_order_release);
        } else {
          std::this_thread::yield();
        }
      }
    });
  }

  start.store(true, std::memory_order_release);
  for (std::size_t i = 0; i < total; ++i) {
    while (!queue.try_push(static_cast<std::uint32_t>(i))) {
      std::this_thread::yield();
    }
  }

  for (std::thread& consumer : consumers) {
    consumer.join();
  }

  REQUIRE(popped.load(std::memory_order_acquire) == total);

  std::vector<std::uint32_t> all;
  all.reserve(total);
  for (const std::vector<std::uint32_t>& mine : consumed) {
    all.insert(all.end(), mine.begin(), mine.end());
  }

  REQUIRE(all.size() == total);
  std::sort(all.begin(), all.end());
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(all[i] == i);
  }
  REQUIRE(queue.empty());
}

PF_TEST_CASE("multiple consumers with wait_", "[containers][SPMCRingQueue]") {
  constexpr std::size_t consumerCount = 4;
  constexpr std::size_t perProducer = 2000;
  constexpr std::size_t total = perProducer;

  alignas(std::uint32_t) std::array<std::byte, 64 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(64);
  SPMCRingQueue<std::uint32_t> queue(storage);

  std::atomic<bool> start{false};
  std::atomic<bool> popFailed{false};
  std::vector<std::vector<std::uint32_t>> consumed(consumerCount);

  std::vector<std::thread> consumers;
  consumers.reserve(consumerCount);
  for (std::size_t c = 0; c < consumerCount; ++c) {
    consumers.emplace_back([&, c] {
      std::vector<std::uint32_t>& mine = consumed[c];
      mine.reserve(total / consumerCount);

      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t i = 0; i < total / consumerCount; ++i) {
        auto popped = queue.wait_pop();
        if (!popped) {
          popFailed.store(true, std::memory_order_release);
          return;
        }
        mine.push_back(*popped);
      }
    });
  }

  start.store(true, std::memory_order_release);
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(queue.wait_push(static_cast<std::uint32_t>(i)));
  }

  for (std::thread& consumer : consumers) {
    consumer.join();
  }

  REQUIRE_FALSE(popFailed.load(std::memory_order_acquire));

  std::vector<std::uint32_t> all;
  all.reserve(total);
  for (const std::vector<std::uint32_t>& mine : consumed) {
    all.insert(all.end(), mine.begin(), mine.end());
  }

  REQUIRE(all.size() == total);
  std::sort(all.begin(), all.end());
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(all[i] == i);
  }
  REQUIRE(queue.empty());
}

PF_TEST_CASE("try_push_range and try_pop_range", "[containers][SPMCRingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, 8 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(8);
  SPMCRingQueue<std::uint32_t> queue(storage);

  std::vector<std::uint32_t> input{1, 2, 3, 4};
  REQUIRE(queue.try_push_range(input));
  REQUIRE(queue.size() == 4);

  std::vector<std::uint32_t> out(4, 0);
  REQUIRE(queue.try_pop_range(out));
  REQUIRE(out == input);
  REQUIRE(queue.empty());

  SECTION("all or nothing on capacity failure") {
    std::vector<std::uint32_t> big(9, 42);
    REQUIRE_FALSE(queue.try_push_range(big));
    REQUIRE(queue.empty());

    REQUIRE_FALSE(queue.try_pop_range(out));
    REQUIRE(queue.try_push_range(std::vector<std::uint32_t>{5, 6}));
    REQUIRE_FALSE(queue.try_pop_range(out));
    REQUIRE(queue.size() == 2);
    REQUIRE(queue.try_push_range(std::vector<std::uint32_t>{7, 8, 9, 10, 11}));
    REQUIRE_FALSE(queue.try_push_range(std::vector<std::uint32_t>{12, 13}));
    REQUIRE(queue.size() == 7);

    std::vector<std::uint32_t> small(7, 0);
    REQUIRE(queue.try_pop_range(small));
    REQUIRE(small == std::vector<std::uint32_t>{5, 6, 7, 8, 9, 10, 11});
    REQUIRE(queue.empty());
  }

  SECTION("empty ranges succeed") {
    std::vector<std::uint32_t> emptyIn;
    std::vector<std::uint32_t> emptyOut;
    REQUIRE(queue.try_push_range(emptyIn));
    REQUIRE(queue.try_pop_range(emptyOut));
    REQUIRE(queue.empty());
  }
}

PF_TEST_CASE("wait_push_range and wait_pop_range", "[containers][SPMCRingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, 8 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(8);
  SPMCRingQueue<std::uint32_t> queue(storage);

  REQUIRE(queue.wait_push_range(std::vector<std::uint32_t>{0, 1, 2, 3}));
  REQUIRE(queue.wait_push_range(std::vector<std::uint32_t>{4, 5, 6, 7}));

  std::vector<std::uint32_t> received;
  std::thread consumer([&] {
    std::vector<std::uint32_t> out(4, 0);
    queue.wait_pop_range(out);
    received.insert(received.end(), out.begin(), out.end());
    queue.wait_pop_range(out);
    received.insert(received.end(), out.begin(), out.end());
  });

  REQUIRE(queue.wait_push_range(std::vector<std::uint32_t>{8, 9, 10, 11}));
  consumer.join();
  REQUIRE(received == (std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5, 6, 7}));
  std::vector<std::uint32_t> out(4, 0);
  REQUIRE(queue.wait_pop_range(out));
  REQUIRE(out == std::vector<std::uint32_t>{8, 9, 10, 11});
  REQUIRE(queue.empty());
}

PF_TEST_CASE("range concurrency", "[containers][SPMCRingQueue]") {
  constexpr std::size_t consumerCount = 4;
  constexpr std::size_t batchSize = 4;
  constexpr std::size_t batchesPerConsumer = 500;
  constexpr std::size_t total = consumerCount * batchSize * batchesPerConsumer;

  alignas(std::uint32_t) std::array<std::byte, 64 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(64);
  SPMCRingQueue<std::uint32_t> queue(storage);

  std::atomic<bool> start{false};
  std::atomic<std::size_t> consumedCount{0};
  std::vector<std::vector<std::uint32_t>> consumed(consumerCount);

  std::vector<std::thread> consumers;
  consumers.reserve(consumerCount);
  for (std::size_t c = 0; c < consumerCount; ++c) {
    consumers.emplace_back([&, c] {
      consumed[c].reserve(batchSize * batchesPerConsumer);
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      std::array<std::uint32_t, batchSize> batch{};
      for (std::size_t b = 0; b < batchesPerConsumer; ++b) {
        if (!queue.wait_pop_range(batch)) {
          return;
        }
        consumed[c].insert(consumed[c].end(), batch.begin(), batch.end());
        consumedCount.fetch_add(batchSize, std::memory_order_release);
      }
    });
  }

  start.store(true, std::memory_order_release);
  for (std::size_t v = 0; v < total / batchSize; ++v) {
    std::array<std::uint32_t, batchSize> batch{};
    for (std::size_t i = 0; i < batchSize; ++i) {
      batch[i] = static_cast<std::uint32_t>(v * batchSize + i);
    }
    REQUIRE(queue.wait_push_range(batch));
  }

  for (std::thread& consumer : consumers) {
    consumer.join();
  }

  REQUIRE(consumedCount.load(std::memory_order_acquire) == total);
  std::vector<std::uint32_t> all;
  all.reserve(total);
  for (const auto& mine : consumed) {
    all.insert(all.end(), mine.begin(), mine.end());
  }
  std::sort(all.begin(), all.end());
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(all[i] == static_cast<std::uint32_t>(i));
  }
  REQUIRE(queue.empty());
}

} // namespace pf::adapters
