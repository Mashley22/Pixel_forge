#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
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
    CompatibleInputRange_c<MPSCRingQueue<std::uint32_t>, std::vector<std::uint32_t>>);
static_assert(
    CompatibleOutputRange_c<MPSCRingQueue<std::uint32_t>, std::vector<std::uint32_t>&>);

static_assert(!CompatibleNothrowInputRange_c<MPSCRingQueue<pf_vh::ThrowOnCopy>,
                                             std::vector<pf_vh::ThrowOnCopy>&>);
static_assert(CompatibleNothrowInputRange_c<MPSCRingQueue<std::uint32_t>,
                                            std::vector<std::uint32_t>&>);

} // namespace

PF_TEST_CASE("construction and type traits", "[containers][MPSCRingQueue]") {
  using Queue = MPSCRingQueue<std::uint32_t>;

  SECTION("Traits") {
    static_assert(std::is_same_v<Queue::value_type, std::uint32_t>);
    static_assert(std::is_same_v<Queue::size_type, std::size_t>);
    static_assert(std::is_same_v<Queue::difference_type, std::ptrdiff_t>);
    static_assert(std::is_same_v<Queue::reference, std::uint32_t&>);
    static_assert(std::is_same_v<Queue::const_reference, const std::uint32_t&>);
    static_assert(std::is_same_v<Queue::pointer, std::uint32_t*>);
    static_assert(std::is_same_v<Queue::const_pointer, const std::uint32_t*>);
    static_assert(std::is_same_v<Queue::storage_type, std::uint32_t>);
    static_assert(std::is_same_v<MPSCRingQueue<std::uint32_t>, Queue>);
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

PF_TEST_CASE("try_push and try_pop", "[containers][MPSCRingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, 8 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(8);
  MPSCRingQueue<std::uint32_t> queue(storage);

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

PF_TEST_CASE("wait_push and wait_pop", "[containers][MPSCRingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, 8 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(8);
  MPSCRingQueue<std::uint32_t> queue(storage);

  for (std::uint32_t i = 0; i < 8; ++i) {
    REQUIRE(queue.wait_push(i));
  }

  REQUIRE(queue.full());

  std::atomic<bool> pushed{false};
  std::atomic<bool> pushFailed{false};
  std::thread producer([&] {
    for (std::uint32_t i = 0; i < 4; ++i) {
      if (!queue.wait_push(i)) {
        pushFailed.store(true, std::memory_order_release);
        return;
      }
    }
    pushed.store(true, std::memory_order_release);
  });

  REQUIRE_FALSE(pushed.load(std::memory_order_acquire));
  for (std::uint32_t i = 0; i < 12; ++i) {
    const auto popped = queue.wait_pop();
    REQUIRE(popped.has_value());
    REQUIRE(*popped == (i >= 8 ? i - 8 : i));
  }

  producer.join();
  REQUIRE_FALSE(pushFailed.load(std::memory_order_acquire));
  REQUIRE(pushed.load(std::memory_order_acquire));
  REQUIRE(queue.empty());
}

PF_TEST_CASE("move only values", "[containers][MPSCRingQueue]") {
  alignas(std::unique_ptr<int>) std::array<std::byte, 4 * sizeof(std::unique_ptr<int>)>
      buf{};
  auto storage = Buffer::from(buf).as_objects<std::unique_ptr<int>>(4);
  MPSCRingQueue<std::unique_ptr<int>> queue(storage);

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

PF_TEST_CASE("multiple producers with try_", "[containers][MPSCRingQueue]") {
  constexpr std::size_t producerCount = 4;
  constexpr std::size_t perProducer = 2000;
  constexpr std::size_t total = producerCount * perProducer;

  alignas(std::uint32_t) std::array<std::byte, 64 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(64);
  MPSCRingQueue<std::uint32_t> queue(storage);

  std::atomic<bool> start{false};
  std::vector<std::uint32_t> consumed;
  consumed.reserve(total);

  std::vector<std::thread> producers;
  producers.reserve(producerCount);
  for (std::size_t p = 0; p < producerCount; ++p) {
    producers.emplace_back([&, p] {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t i = 0; i < perProducer; ++i) {
        while (!queue.try_push(static_cast<std::uint32_t>(p * perProducer + i))) {
          std::this_thread::yield();
        }
      }
    });
  }

  start.store(true, std::memory_order_release);
  while (consumed.size() < total) {
    if (auto popped = queue.try_pop()) {
      consumed.push_back(*popped);
    } else {
      std::this_thread::yield();
    }
  }

  for (std::thread& producer : producers) {
    producer.join();
  }

  REQUIRE(consumed.size() == total);
  std::sort(consumed.begin(), consumed.end());
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(consumed[i] == i);
  }
  REQUIRE(queue.empty());
}

PF_TEST_CASE("multiple producers with wait_", "[containers][MPSCRingQueue]") {
  constexpr std::size_t producerCount = 4;
  constexpr std::size_t perProducer = 2000;
  constexpr std::size_t total = producerCount * perProducer;

  alignas(std::uint32_t) std::array<std::byte, 64 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(64);
  MPSCRingQueue<std::uint32_t> queue(storage);

  std::atomic<bool> start{false};
  std::atomic<bool> pushFailed{false};
  std::vector<std::uint32_t> consumed;
  consumed.reserve(total);

  std::vector<std::thread> producers;
  producers.reserve(producerCount);
  for (std::size_t p = 0; p < producerCount; ++p) {
    producers.emplace_back([&, p] {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t i = 0; i < perProducer; ++i) {
        if (!queue.wait_push(static_cast<std::uint32_t>(p * perProducer + i))) {
          pushFailed.store(true, std::memory_order_release);
          return;
        }
      }
    });
  }

  start.store(true, std::memory_order_release);
  for (std::size_t i = 0; i < total; ++i) {
    auto popped = queue.wait_pop();
    REQUIRE(popped.has_value());
    consumed.push_back(*popped);
  }

  for (std::thread& producer : producers) {
    producer.join();
  }

  REQUIRE_FALSE(pushFailed.load(std::memory_order_acquire));
  REQUIRE(consumed.size() == total);
  std::sort(consumed.begin(), consumed.end());
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(consumed[i] == i);
  }
  REQUIRE(queue.empty());
}

PF_TEST_CASE("try_push_range and try_pop_range", "[containers][MPSCRingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, 8 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(8);
  MPSCRingQueue<std::uint32_t> queue(storage);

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

PF_TEST_CASE("wait_push_range and wait_pop_range", "[containers][MPSCRingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, 8 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(8);
  MPSCRingQueue<std::uint32_t> queue(storage);

  REQUIRE(queue.wait_push_range(std::vector<std::uint32_t>{0, 1, 2, 3}));
  std::atomic<bool> pushed{false};
  std::thread producer([&] {
    pushed.store(queue.wait_push_range(std::vector<std::uint32_t>{4, 5, 6, 7}),
                 std::memory_order_release);
  });

  std::vector<std::uint32_t> out(4, 0);
  REQUIRE(queue.wait_pop_range(out));
  REQUIRE(out == std::vector<std::uint32_t>{0, 1, 2, 3});

  producer.join();
  REQUIRE(pushed.load(std::memory_order_acquire));
  REQUIRE(queue.wait_pop_range(out));
  REQUIRE(out == std::vector<std::uint32_t>{4, 5, 6, 7});
  REQUIRE(queue.empty());
}

PF_TEST_CASE("try_pop_range sized from queue.size()", "[containers][MPSCRingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  MPSCRingQueue<std::uint32_t> queue(storage);

  constexpr std::array<std::size_t, 7> counts{
      0, 1, 3, BUF_SIZE / 2, BUF_SIZE, 17, BUF_SIZE - 17};
  std::uint32_t nextValue = 0;

  SECTION("span across wraps") {
    for (std::size_t round = 0; round < 4; round++) {
      for (const std::size_t count : counts) {
        std::vector<std::uint32_t> input(count);
        for (auto& value : input) {
          value = nextValue++;
        }
        REQUIRE(queue.try_push_range(input));

        const std::size_t n = queue.size();
        REQUIRE(n == count);

        std::array<std::uint32_t, BUF_SIZE> buffer{};
        std::span<std::uint32_t> out{buffer.data(), n};
        REQUIRE(queue.try_pop_range(out));
        REQUIRE(std::equal(out.begin(), out.end(), input.begin()));
        REQUIRE(queue.empty());
      }
    }
  }

  SECTION("vector") {
    for (const std::size_t count : counts) {
      std::vector<std::uint32_t> input(count);
      for (auto& value : input) {
        value = nextValue++;
      }
      REQUIRE(queue.try_push_range(input));

      const std::size_t n = queue.size();
      REQUIRE(n == count);

      std::vector<std::uint32_t> out(n, 0);
      REQUIRE(queue.try_pop_range(out));
      REQUIRE(out == input);
      REQUIRE(queue.empty());
    }
  }
}

PF_TEST_CASE("concurrent producers and size derived try_pop_range",
             "[containers][MPSCRingQueue]") {
  constexpr std::size_t producerCount = 4;
  constexpr std::size_t perProducer = 2000;
  constexpr std::size_t total = producerCount * perProducer;
  constexpr std::size_t OUTPUT_CAPACITY = 16;

  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  MPSCRingQueue<std::uint32_t> queue(storage);

  std::atomic<bool> start{false};
  std::atomic<bool> popFailed{false};
  std::vector<std::uint32_t> consumed;
  consumed.reserve(total);

  std::thread consumer([&] {
    std::array<std::uint32_t, OUTPUT_CAPACITY> buffer{};
    while (consumed.size() < total) {
      const std::size_t n = std::min(queue.size(), OUTPUT_CAPACITY);
      if (n == 0) {
        std::this_thread::yield();
        continue;
      }
      std::span<std::uint32_t> out{buffer.data(), n};
      if (!queue.try_pop_range(out)) {
        popFailed.store(true, std::memory_order_release);
        return;
      }
      consumed.insert(consumed.end(), out.begin(), out.end());
    }
  });

  std::vector<std::thread> producers;
  producers.reserve(producerCount);
  for (std::size_t p = 0; p < producerCount; ++p) {
    producers.emplace_back([&, p] {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t i = 0; i < perProducer; ++i) {
        while (!queue.try_push(static_cast<std::uint32_t>(p * perProducer + i))) {
          if (popFailed.load(std::memory_order_acquire)) {
            return;
          }
          std::this_thread::yield();
        }
      }
    });
  }

  start.store(true, std::memory_order_release);
  for (std::thread& producer : producers) {
    producer.join();
  }
  consumer.join();

  REQUIRE_FALSE(popFailed.load(std::memory_order_acquire));
  REQUIRE(consumed.size() == total);
  std::sort(consumed.begin(), consumed.end());
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(consumed[i] == static_cast<std::uint32_t>(i));
  }
  REQUIRE(queue.empty());
}

PF_TEST_CASE("range concurrency", "[containers][MPSCRingQueue]") {
  constexpr std::size_t producerCount = 4;
  constexpr std::size_t batchSize = 4;
  constexpr std::size_t batchesPerProducer = 500;
  constexpr std::size_t total = producerCount * batchSize * batchesPerProducer;

  alignas(std::uint32_t) std::array<std::byte, 64 * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(64);
  MPSCRingQueue<std::uint32_t> queue(storage);

  std::atomic<bool> start{false};
  std::vector<std::uint32_t> consumed;
  consumed.reserve(total);

  std::thread consumer([&] {
    std::array<std::uint32_t, batchSize> batch{};
    while (consumed.size() < total) {
      if (queue.try_pop_range(batch)) {
        consumed.insert(consumed.end(), batch.begin(), batch.end());
      } else {
        std::this_thread::yield();
      }
    }
  });

  std::vector<std::thread> producers;
  producers.reserve(producerCount);
  for (std::size_t p = 0; p < producerCount; ++p) {
    producers.emplace_back([&, p] {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t b = 0; b < batchesPerProducer; ++b) {
        std::array<std::uint32_t, batchSize> batch{};
        for (std::size_t i = 0; i < batchSize; ++i) {
          batch[i] = static_cast<std::uint32_t>(p * batchesPerProducer * batchSize +
                                                b * batchSize + i);
        }
        if (!queue.wait_push_range(batch)) {
          return;
        }
      }
    });
  }

  start.store(true, std::memory_order_release);
  for (std::thread& producer : producers) {
    producer.join();
  }
  consumer.join();

  REQUIRE(consumed.size() == total);
  std::sort(consumed.begin(), consumed.end());
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(consumed[i] == static_cast<std::uint32_t>(i));
  }
  REQUIRE(queue.empty());
}

} // namespace pf::adapters
