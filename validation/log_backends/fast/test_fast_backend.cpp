#include <cstdint>
#include <new>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.core;
import PixelForge.logging;
import PixelForge.logging.backends.fast;

using namespace pf::log::fast_backend;

namespace {

PF_TEST_CASE("Payload", "[log][backends][fast]") {
  Payload payload;
  payload.status =
      static_cast<Header::Status>(static_cast<std::uint8_t>(payload.status) &
                                  ~static_cast<unsigned>(Header::Status::LAST_IN_BLOCK));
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
  std::array<char, block_size> buffer;
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));
  block.next() = &block;

  REQUIRE(block.next() == &block);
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
  REQUIRE(static_cast<std::uint8_t>(Header::Status::LAST_IN_BLOCK) == 0b001);
  REQUIRE(static_cast<std::uint8_t>(Header::Status::FIRST_FRAGMENT) == 0b010);
  REQUIRE(static_cast<std::uint8_t>(Header::Status::LAST_FRAGMENT) == 0b100);
  REQUIRE(static_cast<std::uint8_t>(Header::single) == 0b111);

  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  std::uint64_t seq = 1;

  pf::log::Record record;
  record.time = {};
  record.level = pf::log::Level::INFO;
  record.id = 9;
  record.msg = "first";
  const std::size_t first = block.add_record(
      record,
      seq++,
      static_cast<Header::Status>(
          pf::Flag<Header::Status>(Header::Status::FIRST_FRAGMENT).val() |
          pf::Flag<Header::Status>(Header::Status::LAST_IN_BLOCK).val()));
  REQUIRE(first == record.msg.size());

  record.msg = "second";
  const std::size_t second = block.add_record(record,
                                              seq++,
                                              Header::single);
  REQUIRE(second == record.msg.size());

  // delegation: record.id -> id, single
  record.msg = "third";
  const std::size_t third = block.add_record(record, seq++, Header::single);
  REQUIRE(third == record.msg.size());

  const Payload* payload = block.first();
  REQUIRE(payload->id == 9);
  REQUIRE(payload->seq > 0);
  const std::uint64_t seq1 = payload->seq;
  REQUIRE(payload->status == Header::Status::FIRST_FRAGMENT);
  REQUIRE(!payload->is_last());

  payload = payload->next();
  REQUIRE(payload->id == 9);
  REQUIRE(payload->seq > seq1);
  const std::uint64_t seq2 = payload->seq;
  REQUIRE(payload->status ==
          (static_cast<Header::Status>(
              pf::Flag<Header::Status>(Header::Status::FIRST_FRAGMENT).val() |
              pf::Flag<Header::Status>(Header::Status::LAST_FRAGMENT).val())));
  REQUIRE(!payload->is_last());

  payload = payload->next();
  REQUIRE(payload->id == 9);
  REQUIRE(payload->seq > seq2);
  REQUIRE(payload->status == Header::single);
  REQUIRE(payload->is_last());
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

PF_TEST_CASE("Logger allocator", "[log][backends][fast]") {
  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 4;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  const Buffer pool_storage{.data = storage.data(), .size = storage.size()};

  Logger::CreateParams params{.storage = pool_storage, .block_count = block_count};
  Logger logger{params, collector};
  Logger::Allocator& alloc = logger.allocator();

  const auto in_pool = [&pool_storage](const Buffer& block) {
    const std::uintptr_t first = pf::pointer_cast<std::uintptr_t>(pool_storage.data);
    const std::uintptr_t last = first + pool_storage.size;
    const std::uintptr_t at = pf::pointer_cast<std::uintptr_t>(block.data);
    return at >= first && at < last;
  };

  std::array<Buffer, block_count> pool_blocks{};
  for (Buffer& block : pool_blocks) {
    block = alloc.allocate();
    REQUIRE(!block.is_null());
    REQUIRE(in_pool(block));
    REQUIRE(block.size == block_size);
  }

  Block& served = *std::construct_at(pf::pointer_cast<Block*>(pool_blocks[0].data));
  pf::log::Record record;
  record.msg = "logger block";
  REQUIRE(served.add_record(record) == record.msg.size());

  const Buffer fallback = alloc.allocate();
  REQUIRE(!fallback.is_null());
  REQUIRE(!in_pool(fallback));

  for (const Buffer& block : pool_blocks) {
    alloc.deallocate(block);
  }
  alloc.deallocate(fallback);

  for (Buffer& recycled : pool_blocks) {
    recycled = alloc.allocate();
    REQUIRE(in_pool(recycled));
  }

  const Buffer served_again = alloc.allocate();
  REQUIRE(!in_pool(served_again));
  REQUIRE(served_again.data == fallback.data);

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_PF_REQUIRE_FAIL(alloc.deallocate(Buffer::null()));

  Logger::CreateParams null_params{.storage = Buffer::null(), .block_count = 2};
  REQUIRE_PF_REQUIRE_FAIL(([&] { Logger rejected{null_params, collector}; }()));
#endif
}

}
