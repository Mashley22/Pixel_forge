#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <thread>
#include <vector>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.containers;
import PixelForge.core;

import PixelForge.validation_helpers;

constexpr auto BUF_SIZE = 128;

namespace pf::adapters {

namespace {

alignas(pf_vh::LifeTimeTracker)
    std::array<std::byte, BUF_SIZE * sizeof(pf_vh::LifeTimeTracker)> M_buf;
pf_vh::LifeTimeTracker* M_p_buf = reinterpret_cast<pf_vh::LifeTimeTracker*>(M_buf.data());
auto M_buf_storage = Buffer::from(M_buf).as_objects<pf_vh::LifeTimeTracker>(BUF_SIZE);

static_assert(
    CompatibleInputRange_c<SPSCRingQueue<std::uint32_t>, std::vector<std::uint32_t>>);
static_assert(
    CompatibleOutputRange_c<SPSCRingQueue<std::uint32_t>, std::span<std::uint32_t>>);
static_assert(!CompatibleNothrowInputRange_c<SPSCRingQueue<pf_vh::ThrowOnCopy>,
                                             std::vector<pf_vh::ThrowOnCopy>&>);

}

PF_TEST_CASE("basic", "[containers][SPSCQueue]") {

  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  SPSCRingQueue<std::uint32_t> queue(storage);

  SECTION("buffer untouched") {
    for (std::byte ele : buf) {
      REQUIRE(ele == std::byte{});
    }
  }

  SECTION("basic properties") {
    REQUIRE(queue.capacity() == BUF_SIZE);
    REQUIRE(queue.empty());
    REQUIRE(!queue.full());
    REQUIRE(queue.data() == storage.data);
    REQUIRE(queue.size() == 0);
    REQUIRE(queue.remaining() == BUF_SIZE);
  }

  SECTION("span constructor") {
    std::span<std::byte> spanBuf(buf);
    SPSCRingQueue<std::uint32_t> spanQueue(
        Buffer::from(spanBuf).as_objects<std::uint32_t>(BUF_SIZE));
    REQUIRE(spanQueue.capacity() == BUF_SIZE);
    REQUIRE(spanQueue.data() == storage.data);
    REQUIRE(spanQueue.empty());
  }

  SECTION("size and remaining tracking") {
    for (std::size_t i = 0; i < BUF_SIZE; i++) {
      REQUIRE(queue.size() == i);
      REQUIRE(queue.remaining() == BUF_SIZE - i);
      REQUIRE(!queue.full());
      REQUIRE(queue.try_push(static_cast<std::uint32_t>(i)));
    }

    REQUIRE(queue.full());
    REQUIRE(queue.size() == BUF_SIZE);
    REQUIRE(queue.remaining() == 0);

    for (std::size_t i = 0; i < BUF_SIZE; i++) {
      REQUIRE(queue.size() == BUF_SIZE - i);
      REQUIRE(queue.remaining() == i);
      std::optional<std::uint32_t> val = queue.try_pop();
      REQUIRE(val.has_value());
    }

    REQUIRE(queue.empty());
    REQUIRE(queue.size() == 0);
    REQUIRE(queue.remaining() == BUF_SIZE);
  }

  SECTION("front and back") {
    for (std::size_t i = 0; i < 10; i++) {
      REQUIRE(queue.try_push(static_cast<std::uint32_t>(i + 1)));
      REQUIRE(!queue.empty());
      REQUIRE(queue.front() == 1);
      // NOTE: only safe while head has not wrapped past capacity
      REQUIRE(queue.back() == i + 1);
    }
    REQUIRE(queue.size() == 10);
  }
}

PF_TEST_CASE("fifo order across wraps", "[containers][SPSCQueue]") {

  constexpr auto ROUNDS = 5;

  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  SPSCRingQueue<std::uint32_t> queue(storage);

  SECTION("full rounds") {
    std::uint32_t nextValue = 0;

    for (int round = 0; round < ROUNDS; round++) {
      for (std::size_t i = 0; i < BUF_SIZE; i++) {
        REQUIRE(queue.try_push(nextValue));
        nextValue++;
      }

      REQUIRE(queue.full());
      REQUIRE(!queue.try_push(0));

      for (std::size_t i = 0; i < BUF_SIZE; i++) {
        const auto expected =
            static_cast<std::uint32_t>(round * BUF_SIZE + static_cast<int>(i));
        std::optional<std::uint32_t> val = queue.try_pop();
        REQUIRE(val.has_value());
        REQUIRE(val.value() == expected);
      }

      REQUIRE(queue.empty());
      REQUIRE(!queue.try_pop().has_value());
    }
  }

  SECTION("interleaved push pop across wraps") {
    std::uint32_t pushed = 0;
    std::uint32_t popped = 0;

    for (int round = 0; round < 100; round++) {
      for (int j = 0; j < 3; j++) {
        REQUIRE(queue.try_push(pushed));
        pushed++;
      }

      for (int j = 0; j < 2; j++) {
        std::optional<std::uint32_t> val = queue.try_pop();
        REQUIRE(val.has_value());
        REQUIRE(val.value() == popped);
        popped++;
      }
    }

    while (!queue.empty()) {
      std::optional<std::uint32_t> val = queue.try_pop();
      REQUIRE(val.has_value());
      REQUIRE(val.value() == popped);
      popped++;
    }

    REQUIRE(pushed == popped);
    REQUIRE(queue.empty());
  }
}

PF_TEST_CASE("error policies", "[containers][SPSCQueue]") {

  using Queue = SPSCRingQueue<std::uint32_t>;

  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  Queue queue(storage);

  SECTION("pop on empty") {
    REQUIRE(!queue.try_pop().has_value());
    REQUIRE_THROWS_AS(queue.pop(), Queue::EmptyError);
    REQUIRE(queue.empty());
  }

  SECTION("push on full") {
    for (std::size_t i = 0; i < BUF_SIZE; i++) {
      REQUIRE(queue.try_push(static_cast<std::uint32_t>(i)));
    }
    REQUIRE(queue.full());

    REQUIRE(!queue.try_push(0));
    REQUIRE_THROWS_AS(queue.push(std::uint32_t{9}), Queue::FullError);
    REQUIRE_THROWS_AS(queue.emplace(std::uint32_t{9}), Queue::FullError);

    REQUIRE(queue.size() == BUF_SIZE);
    REQUIRE(queue.front() == 0);
  }

  SECTION("unchecked ops") {
    queue.push_unchecked(std::uint32_t{1});
    const std::uint32_t* ptr = queue.emplace_unchecked(std::uint32_t{2});

    REQUIRE(ptr != nullptr);
    REQUIRE(*ptr == 2);
    REQUIRE(queue.size() == 2);

    REQUIRE(queue.pop_unchecked() == 1);
    REQUIRE(queue.pop_unchecked() == 2);
    REQUIRE(queue.empty());
  }

  SECTION("emplace returns element Pointer") {
    std::optional<std::uint32_t*> ptr = queue.try_emplace(std::uint32_t{7});

    REQUIRE(ptr.has_value());
    REQUIRE(ptr.value() >= reinterpret_cast<std::uint32_t*>(buf.data()));
    REQUIRE(ptr.value() < reinterpret_cast<std::uint32_t*>(buf.data() + BUF_SIZE));
    REQUIRE(*ptr.value() == 7);
    REQUIRE(ptr.value() == &queue.front());

    REQUIRE(queue.pop_unchecked() == 7);
    REQUIRE(queue.empty());
  }
}

PF_TEST_CASE("lifetimes", "[containers][SPSCQueue]") {

  SECTION("single push, single pop") {

    {
      pf_vh::LifeTimeTracker::DeferClear clearer{};
      SPSCRingQueue<pf_vh::LifeTimeTracker> queue(M_buf_storage);

      REQUIRE(queue.try_emplace().has_value());

      {
        pf_vh::LifeTimeTracker::OpInfo opInfo = {
            .id = 0, .type = pf_vh::LifeTimeTracker::OpType::DefaultConstruct};
        REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(M_p_buf)[0] == opInfo);
      }

      REQUIRE(queue.try_pop().has_value());
      {
        pf_vh::LifeTimeTracker::OpInfo opInfo = {
            .id = 0, .type = pf_vh::LifeTimeTracker::OpType::Destruct};
        REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(M_p_buf)[1] == opInfo);
      }

      for (std::size_t i = 1; i < BUF_SIZE; i++) {
        REQUIRE(!pf_vh::LifeTimeTracker::opLogs().contains(&M_p_buf[i]));
      }
    }
  }

  SECTION("to full and beyond! (push to full, pop to empty etc.)") {

    {
      pf_vh::LifeTimeTracker::DeferClear clearer{};
      SPSCRingQueue<pf_vh::LifeTimeTracker> queue(M_buf_storage);

      for (std::size_t j = 0; j < 5; j++) {

        for (std::size_t i = 0; i < BUF_SIZE; i++) {
          REQUIRE(queue.try_emplace().has_value());
          REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]).size() == 2 * j + 1);
          REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]).back().type ==
                  pf_vh::LifeTimeTracker::OpType::DefaultConstruct);
          REQUIRE(queue.size() == i + 1);
        }

        REQUIRE(queue.full());

        for (std::size_t i = 0; i < BUF_SIZE; i++) {
          REQUIRE(queue.size() == BUF_SIZE - i);
          REQUIRE(queue.try_pop().has_value());
          REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]).size() == 2 * j + 2);
          REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]).back().type ==
                  pf_vh::LifeTimeTracker::OpType::Destruct);
        }

        REQUIRE(queue.empty());
      }
    }
  }

  SECTION("to full and beyond! Alternating push pop") {

    {
      pf_vh::LifeTimeTracker::DeferClear clearer;
      SPSCRingQueue<pf_vh::LifeTimeTracker> queue(M_buf_storage);

      for (std::size_t j = 0; j < 5; j++) {

        for (std::size_t i = 0; i < BUF_SIZE; i++) {
          REQUIRE(queue.try_emplace().has_value());
          REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]).size() == 2 * j + 1);
          REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]).back().type ==
                  pf_vh::LifeTimeTracker::OpType::DefaultConstruct);

          REQUIRE(queue.try_pop().has_value());
          REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]).size() == 2 * j + 2);
          REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]).back().type ==
                  pf_vh::LifeTimeTracker::OpType::Destruct);
        }

        REQUIRE(queue.empty());
      }
    }
  }

  SECTION("clear destroys elements and queue stays reusable") {

    {
      pf_vh::LifeTimeTracker::DeferClear clearer{};
      SPSCRingQueue<pf_vh::LifeTimeTracker> queue(M_buf_storage);

      for (std::size_t i = 0; i < 4; i++) {
        REQUIRE(queue.try_emplace(static_cast<int>(i)).has_value());
      }
      REQUIRE(queue.size() == 4);

      queue.clear();
      REQUIRE(queue.empty());
      REQUIRE(queue.size() == 0);

      for (std::size_t i = 0; i < BUF_SIZE; i++) {
        if (i < 4) {
          const auto& log = pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]);
          REQUIRE(log.size() == 2);
          REQUIRE(log[0].type == pf_vh::LifeTimeTracker::OpType::Construct);
          REQUIRE(log.back().type == pf_vh::LifeTimeTracker::OpType::Destruct);
        } else {
          REQUIRE(!pf_vh::LifeTimeTracker::opLogs().contains(&M_p_buf[i]));
        }
      }

      REQUIRE(queue.try_emplace().has_value());
      REQUIRE(queue.size() == 1);
      // head kept increasing past clear(), so the new element lands in slot 4
      const auto& reuseLog = pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[4]);
      REQUIRE(reuseLog.size() == 1);
      REQUIRE(reuseLog.back().type == pf_vh::LifeTimeTracker::OpType::DefaultConstruct);
    }
  }

  SECTION("destructor destroys remaining elements") {

    {
      pf_vh::LifeTimeTracker::DeferClear clearer{};
      {
        SPSCRingQueue<pf_vh::LifeTimeTracker> queue(M_buf_storage);
        for (std::size_t i = 0; i < 4; i++) {
          REQUIRE(queue.try_emplace().has_value());
        }
        REQUIRE(queue.size() == 4);
      }

      for (std::size_t i = 0; i < BUF_SIZE; i++) {
        if (i < 4) {
          const auto& log = pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]);
          REQUIRE(log.size() == 2);
          REQUIRE(log[0].type == pf_vh::LifeTimeTracker::OpType::DefaultConstruct);
          REQUIRE(log.back().type == pf_vh::LifeTimeTracker::OpType::Destruct);
        } else {
          REQUIRE(!pf_vh::LifeTimeTracker::opLogs().contains(&M_p_buf[i]));
        }
      }
    }
  }
}

PF_TEST_CASE("move only elements", "[containers][SPSCQueue]") {
  alignas(std::unique_ptr<int>)
      std::array<std::byte, BUF_SIZE * sizeof(std::unique_ptr<int>)>
          buf;
  auto storage = Buffer::from(buf).as_objects<std::unique_ptr<int>>(BUF_SIZE);
  SPSCRingQueue<std::unique_ptr<int>> queue(storage);

  REQUIRE(queue.try_push(std::make_unique<int>(42)));
  REQUIRE(queue.try_push(std::make_unique<int>(43)));
  REQUIRE(queue.size() == 2);

  auto val = queue.try_pop();
  REQUIRE(val.has_value());
  REQUIRE(*val.value() == 42);

  val = queue.try_pop();
  REQUIRE(val.has_value());
  REQUIRE(*val.value() == 43);

  REQUIRE(queue.empty());
}

PF_TEST_CASE("construction validation", "[containers][SPSCQueue]") {

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  SECTION("null buffer rejected") {
    ObjectStorage<std::uint32_t> storage{.data = nullptr, .size = BUF_SIZE};
    REQUIRE_THROWS((SPSCRingQueue<std::uint32_t>(storage)));
  }

  SECTION("zero capacity rejected") {
    alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
    ObjectStorage<std::uint32_t> storage{.data = buf.data(), .size = 0};
    REQUIRE_THROWS((SPSCRingQueue<std::uint32_t>(storage)));
  }
#endif

  SECTION("power of two enforced only when requested") {
    alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
    auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
    REQUIRE_NOTHROW((SPSCRingQueue<std::uint32_t>(storage)));
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
    REQUIRE_THROWS((SPSCRingQueue<std::uint32_t>(
        Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE - 1))));
#endif
  }
}

PF_TEST_CASE("push_range and pop_range", "[containers][SPSCQueue]") {
  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  SPSCRingQueue<std::uint32_t> queue(storage);

  std::vector<std::uint32_t> input{1, 2, 3, 4, 5};
  queue.push_range(input);
  REQUIRE(queue.size() == 5);
  REQUIRE(input == std::vector<std::uint32_t>{1, 2, 3, 4, 5});

  std::vector<std::uint32_t> out(5, 0);
  queue.pop_range(out);
  REQUIRE(out == input);
  REQUIRE(queue.empty());

  SECTION("full and empty failures leave the queue unchanged") {
    std::vector<std::uint32_t> big(BUF_SIZE + 1, 42);
    REQUIRE(!queue.try_push_range(big));
    REQUIRE(queue.empty());

    REQUIRE(!queue.try_pop_range(out));
    REQUIRE_THROWS_AS(queue.pop_range(out), SPSCRingQueue<std::uint32_t>::EmptyError);

    std::vector<std::uint32_t> small(3, 7);
    queue.push_range(small);
    REQUIRE_THROWS_AS(queue.push_range(big), SPSCRingQueue<std::uint32_t>::FullError);
    REQUIRE(queue.size() == 3);
    REQUIRE(!queue.try_pop_range(out));
    REQUIRE(queue.size() == 3);
  }

  SECTION("unchecked ranges across wraps") {
    for (std::uint32_t round = 0; round < 4; round++) {
      std::array<std::uint32_t, BUF_SIZE> batch{};
      for (std::size_t i = 0; i < BUF_SIZE; i++) {
        batch[i] = round * BUF_SIZE + static_cast<std::uint32_t>(i);
      }
      queue.push_range_unchecked(batch);
      REQUIRE(queue.full());

      std::array<std::uint32_t, BUF_SIZE> received{};
      queue.pop_range_unchecked(received);
      REQUIRE(received == batch);
      REQUIRE(queue.empty());
    }
  }
}

PF_TEST_CASE("push_range and pop_range move only", "[containers][SPSCQueue]") {
  alignas(std::unique_ptr<int>)
      std::array<std::byte, BUF_SIZE * sizeof(std::unique_ptr<int>)>
          buf;
  auto storage = Buffer::from(buf).as_objects<std::unique_ptr<int>>(BUF_SIZE);
  SPSCRingQueue<std::unique_ptr<int>> queue(storage);

  std::vector<std::unique_ptr<int>> input;
  input.push_back(std::make_unique<int>(1));
  input.push_back(std::make_unique<int>(2));
  input.push_back(std::make_unique<int>(3));
  queue.push_range(std::move(input));
  REQUIRE(queue.size() == 3);

  std::vector<std::unique_ptr<int>> out(3);
  REQUIRE(queue.try_pop_range(out));
  REQUIRE(queue.empty());
  REQUIRE(*out[0] == 1);
  REQUIRE(*out[1] == 2);
  REQUIRE(*out[2] == 3);
}

PF_TEST_CASE("concurrent batch producer consumer", "[containers][SPSCQueue]") {
  constexpr std::size_t BATCH = 8;
  constexpr std::size_t ROUNDS = 500;

  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  SPSCRingQueue<std::uint32_t> queue(storage);

  std::vector<std::uint32_t> consumed;
  consumed.reserve(BATCH * ROUNDS);

  std::thread producer([&] {
    for (std::size_t r = 0; r < ROUNDS; r++) {
      std::array<std::uint32_t, BATCH> batch{};
      for (std::size_t i = 0; i < BATCH; i++) {
        batch[i] = static_cast<std::uint32_t>(r * BATCH + i);
      }
      while (!queue.try_push_range(batch)) {
        std::this_thread::yield();
      }
    }
  });

  std::thread consumer([&] {
    std::array<std::uint32_t, BATCH> batch{};
    for (std::size_t r = 0; r < ROUNDS; r++) {
      while (!queue.try_pop_range(batch)) {
        std::this_thread::yield();
      }
      consumed.insert(consumed.end(), batch.begin(), batch.end());
    }
  });

  producer.join();
  consumer.join();

  REQUIRE(consumed.size() == BATCH * ROUNDS);
  for (std::size_t i = 0; i < consumed.size(); i++) {
    REQUIRE(consumed[i] == static_cast<std::uint32_t>(i));
  }
  REQUIRE(queue.empty());
}

PF_TEST_CASE("range exceptions leave the queue consistent", "[containers][SPSCQueue]") {
  SECTION("throwing copy during push_range commits the constructed prefix") {
    alignas(pf_vh::ThrowOnCopy) std::array<std::byte, 8 * sizeof(pf_vh::ThrowOnCopy)>
        buf{};
    auto storage = Buffer::from(buf).as_objects<pf_vh::ThrowOnCopy>(8);
    SPSCRingQueue<pf_vh::ThrowOnCopy> queue(storage);

    std::vector<pf_vh::ThrowOnCopy> input;
    input.emplace_back(1);
    input.emplace_back(2);
    input.emplace_back(3);
    pf_vh::ThrowOnCopy::armed = true;
    pf_vh::ThrowOnCopy::remaining = 1;
    REQUIRE_THROWS_AS(queue.push_range(input), std::runtime_error);
    pf_vh::ThrowOnCopy::armed = false;

    REQUIRE(queue.size() == 1);
    std::vector<pf_vh::ThrowOnCopy> out(1);
    queue.pop_range(out);
    REQUIRE(out[0].value == 1);
    REQUIRE(queue.empty());
  }

  SECTION("throwing assignment during pop_range commits the assigned prefix") {
    alignas(pf_vh::ThrowOnMoveAssign)
        std::array<std::byte, 8 * sizeof(pf_vh::ThrowOnMoveAssign)>
            buf{};
    auto storage = Buffer::from(buf).as_objects<pf_vh::ThrowOnMoveAssign>(8);
    SPSCRingQueue<pf_vh::ThrowOnMoveAssign> queue(storage);

    std::vector<pf_vh::ThrowOnMoveAssign> input;
    input.emplace_back(1);
    input.emplace_back(2);
    input.emplace_back(3);
    queue.push_range(input);

    std::vector<pf_vh::ThrowOnMoveAssign> out(3);
    pf_vh::ThrowOnMoveAssign::armed = true;
    pf_vh::ThrowOnMoveAssign::remaining = 1;
    REQUIRE_THROWS_AS(queue.pop_range(out), std::runtime_error);
    pf_vh::ThrowOnMoveAssign::armed = false;

    REQUIRE(queue.size() == 2);
    REQUIRE(queue.front().value == 2);
    std::vector<pf_vh::ThrowOnMoveAssign> rest(2);
    queue.pop_range(rest);
    REQUIRE(rest[0].value == 2);
    REQUIRE(rest[1].value == 3);
    REQUIRE(queue.empty());
  }
}

PF_TEST_CASE("non power of two capacity", "[containers][SPSCQueue]") {
  constexpr auto CAPACITY = 100;

  alignas(std::uint32_t) std::array<std::byte, CAPACITY * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(CAPACITY);
  REQUIRE_PF_REQUIRE_FAIL(SPSCRingQueue<std::uint32_t>(storage));
}

PF_TEST_CASE("pop_range sized from queue.size()", "[containers][SPSCQueue]") {
  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  SPSCRingQueue<std::uint32_t> queue(storage);

  constexpr std::array<std::size_t, 7> counts{
      0, 1, 3, BUF_SIZE / 2, BUF_SIZE, 17, BUF_SIZE - 17};
  std::uint32_t nextValue = 0;

  SECTION("try_pop_range into span across wraps") {
    for (std::size_t round = 0; round < 4; round++) {
      for (const std::size_t count : counts) {
        std::vector<std::uint32_t> input(count);
        for (auto& value : input) {
          value = nextValue++;
        }
        queue.push_range(input);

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

  SECTION("pop_range into vector") {
    for (const std::size_t count : counts) {
      std::vector<std::uint32_t> input(count);
      for (auto& value : input) {
        value = nextValue++;
      }
      queue.push_range(input);

      const std::size_t n = queue.size();
      REQUIRE(n == count);

      std::vector<std::uint32_t> out(n, 0);
      queue.pop_range(out);
      REQUIRE(out == input);
      REQUIRE(queue.empty());
    }
  }

  SECTION("pop_range after partial pop leaves wrap misaligned") {
    std::vector<std::uint32_t> input(BUF_SIZE);
    for (auto& value : input) {
      value = nextValue++;
    }
    queue.push_range(input);

    std::vector<std::uint32_t> prefix(5, 0);
    queue.pop_range(prefix);
    REQUIRE(std::equal(prefix.begin(), prefix.end(), input.begin()));

    std::vector<std::uint32_t> more(prefix.size());
    for (auto& value : more) {
      value = nextValue++;
    }
    queue.push_range(more);

    const std::size_t n = queue.size();
    REQUIRE(n == BUF_SIZE);
    std::array<std::uint32_t, BUF_SIZE> buffer{};
    std::span<std::uint32_t> out{buffer.data(), n};
    REQUIRE(queue.try_pop_range(out));
    REQUIRE(std::equal(out.begin(), out.begin() + (BUF_SIZE - 5), input.begin() + 5));
    REQUIRE(std::equal(out.begin() + (BUF_SIZE - 5), out.end(), more.begin()));
    REQUIRE(queue.empty());
  }
}

PF_TEST_CASE("concurrent producer consumer with size derived pop_range",
             "[containers][SPSCQueue]") {
  constexpr std::size_t COUNT = 20000;
  constexpr std::size_t OUTPUT_CAPACITY = 16;

  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  SPSCRingQueue<std::uint32_t> queue(storage);

  std::vector<std::uint32_t> consumed;
  consumed.reserve(COUNT);
  std::atomic<bool> popFailed{false};

  std::thread producer([&] {
    for (std::uint32_t v = 0; v < COUNT; ++v) {
      while (!queue.try_push(v)) {
        if (popFailed.load(std::memory_order_acquire)) {
          return;
        }
        std::this_thread::yield();
      }
    }
  });

  std::thread consumer([&] {
    std::array<std::uint32_t, OUTPUT_CAPACITY> buffer{};
    while (consumed.size() < COUNT) {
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

  producer.join();
  consumer.join();

  REQUIRE_FALSE(popFailed.load(std::memory_order_acquire));
  REQUIRE(consumed.size() == COUNT);
  for (std::size_t i = 0; i < COUNT; i++) {
    REQUIRE(consumed[i] == static_cast<std::uint32_t>(i));
  }
  REQUIRE(queue.empty());
}

PF_TEST_CASE("concurrent producer consumer", "[containers][SPSCQueue]") {

  constexpr auto COUNT = 20000;

  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  SPSCRingQueue<std::uint32_t> queue(storage);

  std::vector<std::uint32_t> consumed;
  consumed.reserve(COUNT);

  std::thread producer([&queue] {
    for (std::uint32_t v = 0; v < COUNT; ++v) {
      while (!queue.try_push(v)) {
        std::this_thread::yield();
      }
    }
  });

  std::thread consumer([&queue, &consumed] {
    for (std::uint32_t expected = 0; expected < COUNT; ++expected) {
      std::optional<std::uint32_t> val = queue.try_pop();
      while (!val.has_value()) {
        std::this_thread::yield();
        val = queue.try_pop();
      }
      consumed.push_back(val.value());
    }
  });

  producer.join();
  consumer.join();

  REQUIRE(consumed.size() == COUNT);
  for (std::size_t i = 0; i < COUNT; i++) {
    REQUIRE(consumed[i] == static_cast<std::uint32_t>(i));
  }
  REQUIRE(queue.empty());
}

}
