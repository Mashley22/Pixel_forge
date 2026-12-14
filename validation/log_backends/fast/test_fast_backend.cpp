#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.core;
import PixelForge.logging;
import PixelForge.logging.backends.fast;

using namespace pf::log::fast_backend;

namespace {

PF_TEST_CASE("Payload", "[log][backends][fast]") {
  Payload payload;
  payload.is_last = false;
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
  REQUIRE(block.first()->is_last);

  constexpr decltype(Payload::Header::size) some_stupid_number = 10;
  std::string str = "a";
  for (decltype(Payload::Header::size) i = 0; i < some_stupid_number; i++) {
    pf::log::Record record;
    record.msg = str;
    REQUIRE(block.add_record(record) == str.size());
    str += "a";
  }

  const Payload* payload = block.first();
  for (decltype(Payload::Header::size) i = 0; i < some_stupid_number; i++) {
    REQUIRE(payload->size == i + 1);
    REQUIRE(payload->is_last == (i == some_stupid_number - 1));
    payload = payload->next_loc();
  }
}

PF_TEST_CASE("Block record sized to remaining capacity", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  // note: capture add_record results before asserting, REQUIRE with a
  // constexpr-callable left side evaluates its expression twice
  pf::log::Record record;
  record.msg = "x";
  const std::size_t first = block.add_record(record);
  REQUIRE(first == 1);

  // the reported capacity must charge the second payload's header and its
  // alignment padding, a record sized to it fits exactly
  const std::size_t remaining = block.max_remaining_payload_capacity();
  REQUIRE(remaining >= 64);
  const std::string second_msg(remaining, 'y');
  record.msg = second_msg;
  const std::size_t second = block.add_record(record);
  REQUIRE(second == remaining);
  REQUIRE(block.max_remaining_payload_capacity() == 0);

  // exactly full, nothing more fits
  record.msg = "z";
  const std::size_t third = block.add_record(record);
  REQUIRE(third == 0);

  const Payload* payload = block.first();
  REQUIRE(payload->size == 1);
  REQUIRE(!payload->is_last);
  payload = payload->next();
  REQUIRE(payload->size == remaining);
  REQUIRE(payload->is_last);
  REQUIRE(payload->end() == buffer.data() + block_size);
}

PF_TEST_CASE("Block fills without overflowing", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  pf::log::Record record;
  const std::string one_byte{"a"};
  record.msg = one_byte;

  // one-byte records are rejected only when no room is left at all
  std::size_t recorded = 0;
  while (block.add_record(record) == 1) {
    ++recorded;
  }
  REQUIRE(recorded > 0);
  REQUIRE(block.max_remaining_payload_capacity() == 0);

  // the payload chain stays inside the block
  const Payload* payload = block.first();
  for (std::size_t i = 0; i < recorded; ++i) {
    REQUIRE(payload->size == 1);
    REQUIRE(payload->end() <= buffer.data() + block_size);
    REQUIRE(payload->is_last == (i == recorded - 1));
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

  // fill until a truncated fragment would be tiny
  while (block.max_remaining_payload_capacity() >= 64) {
    const std::size_t recorded = block.add_record(record);
    REQUIRE(recorded == 1);
  }
  const std::size_t remaining = block.max_remaining_payload_capacity();
  REQUIRE(remaining < 64);

  // a message that no longer fits is rejected rather than truncated into a
  // tiny fragment, and the block is left unchanged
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

  // a message larger than the block is truncated to the reported capacity
  // and exactly fills the block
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
  REQUIRE(block.first()->is_last);
}

}
