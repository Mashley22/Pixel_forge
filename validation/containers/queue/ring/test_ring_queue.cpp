#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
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

alignas(pf_vh::LifeTimeTracker)
    std::array<std::byte, BUF_SIZE * sizeof(pf_vh::LifeTimeTracker)> M_buf2;
pf_vh::LifeTimeTracker* M_p_buf2 =
    reinterpret_cast<pf_vh::LifeTimeTracker*>(M_buf2.data());
auto M_buf2_storage = Buffer::from(M_buf2).as_objects<pf_vh::LifeTimeTracker>(BUF_SIZE);

struct M_UnsizedInputRange {
  struct iterator {
    using iterator_category = std::input_iterator_tag;
    // std-mandated iterator member names, not project style
    using value_type = std::uint32_t;
    using difference_type = std::ptrdiff_t;
    std::uint32_t v = 0;
    iterator&
    operator++() {
      return *this;
    }
    iterator
    operator++(int) {
      return *this;
    }
    const std::uint32_t&
    operator*() const {
      return v;
    }
    bool
    operator==(const iterator&) const = default;
  };
  iterator
  begin() const {
    return {};
  }
  iterator
  end() const {
    return {};
  }
};

static_assert(std::ranges::input_range<M_UnsizedInputRange>);
static_assert(!std::ranges::sized_range<M_UnsizedInputRange>);
static_assert(!CompatibleInputRange_c<RingQueue<std::uint32_t>, M_UnsizedInputRange>);
static_assert(
    CompatibleInputRange_c<RingQueue<std::uint32_t>, std::vector<std::uint32_t>>);
static_assert(
    CompatibleOutputRange_c<RingQueue<std::uint32_t>, std::vector<std::uint32_t>&>);
static_assert(
    CompatibleOutputRange_c<RingQueue<std::uint32_t>, std::span<std::uint32_t>>);
static_assert(
    !CompatibleOutputRange_c<RingQueue<std::uint32_t>, std::span<const std::uint32_t>>);

}

PF_TEST_CASE("basic", "[containers][RingQueue]") {
  std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto buffer = Buffer::from(buf);
  auto storage = buffer.as_objects<std::uint32_t>(BUF_SIZE);
  RingQueue<std::uint32_t> queue(storage);

  SECTION("buffer untouched") {
    for (std::byte ele : buf) {
      REQUIRE(ele == std::byte{});
    }
  }

  SECTION("basic properties") {
    REQUIRE(queue.capacity() == BUF_SIZE);
    REQUIRE(queue.empty());
    REQUIRE(queue.empty());
    REQUIRE(!queue.full());
    REQUIRE(queue.data() == storage.data);
    REQUIRE(queue.remaining() == BUF_SIZE);
  }

  SECTION("push/pop full") {
    REQUIRE(queue.empty());
    REQUIRE(!queue.try_pop());
    std::uint32_t pushVal;

    for (std::size_t i = 0; i < BUF_SIZE; i++) {
      REQUIRE(queue.capacity() == BUF_SIZE);
      REQUIRE(queue.size() == i);
      REQUIRE(!queue.full());
      REQUIRE(queue.data() == storage.data);
      REQUIRE(queue.remaining() == BUF_SIZE - i);

      pushVal = static_cast<std::uint32_t>(BUF_SIZE + i);
      REQUIRE(queue.try_push(pushVal));
      REQUIRE(queue.back() == pushVal);
      REQUIRE(storage[i] == pushVal);
      REQUIRE(!queue.empty());
    }

    REQUIRE(queue.full());
    REQUIRE(queue.size() == BUF_SIZE);
    REQUIRE(queue.remaining() == 0);
    REQUIRE(!queue.try_push(0));

    for (std::size_t i = BUF_SIZE; i > 0; i--) {
      REQUIRE(queue.capacity() == BUF_SIZE);
      REQUIRE(queue.size() == i);
      REQUIRE(queue.data() == storage.data);
      REQUIRE(queue.remaining() == BUF_SIZE - i);

      std::optional<std::uint32_t> popVal = queue.try_pop();
      REQUIRE(popVal.has_value());
      REQUIRE(popVal.value() == BUF_SIZE * 2 - i);
    }

    REQUIRE(queue.empty());
    REQUIRE(queue.empty());
    REQUIRE(queue.remaining() == BUF_SIZE);
    REQUIRE(!queue.try_pop());
  }
}

PF_TEST_CASE("lifetimes", "[containers][RingQueue]") {

  SECTION("single push, single pop") {

    {
      pf_vh::LifeTimeTracker::DeferClear clearer{};
      RingQueue<pf_vh::LifeTimeTracker> queue(M_buf_storage);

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
    }

    // check no extra frees here
    for (std::size_t i = 0; i < BUF_SIZE; i++) {
      REQUIRE(!pf_vh::LifeTimeTracker::opLogs().contains(&M_p_buf[i]));
    }
  }

  SECTION("to full and beyond! (push to full, pop to empty etc.)") {

    {
      pf_vh::LifeTimeTracker::DeferClear clearer{};
      ObjectStorage<pf_vh::LifeTimeTracker> storage{.data = M_p_buf, .size = BUF_SIZE};
      RingQueue<pf_vh::LifeTimeTracker> queue(storage);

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
      ObjectStorage<pf_vh::LifeTimeTracker> storage{.data = M_p_buf, .size = BUF_SIZE};
      RingQueue<pf_vh::LifeTimeTracker> queue(storage);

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
}

PF_TEST_CASE("move only elements", "[containers][RingQueue]") {
  alignas(
      std::unique_ptr<int>) unsigned char buf[BUF_SIZE * sizeof(std::unique_ptr<int>)]{};
  ObjectStorage<std::unique_ptr<int>> storage{
      .data = reinterpret_cast<std::unique_ptr<int>*>(buf), .size = BUF_SIZE};
  RingQueue<std::unique_ptr<int>> queue(storage);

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

PF_TEST_CASE("force ops destroy replaced elements", "[containers][RingQueue]") {
  {
    pf_vh::LifeTimeTracker::DeferClear clearer{};
    ObjectStorage<pf_vh::LifeTimeTracker> storage{.data = M_p_buf, .size = BUF_SIZE};
    RingQueue<pf_vh::LifeTimeTracker> queue(storage);

    for (std::size_t i = 0; i < BUF_SIZE; i++) {
      REQUIRE(queue.try_emplace(1).has_value());
    }
    REQUIRE(queue.full());

    queue.force_emplace(1);
    REQUIRE(queue.size() == BUF_SIZE);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[0]).size() == 3);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[0])[1].type ==
            pf_vh::LifeTimeTracker::OpType::Destruct);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[0]).back().type ==
            pf_vh::LifeTimeTracker::OpType::Construct);

    pf_vh::LifeTimeTracker val{1};
    queue.force_push(std::move(val));
    REQUIRE(queue.size() == BUF_SIZE);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[1]).size() == 3);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[1])[1].type ==
            pf_vh::LifeTimeTracker::OpType::Destruct);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[1]).back().type ==
            pf_vh::LifeTimeTracker::OpType::MoveConstruct);

    for (std::size_t i = 2; i < BUF_SIZE; i++) {
      REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[i]).size() == 1);
    }
  }
}

PF_TEST_CASE("push_range basic", "[containers][RingQueue]") {
  alignas(std::uint32_t) std::byte buf[BUF_SIZE * sizeof(std::uint32_t)]{};
  Buffer buffer = {.data = buf, .size = BUF_SIZE * sizeof(std::uint32_t)};
  ObjectStorage<std::uint32_t> storage = buffer.as_objects<std::uint32_t>(BUF_SIZE);
  RingQueue<std::uint32_t> queue(storage);

  std::vector<std::uint32_t> input{1, 2, 3, 4, 5};
  queue.push_range(input);

  REQUIRE(queue.size() == 5);
  for (std::size_t i = 0; i < 5; i++) {
    REQUIRE(queue.front() == static_cast<std::uint32_t>(i + 1));
    queue.pop_unchecked();
  }
  REQUIRE(queue.empty());

  SECTION("push_range full fails") {
    std::vector<std::uint32_t> big(BUF_SIZE + 1, 42);
    REQUIRE(!queue.try_push_range(big));
    REQUIRE(queue.empty());
  }

  SECTION("push_range_unchecked") {
    std::vector<std::uint32_t> input2{10, 20, 30};
    queue.push_range_unchecked(input2);
    REQUIRE(queue.size() == 3);
    REQUIRE(queue.front() == 10);
    REQUIRE(queue.back() == 30);
  }
}

PF_TEST_CASE("push_range move only", "[containers][RingQueue]") {
  alignas(std::unique_ptr<int>)
      std::array<std::byte, BUF_SIZE * sizeof(std::unique_ptr<int>)>
          buf;
  auto buffer = Buffer::from(buf);
  auto storage = buffer.as_objects<std::unique_ptr<int>>(BUF_SIZE);
  RingQueue<std::unique_ptr<int>> queue(storage);

  std::vector<std::unique_ptr<int>> input;
  input.push_back(std::make_unique<int>(42));
  input.push_back(std::make_unique<int>(43));
  input.push_back(std::make_unique<int>(44));

  queue.push_range(std::move(input));

  REQUIRE(queue.size() == 3);
  auto v1 = queue.try_pop();
  REQUIRE(v1.has_value());
  REQUIRE(*v1.value() == 42);
  auto v2 = queue.try_pop();
  REQUIRE(v2.has_value());
  REQUIRE(*v2.value() == 43);
  auto v3 = queue.try_pop();
  REQUIRE(v3.has_value());
  REQUIRE(*v3.value() == 44);
  REQUIRE(queue.empty());

  SECTION("try_push_range") {
    std::vector<std::unique_ptr<int>> input2;
    input2.push_back(std::make_unique<int>(100));
    input2.push_back(std::make_unique<int>(200));
    REQUIRE(queue.try_push_range(std::move(input2)));
    REQUIRE(queue.size() == 2);
  }

  SECTION("push_range_unchecked") {
    std::vector<std::unique_ptr<int>> input3;
    input3.push_back(std::make_unique<int>(300));
    input3.push_back(std::make_unique<int>(400));
    queue.push_range_unchecked(std::move(input3));
    REQUIRE(queue.size() == 2);
  }
}

PF_TEST_CASE("pop_range basic", "[containers][RingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf{};
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  RingQueue<std::uint32_t> queue(storage);

  queue.push_range(std::vector<std::uint32_t>{1, 2, 3, 4, 5});

  std::vector<std::uint32_t> out(5, 0);
  queue.pop_range(out);
  REQUIRE(out == std::vector<std::uint32_t>{1, 2, 3, 4, 5});
  REQUIRE(queue.empty());

  SECTION("pop_range empty fails without side effects") {
    REQUIRE_THROWS_AS(queue.pop_range(out), RingQueue<std::uint32_t>::EmptyError);
    REQUIRE(queue.empty());
  }

  SECTION("try_pop_range fails when fewer elements than output range") {
    queue.push_range(std::vector<std::uint32_t>{6, 7});
    std::vector<std::uint32_t> big(3, 0);
    REQUIRE(!queue.try_pop_range(big));
    REQUIRE(queue.size() == 2);
    REQUIRE(queue.front() == 6);

    std::vector<std::uint32_t> small(2, 0);
    REQUIRE(queue.try_pop_range(small));
    REQUIRE(small == std::vector<std::uint32_t>{6, 7});
    REQUIRE(queue.empty());
  }

  SECTION("pop_range_unchecked across wraps") {
    for (std::uint32_t i = 0; i < BUF_SIZE * 2; i++) {
      queue.push_range(std::array<std::uint32_t, 1>{i});
      std::array<std::uint32_t, 1> one{};
      queue.pop_range_unchecked(one);
      REQUIRE(one[0] == i);
    }
    REQUIRE(queue.empty());
  }
}

PF_TEST_CASE("pop_range move only", "[containers][RingQueue]") {
  alignas(std::unique_ptr<int>)
      std::array<std::byte, BUF_SIZE * sizeof(std::unique_ptr<int>)>
          buf;
  auto storage = Buffer::from(buf).as_objects<std::unique_ptr<int>>(BUF_SIZE);
  RingQueue<std::unique_ptr<int>> queue(storage);

  std::vector<std::unique_ptr<int>> input;
  input.push_back(std::make_unique<int>(10));
  input.push_back(std::make_unique<int>(20));
  queue.push_range(std::move(input));
  REQUIRE(queue.size() == 2);

  std::vector<std::unique_ptr<int>> out(2);
  queue.pop_range(out);
  REQUIRE(queue.empty());
  REQUIRE(out[0] != nullptr);
  REQUIRE(*out[0] == 10);
  REQUIRE(out[1] != nullptr);
  REQUIRE(*out[1] == 20);

  queue.push_range(std::move(out));
  std::array<std::unique_ptr<int>, 2> out2{};
  queue.pop_range_unchecked(out2);
  REQUIRE(*out2[0] == 10);
  REQUIRE(*out2[1] == 20);
}

PF_TEST_CASE("range exceptions leave the queue consistent", "[containers][RingQueue]") {
  SECTION("throwing copy during push_range commits the constructed prefix") {
    alignas(pf_vh::ThrowOnCopy) std::array<std::byte, 8 * sizeof(pf_vh::ThrowOnCopy)>
        buf{};
    auto storage = Buffer::from(buf).as_objects<pf_vh::ThrowOnCopy>(8);
    RingQueue<pf_vh::ThrowOnCopy> queue(storage);

    std::vector<pf_vh::ThrowOnCopy> input;
    input.emplace_back(1);
    input.emplace_back(2);
    input.emplace_back(3);
    pf_vh::ThrowOnCopy::armed = true;
    pf_vh::ThrowOnCopy::remaining = 1;
    REQUIRE_THROWS_AS(queue.push_range(input), std::runtime_error);
    pf_vh::ThrowOnCopy::armed = false;

    REQUIRE(queue.size() == 1);
    REQUIRE(queue.front().value == 1);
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
    RingQueue<pf_vh::ThrowOnMoveAssign> queue(storage);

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

PF_TEST_CASE("move assignment", "[containers][RingQueue]") {
  {
    pf_vh::LifeTimeTracker::DeferClear clearer{};
    RingQueue<pf_vh::LifeTimeTracker> queue(M_buf_storage);
    RingQueue<pf_vh::LifeTimeTracker> other(M_buf2_storage);

    REQUIRE(queue.try_emplace(1).has_value());
    REQUIRE(queue.try_emplace(1).has_value());
    REQUIRE(other.try_emplace(1).has_value());

    queue = std::move(other);

    REQUIRE(queue.size() == 1);
    REQUIRE(other.empty());
    REQUIRE(queue.data() == M_p_buf2);
    REQUIRE(other.data() == M_p_buf);

    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[0]).size() == 2);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[0]).back().type ==
            pf_vh::LifeTimeTracker::OpType::Destruct);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[1]).size() == 2);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf[1]).back().type ==
            pf_vh::LifeTimeTracker::OpType::Destruct);
    REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf2[0]).size() == 1);
  }
}

PF_TEST_CASE("pow2 capacity validation", "[containers][RingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> buf;
  auto storage = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE);
  REQUIRE_NOTHROW((RingQueue<std::uint32_t>(storage)));

  auto dummy = [&]() {
    auto storageSmall = Buffer::from(buf).as_objects<std::uint32_t>(BUF_SIZE - 1);
    (RingQueue<std::uint32_t>(storageSmall));
  };

  REQUIRE_PF_REQUIRE_FAIL(dummy());
}

PF_TEST_CASE("copy assignment", "[containers][RingQueue]") {
  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> bufA;
  alignas(std::uint32_t) std::array<std::byte, BUF_SIZE * sizeof(std::uint32_t)> bufB;
  auto storageA = Buffer::from(bufA).as_objects<std::uint32_t>(BUF_SIZE);
  auto storageB = Buffer::from(bufB).as_objects<std::uint32_t>(BUF_SIZE);

  SECTION("basic copy assignment") {
    RingQueue<std::uint32_t> queueA(storageA);
    RingQueue<std::uint32_t> queueB(storageB);

    for (std::uint32_t i = 0; i < 5; i++) {
      REQUIRE(queueA.try_push(i * 10));
    }

    queueB = queueA;

    REQUIRE(queueB.size() == 5);
    REQUIRE(queueB.capacity() == BUF_SIZE);

    for (std::uint32_t i = 0; i < 5; i++) {
      REQUIRE(queueB.front() == i * 10);
      queueB.pop_unchecked();
    }
    REQUIRE(queueB.empty());
  }

  SECTION("copy from empty queue") {
    RingQueue<std::uint32_t> queueA(storageA);
    RingQueue<std::uint32_t> queueB(storageB);

    for (std::uint32_t i = 0; i < 3; i++) {
      REQUIRE(queueB.try_push(i));
    }

    queueA = queueB;

    REQUIRE(queueA.size() == 3);
    REQUIRE(queueA.capacity() == BUF_SIZE);

    for (std::uint32_t i = 0; i < 3; i++) {
      REQUIRE(queueA.front() == i);
      queueA.pop_unchecked();
    }
    REQUIRE(queueA.empty());

    REQUIRE(queueB.size() == 3);
  }

  SECTION("self-assignment") {
    RingQueue<std::uint32_t> queue(storageA);

    for (std::uint32_t i = 0; i < 4; i++) {
      REQUIRE(queue.try_push(i * 5));
    }

    REQUIRE(queue.size() == 4);

    for (std::uint32_t i = 0; i < 4; i++) {
      REQUIRE(queue.front() == i * 5);
      queue.pop_unchecked();
    }
    REQUIRE(queue.empty());
  }

  SECTION("lifetime tracking") {
    {
      pf_vh::LifeTimeTracker::DeferClear clearer{};
      RingQueue<pf_vh::LifeTimeTracker> queueA(M_buf_storage);
      RingQueue<pf_vh::LifeTimeTracker> queueB(M_buf2_storage);

      REQUIRE(queueA.try_emplace().has_value());
      REQUIRE(queueA.try_emplace().has_value());
      REQUIRE(queueB.try_emplace().has_value());

      queueB = queueA;

      REQUIRE(queueB.size() == 2);
      REQUIRE(queueB.capacity() == BUF_SIZE);

      auto val = queueB.try_pop();
      REQUIRE(val.has_value());
      val = queueB.try_pop();
      REQUIRE(val.has_value());
      REQUIRE(queueB.empty());

      REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf2[0]).size() == 2);
      REQUIRE(pf_vh::LifeTimeTracker::opLogs().at(&M_p_buf2[0]).back().type ==
              pf_vh::LifeTimeTracker::OpType::Destruct);
    }

    for (std::size_t i = 0; i < BUF_SIZE; i++) {
      REQUIRE(!pf_vh::LifeTimeTracker::opLogs().contains(&M_p_buf[i]));
      REQUIRE(!pf_vh::LifeTimeTracker::opLogs().contains(&M_p_buf2[i]));
    }
  }
}

}
