#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.core;
import PixelForge.containers;
import PixelForge.logging.backends.fast;

using namespace pf::log::fast_backend;

namespace {

void
require_same_payloads(const Block& lhs, const Block& rhs) {
  const Payload* l = lhs.first();
  const Payload* r = rhs.first();
  while (true) {
    REQUIRE(l != r);
    REQUIRE(l->time == r->time);
    REQUIRE(l->seq == r->seq);
    REQUIRE(l->id == r->id);
    REQUIRE(l->size == r->size);
    REQUIRE(l->level == r->level);
    REQUIRE(l->status == r->status);
    REQUIRE(l->is_last() == r->is_last());
    REQUIRE(std::string_view(l->data().data(), l->data().size()) ==
            std::string_view(r->data().data(), r->data().size()));
    if (l->is_last()) break;
    l = l->next();
    r = r->next();
  }
  REQUIRE(lhs.max_remaining_payload_capacity() == rhs.max_remaining_payload_capacity());
}

void
fill_block(Block& block) {
  pf::log::Record record{};
  record.id = 7;
  record.level = pf::log::Level::Info;
  record.time = {};

  record.msg = "alpha";
  REQUIRE(block.add_record(record) == record.msg.size());

  record.msg = "beta";
  REQUIRE(block.add_record(
              record,
              99,
              static_cast<Header::Status>(
                  pf::Flag<Header::Status>(Header::Status::FirstFragment).val() |
                  pf::Flag<Header::Status>(Header::Status::LastFragment).val())) ==
          record.msg.size());

  record.msg = "gamma";
  REQUIRE(block.add_record(record) == record.msg.size());
}

PF_TEST_CASE("Payload", "[log][backends][fast]") {
  Payload payload;
  payload.status =
      static_cast<Header::Status>(static_cast<std::uint8_t>(payload.status) &
                                  ~static_cast<unsigned>(Header::Status::LastInBlock));
  payload.size = 0;

  constexpr decltype(payload.size) some_stupid_number = 1'000;
  for (decltype(payload.size) i = 0; i < some_stupid_number; i++) {
    payload.size = i;
    const auto data = payload.data();
    auto ptr = pf::pointer_cast<void*>(data.data() + data.size());
    std::size_t some_stupid_size = some_stupid_number;
    REQUIRE(data.data() == pf::pointer_cast<char*>(&payload + 1));
    REQUIRE(data.size() == i);
    REQUIRE(payload.end() == data.data() + data.size());
    REQUIRE(payload.next() ==
            pf::pointer_cast<Payload*>(
                std::align(alignof(Payload), sizeof(Payload), ptr, some_stupid_size)));
  }
}

PF_TEST_CASE("Block", "[log][backends][fast]") {
  static_assert(
      std::is_same_v<decltype(std::declval<Block&>().next()), std::atomic<Block*>&>);
  static_assert(pf::adapters::AtomicForwardIterable_c<Block>);

  alignas(Block) std::array<char, block_size> buffer;
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));
  block.next().store(&block);

  REQUIRE(block.next().load() == &block);
  REQUIRE(block.max_remaining_payload_capacity() <= block_size - sizeof(Header));
  REQUIRE(block.first()->size == 0);
  REQUIRE(block.first()->is_last());

  constexpr decltype(Payload::Header::size) some_stupid_number = 10;
  std::string str = "a";
  for (decltype(Payload::Header::size) i = 0; i < some_stupid_number; i++) {
    pf::log::Record record;
    record.msg = str;
    REQUIRE(block.add_record(record) == str.size());
    str += 'a';
  }

  const Payload* payload = block.first();
  for (decltype(Payload::Header::size) i = 0; i < some_stupid_number; i++) {
    REQUIRE(payload->size == i + 1);
    REQUIRE(payload->is_last() == (i == some_stupid_number - 1));
    payload = payload->next_loc();
  }
}

PF_TEST_CASE("Block record sized to remaining capacity", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  // capture results first: REQUIRE re-evaluates constexpr-callable left sides
  pf::log::Record record;
  record.msg = "x";
  const std::size_t first = block.add_record(record);
  REQUIRE(first == 1);

  const std::size_t remaining = block.max_remaining_payload_capacity();
  REQUIRE(remaining >= 64);
  const std::string second_msg(remaining, 'y');
  record.msg = second_msg;
  const std::size_t second = block.add_record(record);
  REQUIRE(second == remaining);
  REQUIRE(block.max_remaining_payload_capacity() == 0);

  record.msg = "z";
  const std::size_t third = block.add_record(record);
  REQUIRE(third == 0);

  const Payload* payload = block.first();
  REQUIRE(payload->size == 1);
  REQUIRE(!payload->is_last());
  payload = payload->next();
  REQUIRE(payload->size == remaining);
  REQUIRE(payload->is_last());
  REQUIRE(payload->end() == buffer.data() + block_size);
}

PF_TEST_CASE("Block fills without overflowing", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  pf::log::Record record;
  const std::string one_byte{"a"};
  record.msg = one_byte;

  std::size_t recorded = 0;
  while (block.add_record(record) == 1) {
    ++recorded;
  }
  REQUIRE(recorded > 0);
  REQUIRE(block.max_remaining_payload_capacity() == 0);

  const Payload* payload = block.first();
  for (std::size_t i = 0; i < recorded; ++i) {
    REQUIRE(payload->size == 1);
    REQUIRE(payload->end() <= buffer.data() + block_size);
    REQUIRE(payload->is_last() == (i == recorded - 1));
    payload = payload->next_loc();
  }
}

PF_TEST_CASE("Block rejects a record that cannot fit", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  pf::log::Record record;
  const std::string one_byte{"a"};
  record.msg = one_byte;

  while (block.max_remaining_payload_capacity() >= 64) {
    const std::size_t recorded = block.add_record(record);
    REQUIRE(recorded == 1);
  }
  const std::size_t remaining = block.max_remaining_payload_capacity();
  REQUIRE(remaining < 64);

  // rejected, not truncated into a tiny fragment; block unchanged
  const std::string too_big(remaining + 1, 'b');
  record.msg = too_big;
  const std::size_t rejected = block.add_record(record);
  REQUIRE(rejected == 0);
  REQUIRE(block.max_remaining_payload_capacity() == remaining);
}

PF_TEST_CASE("Block truncates an oversized record", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  const std::size_t capacity = block.max_remaining_payload_capacity();
  REQUIRE(capacity >= 64);
  const std::string oversized(2 * block_size, 'c');
  pf::log::Record record;
  record.msg = oversized;
  const std::size_t truncated = block.add_record(record);
  REQUIRE(truncated == capacity);
  REQUIRE(block.max_remaining_payload_capacity() == 0);

  record.msg = "d";
  const std::size_t rejected = block.add_record(record);
  REQUIRE(rejected == 0);
  REQUIRE(block.first()->size == capacity);
  REQUIRE(block.first()->is_last());
}

PF_TEST_CASE("Block add_record overload stores header fields", "[log][backends][fast]") {
  // pins Header layout; capacity math depends on sizeof(Header)
  REQUIRE(sizeof(Header) == 24);
  REQUIRE(alignof(Header) == 8);
  REQUIRE(static_cast<std::uint8_t>(Header::Status::LastInBlock) == 0b001);
  REQUIRE(static_cast<std::uint8_t>(Header::Status::FirstFragment) == 0b010);
  REQUIRE(static_cast<std::uint8_t>(Header::Status::LastFragment) == 0b100);
  REQUIRE(static_cast<std::uint8_t>(Header::single) == 0b111);

  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  std::uint64_t seq = 1;

  pf::log::Record record;
  record.time = {};
  record.level = pf::log::Level::Info;
  record.id = 9;
  record.msg = "first";
  const std::size_t first =
      block.add_record(record,
                       seq++,
                       static_cast<Header::Status>(
                           pf::Flag<Header::Status>(Header::Status::FirstFragment).val() |
                           pf::Flag<Header::Status>(Header::Status::LastInBlock).val()));
  REQUIRE(first == record.msg.size());

  record.msg = "second";
  const std::size_t second = block.add_record(record, seq++, Header::single);
  REQUIRE(second == record.msg.size());

  // delegation: record.id -> id, single
  record.msg = "third";
  const std::size_t third = block.add_record(record, seq++, Header::single);
  REQUIRE(third == record.msg.size());

  const Payload* payload = block.first();
  REQUIRE(payload->id == 9);
  REQUIRE(payload->seq > 0);
  const std::uint64_t seq1 = payload->seq;
  REQUIRE(payload->status == Header::Status::FirstFragment);
  REQUIRE(!payload->is_last());

  payload = payload->next();
  REQUIRE(payload->id == 9);
  REQUIRE(payload->seq > seq1);
  const std::uint64_t seq2 = payload->seq;
  REQUIRE(payload->status ==
          (static_cast<Header::Status>(
              pf::Flag<Header::Status>(Header::Status::FirstFragment).val() |
              pf::Flag<Header::Status>(Header::Status::LastFragment).val())));
  REQUIRE(!payload->is_last());

  payload = payload->next();
  REQUIRE(payload->id == 9);
  REQUIRE(payload->seq > seq2);
  REQUIRE(payload->status == Header::single);
  REQUIRE(payload->is_last());
}

PF_TEST_CASE("Block is copy and move constructible and assignable",
             "[log][backends][fast]") {
  static_assert(std::is_copy_constructible_v<Block>);
  static_assert(std::is_copy_assignable_v<Block>);
  static_assert(std::is_move_constructible_v<Block>);
  static_assert(std::is_move_assignable_v<Block>);
}

PF_TEST_CASE("Block copy constructor deep-copies payloads", "[log][backends][fast]") {
  Block source;
  Block linked;
  source.next().store(&linked);
  fill_block(source);
  const Block original{source};

  Block copy{source};
  require_same_payloads(copy, source);
  REQUIRE(copy.next().load() == &linked);

  pf::log::Record record{};
  record.msg = "delta";
  REQUIRE(copy.add_record(record) == record.msg.size());
  REQUIRE(copy.max_remaining_payload_capacity() <
          original.max_remaining_payload_capacity());
  require_same_payloads(source, original);
}

PF_TEST_CASE("Block copy assignment deep-copies payloads", "[log][backends][fast]") {
  Block source;
  Block linked;
  Block other_link;
  source.next().store(&linked);
  fill_block(source);

  Block destination;
  destination.next().store(&other_link);
  pf::log::Record extra{};
  extra.msg = "extra";
  REQUIRE(destination.add_record(extra) == extra.msg.size());
  REQUIRE(destination.add_record(extra) == extra.msg.size());

  destination = source;
  require_same_payloads(destination, source);
  REQUIRE(destination.next().load() == &linked);

  auto& alias = destination;
  destination = alias;
  require_same_payloads(destination, source);
}

PF_TEST_CASE("Block move constructor leaves source empty", "[log][backends][fast]") {
  Block source;
  Block linked;
  source.next().store(&linked);
  fill_block(source);
  const Block expected{source};

  Block moved{std::move(source)};
  require_same_payloads(moved, expected);
  REQUIRE(moved.next().load() == &linked);

  Block empty;
  REQUIRE(source.next().load() == nullptr);
  REQUIRE(source.first()->size == 0);
  REQUIRE(source.first()->is_last());
  REQUIRE(source.max_remaining_payload_capacity() ==
          empty.max_remaining_payload_capacity());

  pf::log::Record record{};
  record.msg = "reused";
  const std::size_t moved_capacity = moved.max_remaining_payload_capacity();
  REQUIRE(source.add_record(record) == record.msg.size());
  REQUIRE(moved.max_remaining_payload_capacity() == moved_capacity);
}

PF_TEST_CASE("Block move assignment leaves source empty", "[log][backends][fast]") {
  Block source;
  Block linked;
  Block other_link;
  source.next().store(&linked);
  fill_block(source);
  const Block expected{source};

  Block destination;
  destination.next().store(&other_link);
  pf::log::Record extra{};
  extra.msg = "extra";
  REQUIRE(destination.add_record(extra) == extra.msg.size());

  destination = std::move(source);
  require_same_payloads(destination, expected);
  REQUIRE(destination.next().load() == &linked);

  Block empty;
  REQUIRE(source.next().load() == nullptr);
  REQUIRE(source.first()->size == 0);
  REQUIRE(source.max_remaining_payload_capacity() ==
          empty.max_remaining_payload_capacity());
}

PF_TEST_CASE("Block copy and move cover empty, shorter, full and self cases",
             "[log][backends][fast]") {
  pf::log::Record record{};
  record.msg = "one";

  Block populated;
  REQUIRE(populated.add_record(record) == record.msg.size());
  Block empty;
  populated = empty;
  require_same_payloads(populated, empty);

  Block shorter;
  REQUIRE(shorter.add_record(record) == record.msg.size());
  Block longer;
  for (int i = 0; i < 3; ++i) {
    REQUIRE(longer.add_record(record) == record.msg.size());
  }
  longer = shorter;
  require_same_payloads(longer, shorter);

  Block full;
  const std::size_t capacity = full.max_remaining_payload_capacity();
  const std::string oversized(2 * block_size, 'c');
  record.msg = oversized;
  REQUIRE(full.add_record(record) == capacity);
  REQUIRE(full.max_remaining_payload_capacity() == 0);
  const Block full_copy{full};
  require_same_payloads(full_copy, full);
  REQUIRE(full_copy.max_remaining_payload_capacity() == 0);

  Block self;
  fill_block(self);
  const Block expected_self{self};
  auto& self_alias = self;
  self = std::move(self_alias);
  require_same_payloads(self, expected_self);
}

std::byte*
collector_storage_alloc(std::size_t size, std::size_t /*alignment*/) {
  return pf::pointer_cast<std::byte*>(::operator new(size));
}

void
collector_storage_dealloc(const pf::Buffer& buf) {
  ::operator delete(pf::pointer_cast<void*>(buf.data));
}

using pf::Buffer;
using pf::RequireFail;

[[nodiscard]] bool
in_buffer(const Buffer& storage, const Buffer& block) {
  const std::uintptr_t first = pf::pointer_cast<std::uintptr_t>(storage.data);
  const std::uintptr_t last = first + storage.size;
  const std::uintptr_t at = pf::pointer_cast<std::uintptr_t>(block.data);
  return at >= first && at < last;
}

PF_TEST_CASE("Logger allocator serves its pool then falls back to the collector",
             "[log][backends][fast]") {
  static_assert(pf::mem::Resource_c<Logger::Allocator>);
  static_assert(pf::mem::IsKnownTo_c<Logger::Allocator>);
  static_assert(!std::is_copy_constructible_v<Logger::Allocator>);
  static_assert(std::is_move_constructible_v<Logger::Allocator>);
  static_assert(std::is_move_assignable_v<Logger::Allocator>);

  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 4;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  const Buffer pool_storage{.data = storage.data(), .size = storage.size()};
  Logger::Allocator alloc{pool_storage, block_count};

  const auto in_pool = [&pool_storage](const Buffer& block) {
    return in_buffer(pool_storage, block);
  };

  std::array<Buffer, block_count> pool_blocks{};
  for (std::size_t i = 0; i < block_count; ++i) {
    Buffer& block = pool_blocks[i];
    block = alloc.allocate(sizeof(Block));
    REQUIRE(!block.is_null());
    REQUIRE(in_pool(block));
    REQUIRE(block.size == block_size);
    REQUIRE(pf::pointer_cast<std::uintptr_t>(block.data) % alignof(Block) == 0);
    for (std::size_t j = 0; j < i; ++j) {
      REQUIRE(block.data != pool_blocks[j].data);
    }
  }

  Block& served = *std::construct_at(pf::pointer_cast<Block*>(pool_blocks[0].data));
  pf::log::Record record;
  record.msg = "logger block";
  REQUIRE(served.add_record(record) == record.msg.size());

  const Buffer fallback = alloc.allocate(sizeof(Block));
  REQUIRE(!fallback.is_null());
  REQUIRE(!in_pool(fallback));
  REQUIRE(fallback.size == block_size);
  REQUIRE(alloc.is_known_to(pool_blocks[0]));
  REQUIRE(alloc.is_known_to(fallback));
  REQUIRE(Collector::is_known_block(fallback));
  REQUIRE_FALSE(Collector::is_known_block(Buffer::null()));
  REQUIRE_FALSE(alloc.is_known_to(Buffer::null()));
  alignas(Payload) std::array<std::byte, block_size> foreign_storage{};
  const Buffer foreign{.data = foreign_storage.data(), .size = foreign_storage.size()};
  REQUIRE_FALSE(alloc.is_known_to(foreign));

  for (const Buffer& block : pool_blocks) {
    alloc.deallocate(block);
  }
  alloc.deallocate(fallback);

  for (std::size_t i = 0; i < block_count; ++i) {
    pool_blocks[i] = alloc.allocate(sizeof(Block));
    REQUIRE(!pool_blocks[i].is_null());
    REQUIRE(in_pool(pool_blocks[i]));
  }

  const Buffer fallback_again = alloc.allocate(sizeof(Block));
  REQUIRE(!fallback_again.is_null());
  REQUIRE(!in_pool(fallback_again));
  REQUIRE(fallback_again.data == fallback.data);

  for (const Buffer& block : pool_blocks) {
    alloc.deallocate(block);
  }
  alloc.deallocate(fallback_again);
}

PF_TEST_CASE("Logger allocator validates its storage and requests",
             "[log][backends][fast]") {
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 4;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  const Buffer pool_storage{.data = storage.data(), .size = storage.size()};
  Logger::Allocator alloc{pool_storage, block_count};

  REQUIRE_PF_REQUIRE_FAIL(alloc.allocate(sizeof(Block) - 1));
  REQUIRE_PF_REQUIRE_FAIL(alloc.allocate(sizeof(Block) + 1));
  REQUIRE_PF_REQUIRE_FAIL(alloc.allocate(sizeof(Block), alignof(Block) * 2));
  REQUIRE_PF_REQUIRE_FAIL(alloc.deallocate(Buffer::null()));
  REQUIRE_PF_REQUIRE_FAIL(Collector::deallocate(Buffer::null()));

  const Buffer local = alloc.allocate(sizeof(Block));
  REQUIRE(!local.is_null());
  const Buffer interior{.data = local.data + 1, .size = block_size};
  REQUIRE_PF_REQUIRE_FAIL(alloc.deallocate(interior));
  const Buffer wrong_size{.data = local.data, .size = block_size / 2};
  REQUIRE_PF_REQUIRE_FAIL(alloc.deallocate(wrong_size));
  alloc.deallocate(local);

  const auto make_allocator = [](const Buffer& buffer, std::size_t count) {
    return Logger::Allocator{buffer, count};
  };
  REQUIRE_PF_REQUIRE_FAIL(make_allocator(Buffer::null(), block_count));
  REQUIRE_PF_REQUIRE_FAIL(make_allocator(
      Buffer{.data = pool_storage.data + 1, .size = pool_storage.size}, block_count));
  REQUIRE_PF_REQUIRE_FAIL(make_allocator(
      Buffer{.data = pool_storage.data, .size = pool_storage.size - 1}, block_count));
  REQUIRE_PF_REQUIRE_FAIL(make_allocator(pool_storage, block_count - 1));

  Logger::CreateParams null_params{.storage = Buffer::null(), .block_count = 2};
  REQUIRE_PF_REQUIRE_FAIL(([&] { Logger rejected{null_params}; }()));
#endif
}

PF_TEST_CASE("Logger log appends and stores header fields", "[log][backends][fast]") {
  static_assert(pf::log::Backend_c<Logger>);
  using Queue = std::remove_reference_t<decltype(std::declval<Logger&>().queue())>;
  // the queue node is the Block itself, so a node fits the allocator contract
  static_assert(std::is_same_v<Queue::storage_type, Block>);

  constexpr std::size_t block_count = 4;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  Logger logger({.storage = Buffer{.data = storage.data(), .size = storage.size()},
                 .block_count = block_count});

  REQUIRE(logger.current_block() == nullptr);
  REQUIRE(logger.queue().empty());

  pf::log::Record record;
  record.time = std::chrono::system_clock::time_point{} + std::chrono::seconds(12);
  record.level = pf::log::Level::Warning;
  record.id = 42;
  record.msg = "header fields";
  logger.log(record);

  const Payload* payload = logger.current_block()->first();
  REQUIRE(payload->time == record.time);
  REQUIRE(payload->level == record.level);
  REQUIRE(payload->id == record.id);
  REQUIRE(payload->size == record.msg.size());
  REQUIRE(payload->seq > 0);
  REQUIRE(payload->status == Header::single);
  REQUIRE(payload->is_last());
  REQUIRE(std::string_view(payload->data().data(), payload->data().size()) == record.msg);
}

PF_TEST_CASE("Logger log splits records across sealed blocks", "[log][backends][fast]") {
  constexpr std::size_t block_count = 8;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  Logger logger({.storage = Buffer{.data = storage.data(), .size = storage.size()},
                 .block_count = block_count});

  Block probe;
  const std::size_t capacity = probe.max_remaining_payload_capacity();
  REQUIRE(capacity >= 64);

  pf::log::Record record;
  record.time = std::chrono::system_clock::time_point{} + std::chrono::seconds(30);
  record.level = pf::log::Level::Error;
  record.id = 7;
  record.msg = "first";
  logger.log(record);

  // the record to split: one fragment fills the current block, the tail
  // lands in the next one
  const std::size_t remaining = logger.current_block()->max_remaining_payload_capacity();
  REQUIRE(remaining >= 64);
  const std::string tail(10, 'x');
  const std::string split_record = std::string(remaining, 'x') + tail;
  record.msg = split_record;
  logger.log(record);

  // the sealed block is published as a node and handed over by pop
  REQUIRE(!logger.queue().empty());
  const auto published = logger.queue().try_pop();
  REQUIRE(published.has_value());
  REQUIRE(logger.queue().empty());

  const Payload* payload = published->first();
  REQUIRE(payload->size == 5);
  REQUIRE(payload->seq > 0);
  REQUIRE(std::string_view(payload->data().data(), payload->data().size()) == "first");
  // LAST_IN_BLOCK moved to the appended fragment
  REQUIRE(payload->status ==
          static_cast<Header::Status>(
              pf::Flag<Header::Status>(Header::Status::FirstFragment).val() |
              pf::Flag<Header::Status>(Header::Status::LastFragment).val()));
  REQUIRE(!payload->is_last());

  payload = payload->next();
  REQUIRE(payload->is_last());
  REQUIRE(payload->size == remaining);
  REQUIRE(payload->seq > published->first()->seq);
  const std::uint64_t split_seq = payload->seq;
  REQUIRE(payload->status ==
          static_cast<Header::Status>(
              pf::Flag<Header::Status>(Header::Status::FirstFragment).val() |
              pf::Flag<Header::Status>(Header::Status::LastInBlock).val()));
  REQUIRE(std::string_view(payload->data().data(), payload->data().size()) ==
          std::string(remaining, 'x'));

  // the last fragment sits in the fresh current block, unsealed
  REQUIRE(logger.current_block() != nullptr);
  const Payload* last = logger.current_block()->first();
  REQUIRE(last->seq == split_seq);
  REQUIRE(last->size == tail.size());
  REQUIRE(last->status ==
          static_cast<Header::Status>(
              pf::Flag<Header::Status>(Header::Status::LastFragment).val() |
              pf::Flag<Header::Status>(Header::Status::LastInBlock).val()));
  REQUIRE(std::string_view(last->data().data(), last->data().size()) == tail);
  REQUIRE(logger.records_dropped() == 0);
}

PF_TEST_CASE("Logger log drops records once the pools are exhausted",
             "[log][backends][fast]") {
  // one block: the queue's spare consumes it, no collector is behind the
  // fallback, so no current block can be allocated and every record drops
  constexpr std::size_t block_count = 1;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  Logger logger({.storage = Buffer{.data = storage.data(), .size = storage.size()},
                 .block_count = block_count});

  Block probe;
  const std::size_t capacity = probe.max_remaining_payload_capacity();
  REQUIRE(capacity >= 64);

  pf::log::Record record;
  const std::string filling(capacity, 'd');
  record.msg = filling;
  logger.log(record);
  REQUIRE(logger.records_dropped() == 1);
  REQUIRE(logger.queue().empty());
  REQUIRE(logger.current_block() == nullptr);

  record.msg = "dropped";
  logger.log(record);
  REQUIRE(logger.records_dropped() == 2);
  REQUIRE(logger.current_block() == nullptr);
  REQUIRE(logger.queue().empty());

  logger.log(record);
  REQUIRE(logger.records_dropped() == 3);
  REQUIRE(logger.queue().empty());
}

PF_TEST_CASE("Logger pool exhaustion recycles queued blocks back through pop",
             "[log][backends][fast]") {
  constexpr std::size_t block_count = 2;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  Logger logger({.storage = Buffer{.data = storage.data(), .size = storage.size()},
                 .block_count = block_count});

  Block probe;
  const std::size_t capacity = probe.max_remaining_payload_capacity();

  pf::log::Record record;
  record.msg = "kept";
  logger.log(record);

  // the spare holds one block, the current one holds "kept": filling the
  // current block publishes it and the next block cannot be served
  const std::string oversized(2 * capacity, 'y');
  record.msg = oversized;
  logger.log(record);
  REQUIRE(logger.records_dropped() == 1);
  REQUIRE(logger.current_block() == nullptr);

  // popping the sealed node returns it to the pool, the next record logs
  const auto published = logger.queue().try_pop();
  REQUIRE(published.has_value());
  REQUIRE(published->first()->size == 4);

  record.msg = "recovered";
  logger.log(record);
  REQUIRE(logger.records_dropped() == 1);
  REQUIRE(logger.current_block() != nullptr);
  REQUIRE(logger.current_block()->first()->size == record.msg.size());
  REQUIRE(std::string_view(logger.current_block()->first()->data().data(),
                           logger.current_block()->first()->data().size()) == record.msg);
}

PF_TEST_CASE("Logger min_level filters records before allocation",
             "[log][backends][fast]") {
  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 8;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  Logger logger({.storage = Buffer{.data = storage.data(), .size = storage.size()},
                 .block_count = block_count});
  logger.min_level = pf::log::Level::Warning;

  pf::log::Record record{};
  record.level = pf::log::Level::Info;
  record.msg = "skip";
  logger.log(record);
  REQUIRE(logger.current_block() == nullptr);
  REQUIRE(logger.queue().empty());
  REQUIRE(logger.records_dropped() == 0);

  record.level = pf::log::Level::Warning;
  record.msg = "keep";
  logger.log(record);
  REQUIRE(logger.current_block() != nullptr);
  REQUIRE(logger.current_block()->first()->size == record.msg.size());
  REQUIRE(logger.records_dropped() == 0);

  pf::log::LoggerRef logger_ref = logger;
  pf::log::Record low = record;
  low.level = pf::log::Level::Info;
  low.msg = "skip";
  logger_ref.log(low);
  logger_ref.info("skip {}", 1);
  logger_ref.warning("{}", std::string_view{});
  REQUIRE(logger.current_block()->first()->size == record.msg.size());
  REQUIRE(logger.records_dropped() == 0);
}

PF_TEST_CASE("Collector drains registered logger queues into its own queue",
             "[log][backends][fast]") {
  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 8;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage_a{};
  alignas(Payload) std::array<std::byte, block_count * block_size> storage_b{};

  {
    Logger first({.storage = Buffer{.data = storage_a.data(), .size = storage_a.size()},
                  .block_count = block_count});
    Logger second({.storage = Buffer{.data = storage_b.data(), .size = storage_b.size()},
                   .block_count = block_count});

    pf::log::Record record{};
    const std::string message(2 * block_size, 'k');
    record.msg = message;
    first.log(record);
    second.log(record);
    REQUIRE(!first.queue().empty());
    REQUIRE(!second.queue().empty());

    REQUIRE(Collector::try_collect_one(first));
    REQUIRE(Collector::try_collect_one(second));
    REQUIRE(!first.queue().empty());
    REQUIRE(!second.queue().empty());
    REQUIRE(Collector::try_collect_all() == 2);
    REQUIRE(first.queue().empty());
    REQUIRE(second.queue().empty());
    REQUIRE_FALSE(Collector::try_collect_one(first));
    REQUIRE(Collector::try_collect_all() == 0);

    first.log(record);
    second.log(record);
    REQUIRE(first.records_dropped() == 0);
    REQUIRE(second.records_dropped() == 0);
    REQUIRE(!first.queue().empty());
    REQUIRE(!second.queue().empty());
    const std::size_t moved = Collector::try_collect_all();
    REQUIRE(moved >= 2);
    REQUIRE(first.queue().empty());
    REQUIRE(second.queue().empty());
  }

  REQUIRE(Collector::try_collect_all() == 0);
}

PF_TEST_CASE("Collector collect job requests collection when run",
             "[log][backends][fast]") {
  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 8;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  Logger logger({.storage = Buffer{.data = storage.data(), .size = storage.size()},
                 .block_count = block_count});

  pf::log::Record record{};
  const std::string message(2 * block_size, 'j');
  record.msg = message;
  logger.log(record);
  REQUIRE(!logger.queue().empty());

  pf::Job job = Collector::collect_job();
  REQUIRE(job.invoke != nullptr);
  pf::log::LoggerRef logger_ref = logger;
  job.run(logger_ref);
  REQUIRE(logger.queue().empty());
}

PF_TEST_CASE("Collector dumps collected blocks to a file", "[log][backends][fast]") {
  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 8;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  Logger logger({.storage = Buffer{.data = storage.data(), .size = storage.size()},
                 .block_count = block_count});

  pf::log::Record record{};
  const std::string message(2 * block_size, 'd');
  record.msg = message;
  logger.log(record);

  const std::size_t collected = Collector::try_collect_all();
  REQUIRE(collected >= 2);

  const std::filesystem::path path =
      std::filesystem::temp_directory_path() /
      ("pf_fast_collector_dump_" +
       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
       ".bin");
  std::error_code error;
  std::filesystem::remove(path, error);

  const std::size_t dumped = Collector::dump_to_file(path.string(), true);
  REQUIRE(dumped == collected);
  REQUIRE(Collector::dump_to_file(path.string()) == 0);

  Block probe;
  const std::size_t expected_bytes = dumped * probe.payload_bytes().size();
  REQUIRE(std::filesystem::file_size(path) == expected_bytes);

  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.is_open());
  const std::string contents((std::istreambuf_iterator<char>(file)),
                             std::istreambuf_iterator<char>());
  REQUIRE(contents.find(std::string(64, 'd')) != std::string::npos);

  file.close();
  std::filesystem::remove(path, error);
}

PF_TEST_CASE("Collector collects collector-issued blocks with an exhausted pool",
             "[log][backends][fast]") {
  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 1;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  Logger logger({.storage = Buffer{.data = storage.data(), .size = storage.size()},
                 .block_count = block_count});

  pf::log::Record record{};
  const std::string message(2 * block_size, 'k');
  record.msg = message;

  logger.log(record);
  REQUIRE(!logger.queue().empty());
  REQUIRE(Collector::try_collect_one(logger));

  // the spare now comes from the collector's allocator
  logger.log(record);
  REQUIRE(!logger.queue().empty());
  REQUIRE(logger.records_dropped() == 0);

  std::vector<Buffer> held;
  for (Buffer block = Collector::allocate(); !block.is_null();
       block = Collector::allocate()) {
    held.push_back(block);
  }
  REQUIRE_FALSE(held.empty());

  // the spare is collector-issued; collecting must not strand its storage
  REQUIRE(Collector::try_collect_one(logger));

  for (const Buffer& block : held) {
    Collector::deallocate(block);
  }
}

PF_TEST_CASE("Collector drops a local block when its pool is exhausted",
             "[log][backends][fast]") {
  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 1;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  Logger logger({.storage = Buffer{.data = storage.data(), .size = storage.size()},
                 .block_count = block_count});

  pf::log::Record record{};
  const std::string message(2 * block_size, 'k');
  const std::string reuse_message(block_size / 2, 'z');
  record.msg = message;
  logger.log(record);
  REQUIRE(!logger.queue().empty());

  std::vector<Buffer> held;
  for (Buffer block = Collector::allocate(); !block.is_null();
       block = Collector::allocate()) {
    held.push_back(block);
  }

  // the spare came from the logger's pool, so collecting needs a collector node
  REQUIRE_FALSE(Collector::try_collect_one(logger));

  // the dropped node went back to the logger's pool, so logging can reuse it
  record.msg = reuse_message;
  logger.log(record);
  REQUIRE(logger.records_dropped() == 0);

  for (const Buffer& block : held) {
    Collector::deallocate(block);
  }
}

}
