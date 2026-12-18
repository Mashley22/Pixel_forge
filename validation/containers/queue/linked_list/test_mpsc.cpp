#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <memory_resource>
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

struct MoveOnlyValue {
  std::uint32_t value{0};

  constexpr explicit MoveOnlyValue(std::uint32_t init = 0) : value(init) {}

  MoveOnlyValue(const MoveOnlyValue&) = delete;
  MoveOnlyValue&
  operator=(const MoveOnlyValue&) = delete;

  constexpr MoveOnlyValue(MoveOnlyValue&&) noexcept = default;
  constexpr MoveOnlyValue&
  operator=(MoveOnlyValue&&) noexcept = default;
};

template <typename T>
class NodeStorage {
public:
  using Node = MPSCLLQueue<T>::storage_type;

  [[nodiscard]] ObjectStorage<Node>
  objStore() {
    return Buffer::from(buffer.data, buffer.size).template as_objects<Node>(1);
  }

  [[nodiscard]] Node*
  data() {
    return pointer_cast<Node*>(buffer.data);
  }

  NodeStorage() {
    buffer.size = sizeof(Node);
    buffer.data =
        pointer_cast<std::byte*>(std::aligned_alloc(alignof(Node), sizeof(Node)));
    std::memset(buffer.data, 0, buffer.size);
  }

  ~NodeStorage() { std::free(buffer.data); }

  // The queue's spare node is intentionally represented by raw storage.
  Buffer buffer{};
};

} // namespace

PF_TEST_CASE("construction", "[containers][MPSCLLQueue]") {
  using Queue = MPSCLLQueue<std::uint32_t>;
  using Node = Queue::storage_type;

  SECTION("Traits") {
    static_assert(std::is_same_v<Queue::value_type, std::uint32_t>);
    static_assert(std::is_same_v<Queue::size_type, std::size_t>);
    static_assert(std::is_same_v<Queue::difference_type, std::ptrdiff_t>);
    static_assert(std::is_same_v<Queue::reference, std::uint32_t&>);
    static_assert(std::is_same_v<Queue::const_reference, const std::uint32_t&>);
    static_assert(std::is_same_v<Queue::pointer, std::uint32_t*>);
    static_assert(std::is_same_v<Queue::const_pointer, const std::uint32_t*>);
    static_assert(std::is_same_v<Queue::storage_type, Node>);
    static_assert(
        std::is_same_v<decltype(std::declval<Node&>().next()), std::atomic<Node*>&>);
    static_assert(pf::adapters::AtomicForwardIterable_c<Node>);
    static_assert(std::is_same_v<pf::adapters::MPSCLLQueue<std::uint32_t>, Queue>);
    static_assert(std::is_default_constructible_v<Queue>);
    static_assert(!std::is_copy_constructible_v<Queue>);
    static_assert(!std::is_copy_assignable_v<Queue>);
    static_assert(std::is_move_constructible_v<Queue>);
    static_assert(std::is_move_assignable_v<Queue>);
  }

  NodeStorage<std::uint32_t> spare;
  Queue queue(spare.objStore());

  REQUIRE(queue.empty());
  REQUIRE(spare.data()->next().load(std::memory_order_relaxed) == nullptr);
  REQUIRE_FALSE(queue.is_null());

  REQUIRE(queue.pop_spare() == spare.data());
  REQUIRE(queue.is_null());

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  SECTION("invalid spare storage is rejected") {
    ObjectStorage<Node> emptyStorage{.data = spare.data(), .size = 0};
    auto makeEmptyStorageQueue = [&] { Queue candidateQueue(emptyStorage); };
    REQUIRE_PF_REQUIRE_FAIL(makeEmptyStorageQueue());

    alignas(Node) std::array<std::byte, 2 * sizeof(Node)> twoNodes{};
    ObjectStorage<Node> oversizedStorage =
        Buffer::from(twoNodes.data(), twoNodes.size()).as_objects<Node>(2);
    auto makeOversizedStorageQueue = [&] { Queue candidateQueue(oversizedStorage); };
    REQUIRE_PF_REQUIRE_FAIL(makeOversizedStorageQueue());
  }
#endif
}

PF_TEST_CASE("move construction", "[containers][MPSCLLQueue]") {
  using Queue = MPSCLLQueue<std::uint32_t>;

  std::array<NodeStorage<std::uint32_t>, 3> storage;
  Queue source(storage[0].objStore());
  source.emplace(storage[1].objStore(), 10);
  source.emplace(storage[2].objStore(), 20);

  Queue moved(std::move(source));

  // source is moved-from and is intentionally not used before destruction.
  auto* first = moved.pop();
  REQUIRE(first == storage[0].data());
  REQUIRE(first->val == 10);
  std::destroy_at(first);

  auto* second = moved.pop();
  REQUIRE(second == storage[1].data());
  REQUIRE(second->val == 20);
  std::destroy_at(second);

  REQUIRE(moved.empty());
  REQUIRE(moved.pop_spare() != nullptr);
  REQUIRE(moved.is_null());
}

PF_TEST_CASE("move assignment", "[containers][MPSCLLQueue]") {
  using Queue = MPSCLLQueue<std::uint32_t>;

  SECTION("null destination takes ownership from a non-null source") {
    std::array<NodeStorage<std::uint32_t>, 3> storage;
    Queue source(storage[0].objStore());
    source.emplace(storage[1].objStore(), 10);
    source.emplace(storage[2].objStore(), 20);

    Queue destination;
    destination = std::move(source);

    // source is moved-from and is intentionally not used before destruction.
    auto* first = destination.pop();
    REQUIRE(first == storage[0].data());
    REQUIRE(first->val == 10);
    std::destroy_at(first);

    auto* second = destination.pop();
    REQUIRE(second == storage[1].data());
    REQUIRE(second->val == 20);
    std::destroy_at(second);

    REQUIRE(destination.empty());
    REQUIRE(destination.pop_spare() != nullptr);
    REQUIRE(destination.is_null());
  }
}

PF_TEST_CASE("FIFO order and pop semantics", "[containers][MPSCLLQueue]") {
  using Queue = MPSCLLQueue<std::uint32_t>;

  constexpr std::size_t count = 8;
  std::array<NodeStorage<std::uint32_t>, count + 1> storage;
  Queue queue(storage[0].objStore());

  for (std::size_t i = 0; i < count; ++i) {
    queue.emplace(storage[i + 1].objStore(), static_cast<std::uint32_t>(i + 10));
    REQUIRE(!queue.empty());
  }

  REQUIRE(storage[0].data()->next().load(std::memory_order_acquire) == storage[1].data());

  for (std::size_t i = 0; i < count; ++i) {
    const auto expected = static_cast<std::uint32_t>(i + 10);
    REQUIRE(!queue.empty());

    // the value is moved into the head, which is what the pop hands over
    auto* node = queue.pop();
    REQUIRE(node == storage[i].data());
    REQUIRE(node->val == expected);
    std::destroy_at(node);
  }

  REQUIRE(queue.empty());
  REQUIRE(queue.pop() == nullptr);
  REQUIRE(queue.pop_spare() != nullptr);
  REQUIRE(queue.is_null());
}

PF_TEST_CASE("front, back and empty accessors", "[containers][MPSCLLQueue]") {
  using Queue = MPSCLLQueue<std::uint32_t>;

  std::array<NodeStorage<std::uint32_t>, 3> storage;
  Queue queue(storage[0].objStore());

  REQUIRE(queue.empty());

  queue.emplace(storage[1].objStore(), 10);
  REQUIRE_FALSE(queue.empty());
  REQUIRE(queue.front() == 10);
  REQUIRE(queue.back() == 10);

  queue.emplace(storage[2].objStore(), 20);
  REQUIRE_FALSE(queue.empty());
  REQUIRE(queue.front() == 10);
  REQUIRE(queue.back() == 20);

  const Queue& constQueue = queue;
  REQUIRE(constQueue.front() == 10);
  REQUIRE(constQueue.back() == 20);
  REQUIRE_FALSE(constQueue.empty());

  auto* first = queue.pop();
  REQUIRE(first->val == 10);
  std::destroy_at(first);
  REQUIRE_FALSE(queue.empty());
  REQUIRE(queue.front() == 20);
  REQUIRE(queue.back() == 20);

  auto* second = queue.pop();
  REQUIRE(second->val == 20);
  std::destroy_at(second);
  REQUIRE(queue.empty());
  REQUIRE(queue.pop_spare() != nullptr);
  REQUIRE(queue.is_null());
}

PF_TEST_CASE("resource-owning MPSC queue exposes front and back",
             "[containers][MPSCLLQueue]") {
  using Resource = mem::std_memory_resource_adapter<std::pmr::memory_resource>;
  using Queue = pf::containers::MPSCLLQueue<std::uint32_t, Resource>;

  Queue queue{Resource{std::pmr::new_delete_resource()}};
  REQUIRE(queue.empty());

  queue.emplace(10);
  REQUIRE_FALSE(queue.empty());
  REQUIRE(queue.front() == 10);
  REQUIRE(queue.back() == 10);

  queue.push(20);
  const Queue& constQueue = queue;
  REQUIRE(constQueue.front() == 10);
  REQUIRE(constQueue.back() == 20);
  REQUIRE_FALSE(constQueue.empty());

  REQUIRE(queue.pop() == 10);
  REQUIRE(queue.front() == 20);
  REQUIRE(queue.back() == 20);

  REQUIRE(queue.pop() == 20);
  REQUIRE(queue.empty());
}

PF_TEST_CASE("push and emplace overloads", "[containers][MPSCLLQueue]") {
  SECTION("copy push preserves the source value") {
    using Queue = MPSCLLQueue<std::uint32_t>;

    std::array<NodeStorage<std::uint32_t>, 2> storage;
    Queue queue(storage[0].objStore());

    std::uint32_t source = 17;
    queue.push(storage[1].objStore(), source);
    source = 99;

    auto* node = queue.pop();
    REQUIRE(node == storage[0].data());
    REQUIRE(node->val == 17);
    std::destroy_at(node);
    REQUIRE(queue.pop_spare() != nullptr);
    REQUIRE(queue.is_null());
  }

  SECTION("rvalue push accepts a moved value") {
    using Queue = MPSCLLQueue<std::uint32_t>;

    std::array<NodeStorage<std::uint32_t>, 2> storage;
    Queue queue(storage[0].objStore());

    std::uint32_t source = 23;
    queue.push(storage[1].objStore(), std::move(source));

    auto* node = queue.pop();
    REQUIRE(node == storage[0].data());
    REQUIRE(node->val == 23);
    std::destroy_at(node);
    REQUIRE(queue.pop_spare() != nullptr);
    REQUIRE(queue.is_null());
  }

  SECTION("emplace forwards constructor arguments") {
    using Queue = MPSCLLQueue<std::uint32_t>;

    std::array<NodeStorage<std::uint32_t>, 2> storage;
    Queue queue(storage[0].objStore());

    queue.emplace(storage[1].objStore(), 31);

    auto* node = queue.pop();
    REQUIRE(node == storage[0].data());
    REQUIRE(node->val == 31);
    std::destroy_at(node);
    REQUIRE(queue.pop_spare() != nullptr);
    REQUIRE(queue.is_null());
  }

  SECTION("move-only values can be queued") {
    using Queue = MPSCLLQueue<MoveOnlyValue>;

    std::array<NodeStorage<MoveOnlyValue>, 2> storage;
    Queue queue(storage[0].objStore());

    MoveOnlyValue source{41};
    queue.push(storage[1].objStore(), std::move(source));

    auto* node = queue.pop();
    REQUIRE(node == storage[0].data());
    REQUIRE(node->val.value == 41);
    std::destroy_at(node);
    REQUIRE(queue.pop_spare() != nullptr);
    REQUIRE(queue.is_null());
  }
}

PF_TEST_CASE("the popped head can be emplaced again", "[containers][MPSCLLQueue]") {
  using Queue = MPSCLLQueue<std::uint32_t>;
  using Node = Queue::storage_type;

  std::array<NodeStorage<std::uint32_t>, 2> storage;
  Queue queue(storage[0].objStore());

  // an empty queue pops nothing
  REQUIRE(queue.pop() == nullptr);

  queue.emplace(storage[1].objStore(), 10);

  // the head is handed over holding the value, so it is no longer the head
  auto* node = queue.pop();
  REQUIRE(node == storage[0].data());
  REQUIRE(node->val == 10);
  std::destroy_at(node);

  // and it can be linked again once the queue is drained
  queue.emplace(
      Buffer::from(pointer_cast<std::byte*>(node), sizeof(Node)).as_objects<Node>(1), 20);
  REQUIRE_FALSE(queue.empty());

  // the pop hands over the head it vacated, which is the other node
  auto* second = queue.pop();
  REQUIRE(second == storage[1].data());
  REQUIRE(second->val == 20);
  std::destroy_at(second);

  // the re emplaced node is the head now, so it is the spare that is left
  REQUIRE(queue.pop_spare() == node);
  REQUIRE(queue.is_null());
}

PF_TEST_CASE("popping an empty queue", "[containers][MPSCLLQueue]") {
  using Queue = MPSCLLQueue<std::uint32_t>;

  NodeStorage<std::uint32_t> spare;
  NodeStorage<std::uint32_t> value;
  Queue queue(spare.objStore());

  REQUIRE(queue.empty());
  REQUIRE(queue.pop() == nullptr);
  REQUIRE(queue.empty());

  queue.emplace(value.objStore(), 42);

  auto* node = queue.pop();
  REQUIRE(node == spare.data());
  REQUIRE(node->val == 42);
  std::destroy_at(node);
  REQUIRE(queue.empty());
  REQUIRE(queue.pop_spare() != nullptr);
  REQUIRE(queue.is_null());
}

PF_TEST_CASE("resource-owning MPSC queue manages its nodes",
             "[containers][MPSCLLQueue]") {
  using Resource = mem::std_memory_resource_adapter<std::pmr::memory_resource>;
  using Queue = pf::containers::MPSCLLQueue<std::uint32_t, Resource>;

  static_assert(std::is_same_v<Queue::resource_type, Resource>);
  static_assert(!std::is_copy_constructible_v<Queue>);
  static_assert(std::is_move_constructible_v<Queue>);

  Queue queue{Resource{std::pmr::new_delete_resource()}};
  REQUIRE(queue.empty());

  REQUIRE(queue.try_push(10));
  queue.push(20);
  REQUIRE_FALSE(queue.empty());
  REQUIRE(queue.pop() == 10);
  REQUIRE(queue.pop_unchecked() == 20);
  REQUIRE(queue.empty());
  REQUIRE_FALSE(queue.try_pop().has_value());

  queue.emplace(30);
  queue.clear();
  REQUIRE(queue.empty());

  Queue moved{std::move(queue)};
  REQUIRE(moved.empty());
}

PF_TEST_CASE("resource-owning MPSC queue supports concurrent producers",
             "[containers][MPSCLLQueue]") {
  using Resource = mem::std_memory_resource_adapter<std::pmr::memory_resource>;
  using Queue = pf::containers::MPSCLLQueue<std::uint32_t, Resource>;

  constexpr std::size_t producerCount = 3;
  constexpr std::size_t perProducer = 250;
  constexpr std::size_t total = producerCount * perProducer;

  Queue queue{Resource{std::pmr::new_delete_resource()}};
  std::atomic<bool> start{false};
  std::vector<std::uint32_t> consumed;
  consumed.reserve(total);

  std::vector<std::thread> producers;
  producers.reserve(producerCount);
  for (std::size_t producer = 0; producer < producerCount; ++producer) {
    producers.emplace_back([&, producer] {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t i = 0; i < perProducer; ++i) {
        queue.emplace(static_cast<std::uint32_t>(producer * perProducer + i));
      }
    });
  }

  start.store(true, std::memory_order_release);
  while (consumed.size() < total) {
    if (const auto value = queue.try_pop()) {
      consumed.push_back(*value);
    } else {
      std::this_thread::yield();
    }
  }
  for (std::thread& producer : producers) {
    producer.join();
  }

  std::sort(consumed.begin(), consumed.end());
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(consumed[i] == i);
  }
  REQUIRE(queue.empty());
}

PF_TEST_CASE("multiple producers and a single consumer", "[containers][MPSCLLQueue]") {
  using Queue = MPSCLLQueue<std::uint32_t>;

  constexpr std::size_t producerCount = 2;
  constexpr std::size_t perProducer = 1000;
  constexpr std::size_t total = producerCount * perProducer;

  std::vector<std::unique_ptr<NodeStorage<std::uint32_t>>> storage;
  storage.reserve(total + 1);
  for (std::size_t i = 0; i < total + 1; ++i) {
    storage.push_back(std::make_unique<NodeStorage<std::uint32_t>>());
  }

  Queue queue(storage[0]->objStore());
  std::atomic<bool> start{false};
  std::vector<std::uint32_t> consumed;
  consumed.reserve(total);

  // the pool is pre allocated, the popped nodes are not reused
  std::thread consumer([&] {
    while (!start.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }

    for (std::size_t i = 0; i < total; ++i) {
      auto* node = queue.pop();
      while (node == nullptr) {
        std::this_thread::yield();
        node = queue.pop();
      }

      consumed.push_back(node->val);
      std::destroy_at(node);
    }
  });

  std::vector<std::thread> producers;
  producers.reserve(producerCount);
  for (std::size_t p = 0; p < producerCount; ++p) {
    producers.emplace_back([&storage, &queue, &start, p] {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }

      for (std::size_t i = 0; i < perProducer; ++i) {
        const auto idx = p * perProducer + i;
        queue.emplace(storage[idx + 1]->objStore(), static_cast<std::uint32_t>(idx));
      }
    });
  }

  start.store(true, std::memory_order_release);
  for (std::thread& producer : producers) {
    producer.join();
  }
  consumer.join();

  REQUIRE(consumed.size() == total);

  // The interleaving between the producers is unspecified, but each producer's
  // own values must be consumed in the order it produced them, which the
  // single consumer sees directly.
  std::vector<std::size_t> expectedIdx(producerCount, 0);
  for (const std::uint32_t value : consumed) {
    const auto p = static_cast<std::size_t>(value) / perProducer;
    REQUIRE(value == static_cast<std::uint32_t>(p * perProducer + expectedIdx[p]));
    ++expectedIdx[p];
  }

  std::sort(consumed.begin(), consumed.end());
  for (std::size_t i = 0; i < total; ++i) {
    REQUIRE(consumed[i] == i);
  }

  REQUIRE(queue.empty());
  REQUIRE(queue.pop_spare() != nullptr);
  REQUIRE(queue.is_null());
}

} // namespace pf::adapters
